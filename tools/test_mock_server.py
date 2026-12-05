"""HTTP regression checks for the multi-account WebUI contract (stdlib only)."""
import copy
import http.client
import importlib.util
import json
from pathlib import Path
import threading
import unittest


class AccountsAPI(unittest.TestCase):
    def setUp(self):
        spec = importlib.util.spec_from_file_location("mock_device", Path(__file__).with_name("mock_server.py"))
        self.m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.m)
        self.m.H.log_message = lambda *args: None
        self.server = self.m.ThreadingHTTPServer(("127.0.0.1", 0), self.m.H)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.m.LOGIN["sessions"].add("test-session")

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def request(self, method, path, body=None, session=True):
        client = http.client.HTTPConnection(*self.server.server_address, timeout=5)
        headers = {"Content-Type": "application/json"}
        if session:
            headers["X-Session"] = "test-session"
        client.request(method, path, None if body is None else json.dumps(body), headers)
        response = client.getresponse()
        code, value = response.status, json.loads(response.read())
        client.close()
        return code, value

    def configure(self, entries):
        code, value = self.request("POST", "/api/config", {"accounts": entries})
        self.assertEqual(code, 200, value)

    def test_zero_one_three_six_accounts(self):
        for count in (0, 1, 3, 6):
            self.configure([dict(id=f"a{i}", provider="claude" if i % 2 == 0 else "codex", label=f"A{i}")
                            for i in range(count)])
            code, status = self.request("GET", "/api/status", session=False)
            self.assertEqual(code, 200)
            self.assertEqual(len(status["accounts"]), count)
            self.assertEqual(status["device"]["fw"], "1.2.0")
            self.assertEqual("claude" in status, count > 0)
            self.assertEqual("codex" in status, count > 1)
            _, config = self.request("GET", "/api/config")
            self.assertEqual(len(config["accounts"]), count)
            for a in status["accounts"]:
                self.assertTrue({"id", "provider", "label", "enabled", "mode", "ok", "updated", "error",
                                 "plan", "five_hour", "seven_day", "extra", "auth", "interval_min"} <= a.keys())
                code, history = self.request("GET", "/api/history?account=" + a["id"], session=False)
                self.assertEqual(code, 200)
                self.assertEqual(history["interval"], 900)
                self.assertLessEqual(len(history["points"]), 96)
                self.assertTrue(all(b[0] - a[0] == history["interval"]
                                    for a, b in zip(history["points"], history["points"][1:])))

    def test_mask_and_legacy_merge_follow_reordered_first_account(self):
        self.configure([dict(id="a", provider="claude", token="secret-a"), dict(id="b", provider="claude", token="secret-b")])
        self.configure([dict(id="b", token="********"), dict(id="a", token="********")])
        _, config = self.request("GET", "/api/config")
        self.assertEqual([a["token"] for a in config["accounts"]], ["********", "********"])
        self.assertEqual(config["claude"]["id"], "b")
        self.assertEqual(self.m.account("a")["token"], "secret-a")
        self.assertEqual(self.m.account("b")["token"], "secret-b")
        self.request("POST", "/api/config", {"claude": {"mode": "direct", "token": "********"}})
        self.assertEqual(self.m.account("b")["mode"], "direct")
        self.assertEqual(self.m.account("a")["mode"], "push")
        self.assertEqual(self.m.account("b")["token"], "secret-b")

    def test_validation_is_atomic(self):
        before = copy.deepcopy(self.m.CONFIG)
        invalid = [
            [dict(id="claude", provider="codex")],
            [dict(id="same", provider="claude"), dict(id="same", provider="codex")],
            [dict(id="UPPER", provider="claude")],
            [dict(id="abc\0def", provider="claude")],
            [dict(id="a", provider="claude", label="a\0b")],
            [dict(id="a", provider="claude", label="non-ascii \u00e9")],
            [dict(id="a", provider="claude", label="x" * 17)],
            [dict(provider="claude") for _ in range(7)],
            None,
        ]
        for entries in invalid:
            code, _ = self.request("POST", "/api/config", {"device_name": "bad", "accounts": entries})
            self.assertEqual(code, 400)
            self.assertEqual(self.m.CONFIG, before)

    def test_generated_ids_reserve_explicit_ids_and_replace_six(self):
        self.configure([dict(provider="claude"), dict(id="c1", provider="claude"), dict(provider="codex")])
        ids = [a["id"] for a in self.m.CONFIG["accounts"]]
        self.assertEqual(ids, ["c2", "c1", "x1"])
        self.configure([dict(id=f"a{i}", provider="claude") for i in range(6)])
        self.configure([dict(id=f"b{i}", provider="codex") for i in range(6)])
        self.assertEqual(set(self.m.AUTH), {f"b{i}" for i in range(6)})

    def test_push_routes_and_history_selectors(self):
        self.configure([dict(id="work", provider="claude"), dict(id="home", provider="claude")])
        self.assertEqual(self.request("POST", "/api/push", {"account": "home", "plan": "home-plan"})[0], 200)
        self.assertEqual(self.request("POST", "/api/push", {"provider": "claude", "plan": "first-plan"})[0], 200)
        self.assertEqual(self.request("POST", "/api/push", {"account": "home", "provider": "codex"})[0], 400)
        self.assertEqual(self.request("POST", "/api/push", {"account": "missing"})[0], 404)
        self.assertEqual(self.request("POST", "/api/push", {"provider": "codex"})[0], 404)
        _, status = self.request("GET", "/api/status")
        self.assertEqual([a["plan"] for a in status["accounts"]], ["first-plan", "home-plan"])
        self.assertEqual(self.request("GET", "/api/history?account=home")[0], 200)
        self.assertEqual(self.request("GET", "/api/history?provider=claude")[0], 200)
        self.assertEqual(self.request("GET", "/api/history?account=missing")[0], 404)

    def test_single_login_cancel_aliases_and_removal(self):
        self.configure([dict(id="work", provider="claude"), dict(id="home", provider="codex")])
        code, value = self.request("POST", "/api/auth/start?account=work")
        self.assertEqual(code, 200)
        self.assertIn("authorize_url", value)
        self.assertEqual(self.request("POST", "/api/auth/start?account=home")[0], 409)
        self.assertEqual(self.m.account("home")["mode"], "push")
        _, auth = self.request("GET", "/api/auth/status")
        self.assertEqual(auth["login"]["account"], "work")
        self.assertEqual(auth["accounts"]["work"]["state"], "pending")
        self.assertEqual(auth["claude"]["authorize_url"], auth["login"]["authorize_url"])
        self.configure([dict(id="home"), dict(id="work")])
        self.assertEqual(self.request("GET", "/api/auth/status")[1]["login"]["account"], "work")
        self.assertEqual(self.request("POST", "/api/auth/cancel")[0], 200)
        self.assertIsNone(self.request("GET", "/api/auth/status")[1]["login"]["account"])
        self.assertEqual(self.request("POST", "/api/auth/codex/start")[0], 200)
        self.configure([dict(id="work")])
        self.assertIsNone(self.request("GET", "/api/auth/status")[1]["login"]["account"])
        self.assertEqual(self.request("POST", "/api/auth/logout?account=home")[0], 404)

    def test_factory_reset_restores_default_accounts(self):
        self.configure([])
        self.assertEqual(self.request("POST", "/api/factory-reset")[0], 200)
        _, status = self.request("GET", "/api/status", session=False)
        self.assertEqual([a["id"] for a in status["accounts"]], ["claude", "codex"])
        self.assertEqual(self.m.PUSHED, {})
        self.assertIsNone(self.m.PENDING)

    def test_webui_save_add_reorder_delete_and_display(self):
        self.configure([dict(provider="claude", label="Work", token="secret", mode="direct", interval_min=1440),
                        dict(provider="codex", label="Home", mode="device")])
        _, config = self.request("GET", "/api/config")
        work, home = config["accounts"]
        self.assertEqual(work["token"], "********")
        entries = [home, dict(work, label="Renamed", enabled=False), dict(provider="claude", label="Extra")]
        code, _ = self.request("POST", "/api/config", {"accounts": entries, "display": {"acc_slide": False, "acc_slide_sec": 60}})
        self.assertEqual(code, 200)
        _, saved = self.request("GET", "/api/config")
        self.assertEqual([a["label"] for a in saved["accounts"]], ["Home", "Renamed", "Extra"])
        self.assertEqual(self.m.account(work["id"])["token"], "secret")
        self.assertFalse(saved["accounts"][1]["enabled"])
        self.assertEqual(saved["accounts"][1]["interval_min"], 1440)
        self.assertFalse(saved["display"]["acc_slide"])
        self.assertEqual(saved["display"]["acc_slide_sec"], 60)
        self.configure(saved["accounts"][:1])
        self.assertEqual(self.request("GET", "/api/history?account=" + work["id"])[0], 404)

    def test_account_login_methods_conflict_cancel_restore_and_errors(self):
        self.configure([dict(id="work", provider="claude"), dict(id="other", provider="claude"), dict(id="home", provider="codex")])
        self.assertEqual(self.request("POST", "/api/auth/token?account=work", {"token": "sk-ant-oat01-test"})[0], 200)
        before = copy.deepcopy(self.m.AUTH["work"])
        self.assertEqual(self.request("POST", "/api/auth/start?account=work")[0], 200)
        for action in ("start", "token"):
            code, response = self.request("POST", "/api/auth/" + action + "?account=other", {"token": "sk-ant-oat01-test"})
            self.assertEqual(code, 409)
            self.assertEqual(response["error"], "another login is in progress")
        self.assertEqual(self.request("POST", "/api/auth/cancel")[0], 200)
        self.assertEqual(self.m.AUTH["work"], before)
        self.assertEqual(self.request("POST", "/api/auth/start?account=other")[0], 200)
        self.assertEqual(self.request("POST", "/api/auth/finish?account=other", {"code": "ok#mock-state"})[0], 200)
        self.m.AUTH_TIMERS["other"]["start"] -= 3
        _, auth = self.request("GET", "/api/auth/status")
        self.assertEqual(auth["accounts"]["other"]["state"], "ok")
        self.assertEqual(auth["accounts"]["work"]["state"], "ok")
        self.assertIsNone(auth["login"]["account"])
        self.assertEqual(self.request("POST", "/api/auth/start?account=home")[0], 200)
        self.m.AUTH_TIMERS["home"]["start"] -= 2
        _, auth = self.request("GET", "/api/auth/status")
        self.assertEqual(auth["login"]["account"], "home")
        self.assertTrue(auth["login"]["user_code"])
        self.assertEqual(self.request("POST", "/api/auth/finish?account=home", {"code": "no"})[0], 400)
        self.assertEqual(self.request("POST", "/api/auth/token?account=home", {"token": "no"})[0], 400)
        self.assertEqual(self.request("POST", "/api/auth/logout?account=home")[0], 200)
        self.assertIsNone(self.request("GET", "/api/auth/status")[1]["login"]["account"])

    def test_auth_requires_session(self):
        self.assertEqual(self.request("GET", "/api/auth/status", session=False)[0], 401)
        self.assertEqual(self.request("POST", "/api/auth/start?account=claude", session=False)[0], 401)


if __name__ == "__main__":
    unittest.main()
