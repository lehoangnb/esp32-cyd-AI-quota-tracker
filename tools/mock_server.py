#!/usr/bin/env python3
"""Mock AIQ device for previewing the WebUI without hardware (stdlib only).

Serves ../web/ and fake /api/* endpoints shaped exactly like docs/CONTRACT.md §7/§8.

    python tools/mock_server.py [--port 8080] [--api-key KEY] [--ap]

--api-key  require X-API-Key on POST /api/push and first password setup (like the device)
--ap       pretend the device is in setup (open access point) mode
--claude-pro  Claude without extra[] windows (Pro plan)
--device-mode  start all accounts with device login and no session
--accounts N   serve 0..6 accounts (default 2; alternating Claude/Codex)

Setup-token test values: sk-ant-oat01-no-profile and sk-ant-oat01-expired
simulate the firmware's scope and 401 errors on its next usage fetch.
The login password starts unset (kept in RAM); mock-pass-123 is the value used for UI testing.
"""
import argparse
import copy
import json
import math
import re
import os
import secrets
import time
import threading
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WEB = os.path.join(ROOT, "web")
MASK = "********"
BOOT = time.time() - 3 * 3600 - 742

CONFIG = {
    "device_name": "AIQ-Dash",
    "wifi": {"ssid": "HomeWiFi", "pass": "supersecret"},
    "api_key": "",
    "timezone": "ICT-7", "tz_label": "Asia/Ho_Chi_Minh",
    "units": "metric",
    "location": {"city": "Hanoi", "lat": 21.0285, "lon": 105.8542},
    "weather_interval_min": 15,
    "accounts": [
        {"id": "claude", "provider": "claude", "label": "", "enabled": True, "mode": "push", "token": "", "interval_min": 5},
        {"id": "codex", "provider": "codex", "label": "", "enabled": True, "mode": "push", "token": "", "account_id": "", "interval_min": 5}],
    "display": {"brightness": 80, "auto_dim": True, "night_brightness": 15, "night_start": 23, "night_end": 6,
                "rotate_screens": True, "rotate_sec": 15, "theme": "dark", "lang": "vi", "flip": False, "acc_slide": True, "acc_slide_sec": 6},
    "alerts": {"warn_pct": 75, "crit_pct": 90, "led": True},
}
DEFAULT_CONFIG = copy.deepcopy(CONFIG)
SECRETS = [("wifi", "pass"), ("api_key",)]
PENDING = None
PENDING_GRANT = None


def account(name):
    return next((a for a in CONFIG["accounts"] if a["id"] == name), None)


def first(provider):
    return next((a["id"] for a in CONFIG["accounts"] if a["provider"] == provider), None)
PUSHED = {}
LOGIN = {"password": "", "sessions": set()}
PUBLIC_GET = ("/api/status", "/api/history", "/api/session")
SCAN = {"calls": 0}
AP_MODE = False
OPTS = {"pro": False}
AUTH_LOCK = threading.RLock()
AUTH = {}
AUTH_TIMERS = {}


def clear_auth(name):
    global PENDING, PENDING_GRANT
    if PENDING == name:
        PENDING = None
        PENDING_GRANT = None
    AUTH[name] = {"method": "none", "state": "none", "expires": 0, "error": "",
                  "authorize_url": "", "user_code": "", "verification_uri": "", "code_expires": 0}
    AUTH_TIMERS.pop(name, None)


for _provider in ("claude", "codex"):
    clear_auth(_provider)


def auth_status():
    """Advance simulated network jobs; never return internal timers or secrets."""
    global PENDING, PENDING_GRANT
    with AUTH_LOCK:
        if PENDING and AUTH[PENDING]["code_expires"] and AUTH[PENDING]["code_expires"] <= int(time.time()):
            name = PENDING
            clear_auth(name)
            AUTH[name].update(state="error", error="login expired")
            PENDING_GRANT = None
        for name, job in list(AUTH_TIMERS.items()):
            elapsed = time.monotonic() - job["start"]
            a = AUTH[name]
            if account(name)["provider"] == "codex" and elapsed >= 1 and a["state"] == "pending":
                a.update(user_code="ABCD-1234", verification_uri="https://auth.openai.com/codex/device")
            if elapsed >= job["delay"]:
                a.update(state="error" if job.get("bad") else "ok", error=job.get("error", "Invalid authorization code") if job.get("bad") else "",
                         expires=0 if job.get("bad") else int(time.time()) + 3600,
                         user_code="", verification_uri="", authorize_url="", code_expires=0)
                del AUTH_TIMERS[name]
                if PENDING == name:
                    PENDING = None
                    PENDING_GRANT = None
        result = {"accounts": {a["id"]: dict((k, v) for k, v in AUTH[a["id"]].items()
                                  if k in ("state", "method", "expires", "error")) | {"mode": a["mode"]}
                               for a in CONFIG["accounts"]}}
        pending = AUTH.get(PENDING, {})
        result["login"] = dict(account=PENDING, **{k: pending.get(k, 0 if k == "code_expires" else "")
                                      for k in ("authorize_url", "user_code", "verification_uri", "code_expires")})
        for provider in ("claude", "codex"):
            name = first(provider)
            if name:
                result[provider] = dict(AUTH[name], mode=account(name)["mode"])
        return result


def masked(cfg):
    c = copy.deepcopy(cfg)
    for path in SECRETS:
        d = c
        for k in path[:-1]:
            d = d[k]
        if d.get(path[-1]):
            d[path[-1]] = MASK
    for a in c["accounts"]:
        a["token"] = MASK if a.get("token") else ""
    for provider in ("claude", "codex"):
        a = next((a for a in c["accounts"] if a["provider"] == provider), None)
        if a:
            c[provider] = copy.deepcopy(a)
    return c


def merge(dst, src, path=()):
    """Deep merge; '********' keeps the existing secret. Returns True if wifi changed."""
    wifi_changed = False
    for k, v in src.items():
        if isinstance(v, dict) and isinstance(dst.get(k), dict):
            wifi_changed |= merge(dst[k], v, path + (k,))
        else:
            if v == MASK and ((path + (k,)) in SECRETS or k == "token"):
                continue
            if k in dst and type(dst[k]) is not type(v) and not (isinstance(dst[k], (int, float)) and isinstance(v, (int, float))):
                continue  # ignore wrong types like the firmware would
            if path == ("wifi",) and dst.get(k) != v:
                wifi_changed = True
            dst[k] = v
    return wifi_changed


def merge_config(body):
    """Validate the desired list before any mutation; partial legacy posts affect first slots."""
    global PENDING
    body = copy.deepcopy(body)
    desired = None
    if "accounts" in body:
        entries = body.pop("accounts")
        if not isinstance(entries, list) or len(entries) > 6:
            raise ValueError("accounts must contain 0..6 entries")
        desired = []
        reserved = {a["id"] for a in CONFIG["accounts"]}
        reserved.update(e.get("id") for e in entries if isinstance(e, dict) and isinstance(e.get("id"), str))
        for e in entries:
            if not isinstance(e, dict):
                raise ValueError("invalid account")
            name = e.get("id")
            if "id" in e and (not isinstance(name, str) or not re.fullmatch(r"[a-z0-9_-]{1,12}", name)):
                raise ValueError("invalid account id")
            old = account(name)
            provider = e.get("provider", old["provider"] if old else None)
            if provider not in ("claude", "codex") or (old and provider != old["provider"]):
                raise ValueError("invalid provider or provider change")
            label = e.get("label", old.get("label", "") if old else "")
            if not isinstance(label, str) or len(label) > 16 or any(not 32 <= ord(c) <= 126 for c in label):
                raise ValueError("invalid label")
            if name is None:
                k = 1
                prefix = "c" if provider == "claude" else "x"
                while f"{prefix}{k}" in reserved:
                    k += 1
                name = f"{prefix}{k}"
                reserved.add(name)
            if any(a["id"] == name for a in desired):
                raise ValueError("duplicate account id")
            a = copy.deepcopy(old) if old else dict(id=name, provider=provider, label="", enabled=True,
                                                     mode="push", token="", account_id="", interval_min=5)
            merge(a, e)
            a["id"] = name
            if a.get("mode") not in ("push", "direct", "device"):
                a["mode"] = old["mode"] if old else "push"
            a["interval_min"] = max(1, min(1440, int(a["interval_min"])))
            desired.append(a)
    if desired is not None:
        keep = {a["id"] for a in desired}
        for name in list(AUTH):
            if name not in keep:
                clear_auth(name)
                del AUTH[name]
                PUSHED.pop(name, None)
        for a in desired:
            if a["id"] not in AUTH:
                clear_auth(a["id"])
        CONFIG["accounts"] = desired
    for provider in ("claude", "codex"):
        patch = body.pop(provider, None)
        name = first(provider)
        if desired is None and isinstance(patch, dict) and name:
            merge(account(name), patch)
    reboot = merge(CONFIG, body)
    CONFIG["display"]["acc_slide_sec"] = max(3, min(60, int(CONFIG["display"]["acc_slide_sec"])))
    return reboot


def weather(now):
    hour0 = int(now // 3600) * 3600
    hourly = []
    for i in range(24):
        t = hour0 + i * 3600
        lh = (t / 3600 + 7) % 24  # local hour in ICT
        temp = 21.5 + 4.2 * math.sin((lh - 9) / 24 * 2 * math.pi)
        pop = max(0, int(60 * math.sin((i - 8) / 24 * 2 * math.pi * 1.5)))
        code = 61 if pop > 45 else 3 if pop > 20 else 2 if 6 <= lh <= 18 else 1
        hourly.append({"t": t, "temp": round(temp, 1), "pop": pop, "code": code})
    day0 = int((now + 7 * 3600) // 86400) * 86400 - 7 * 3600
    codes = [2, 61, 80, 3, 0]
    daily = [{"t": day0 + d * 86400, "code": codes[d], "tmax": [26, 24, 23, 25, 27][d], "tmin": [19, 18, 17, 18, 20][d],
              "pop": [20, 80, 65, 30, 5][d], "sunrise": day0 + d * 86400 + 6 * 3600 + 21 * 60,
              "sunset": day0 + d * 86400 + 17 * 3600 + 15 * 60} for d in range(5)]
    lh = (now / 3600 + 7) % 24
    return {"ok": True, "updated": int(now - 240), "city": CONFIG["location"]["city"], "temp": 23.4, "feels": 24.1, "hum": 72,
            "code": 2, "is_day": 6 <= lh < 18, "wind": 9.4, "wind_dir": 135, "pressure": 1014, "uv": 4.2,
            "hourly": hourly, "daily": daily, "error": "", "units": CONFIG["units"]}


def quota(name, now):
    if name in PUSHED:
        q = copy.deepcopy(PUSHED[name])
    elif account(name)["provider"] == "claude":
        q = {"plan": "pro" if OPTS["pro"] else "max", "five_hour": {"pct": 78.0, "reset": int(now + 2 * 3600 + 13 * 60)},
             "seven_day": {"pct": 34.0, "reset": int(now + 4 * 86400 + 5 * 3600)},
             "extra": [{"label": "7d Opus", "pct": 0.0, "reset": 0}, {"label": "7d Sonnet", "pct": 18.0, "reset": int(now + 4 * 86400)}],
             "error": "", "updated": int(now - 95)}
        if OPTS["pro"]:
            q["extra"] = []
    else:
        q = {"plan": "plus", "five_hour": {"pct": 23.0, "reset": int(now + 3 * 3600 + 41 * 60)},
             "seven_day": {"pct": 91.0, "reset": int(now + 1 * 86400 + 7 * 3600)},
             "extra": [{"label": "Credits", "pct": -1, "reset": 0, "text": "0"}],
             "error": "", "updated": int(now - 130)}
    c = account(name)
    q.update({"id": c["id"], "provider": c["provider"], "label": c["label"], "enabled": c["enabled"], "mode": c["mode"], "interval_min": c["interval_min"], "ok": not q.get("error")})
    a = auth_status()["accounts"][name]
    q["auth"] = "ok" if a["state"] == "refreshing" else a["state"]
    if c["mode"] == "device" and a["state"] not in ("ok", "refreshing"):
        q.update(ok=False, error=a["error"], updated=0)
    return q


def history(name, now):
    name = account(name)["provider"]
    pts = []
    end = int(now // 900) * 900
    for i in range(96):
        t = end - (95 - i) * 900
        if name == "codex" and i < 60:
            continue  # simulate device booted / no data for first hours
        h = t / 3600
        cyc = (h % 5) / 5
        active = 0.35 + 0.65 * max(0.0, math.sin((h + 7 - 8) / 24 * 2 * math.pi))
        if name == "claude":
            p5 = min(100, cyc * 95 * active + 5 * math.sin(i / 7))
            p7 = 22 + i / 95 * 12
        else:
            p5 = min(100, cyc * 45 * active)
            p7 = 80 + (i - 60) / 35 * 11
        if 50 <= i < 53:
            pts.append([t, -1, -1])  # gap (bridge offline)
            continue
        pts.append([t, round(max(0, p5)), round(p7)])
    return {"interval": 900, "points": pts}


class H(SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw):
        super().__init__(*a, directory=WEB, **kw)

    def log_message(self, fmt, *args):
        if "/api/" in (args[0] if args else ""):
            super().log_message(fmt, *args)

    def send_json(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b"{}"
        try:
            return json.loads(raw or b"{}")
        except ValueError:
            return None

    def authed(self):
        key = CONFIG.get("api_key")
        return not key or self.headers.get("X-API-Key") == key

    def logged_in(self):
        return self.headers.get("X-Session", "") in LOGIN["sessions"]

    def new_session(self):
        token = secrets.token_hex(16)
        LOGIN["sessions"].add(token)
        return self.send_json({"ok": True, "token": token})

    def login_required(self):
        return self.send_json({"ok": False, "error": "login required"}, 401)

    def do_account(self, path):
        given = self.headers.get("X-Password", "")
        if path == "/api/logout":
            LOGIN["sessions"].discard(self.headers.get("X-Session", ""))
            return self.send_json({"ok": True})
        if path == "/api/login":
            if not LOGIN["password"]:
                return self.send_json({"ok": False, "error": "no password set"}, 403)
            if given != LOGIN["password"]:
                return self.send_json({"ok": False, "error": "wrong password"}, 401)
            return self.new_session()
        if LOGIN["password"]:
            if not self.logged_in():
                return self.login_required()
            if given != LOGIN["password"]:
                return self.send_json({"ok": False, "error": "wrong password"}, 401)
        elif not self.authed():
            return self.send_json({"ok": False, "error": "invalid api key"}, 401)
        new = self.headers.get("X-New-Password", "")
        if not 6 <= len(new) <= 64:
            return self.send_json({"ok": False, "error": "bad password"}, 400)
        LOGIN["password"] = new
        LOGIN["sessions"].clear()
        return self.new_session()

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type, X-API-Key")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.end_headers()

    def do_GET(self):
        u = urlparse(self.path)
        now = time.time()
        if u.path.startswith("/api/") and u.path not in PUBLIC_GET and not self.logged_in():
            return self.login_required()
        if u.path == "/api/session":
            return self.send_json({"password_set": bool(LOGIN["password"]), "logged_in": self.logged_in()})
        if u.path == "/api/status":
            result = {
                "device": {"name": CONFIG["device_name"], "fw": "1.2.0", "ip": "192.168.4.1" if AP_MODE else "192.168.1.50",
                           "rssi": -58, "ssid": "" if AP_MODE else CONFIG["wifi"]["ssid"], "uptime": int(now - BOOT), "heap": 118432, "time": int(now), "ap_mode": AP_MODE},
                "weather": weather(now), "alerts": CONFIG["alerts"],
                "accounts": [quota(a["id"], now) for a in CONFIG["accounts"]]}
            for provider in ("claude", "codex"):
                name = first(provider)
                if name:
                    result[provider] = next(a for a in result["accounts"] if a["id"] == name)
            return self.send_json(result)
        if u.path == "/api/history":
            query = parse_qs(u.query, keep_blank_values=True)
            if "account" in query:
                name = query["account"][0]
            else:
                p = query.get("provider", ["claude"])[0]
                if p not in ("claude", "codex"):
                    return self.send_json({"error": "bad provider"}, 400)
                name = first(p)
            if account(name) is None:
                return self.send_json({"error": "unknown account"}, 404)
            return self.send_json(history(name, now))
        if u.path == "/api/config":
            return self.send_json(masked(CONFIG))
        if u.path == "/api/auth/status":
            return self.send_json(auth_status())
        if u.path == "/api/wifi/scan":
            SCAN["calls"] += 1
            if SCAN["calls"] % 3 != 0:
                return self.send_json({"scanning": True})
            return self.send_json({"networks": [
                {"ssid": "HomeWiFi", "rssi": -48, "secure": True}, {"ssid": "HomeWiFi", "rssi": -71, "secure": True},
                {"ssid": "Cafe Sữa Đá", "rssi": -63, "secure": False}, {"ssid": "TP-Link_5G_8A2C", "rssi": -70, "secure": True},
                {"ssid": "VNPT-Fiber", "rssi": -82, "secure": True}]})
        if u.path.startswith("/api/"):
            return self.send_json({"error": "not found"}, 404)
        if u.path == "/":
            self.path = "/index.html"
        return super().do_GET()

    def do_POST(self):
        global PENDING, PENDING_GRANT
        u = urlparse(self.path)
        if u.path in ("/api/login", "/api/logout", "/api/password", "/api/ota", "/api/push"):
            if u.path != "/api/push":
                self.rfile.read(int(self.headers.get("Content-Length") or 0))
            if u.path == "/api/ota":
                return self.send_json({"ok": True}) if self.logged_in() else self.login_required()
            if u.path != "/api/push":
                return self.do_account(u.path)
            if not self.authed():
                return self.send_json({"ok": False, "error": "invalid api key"}, 401)
        elif not self.logged_in():
            self.rfile.read(int(self.headers.get("Content-Length") or 0))
            return self.login_required()
        b = self.body()
        if b is None:
            return self.send_json({"ok": False, "error": "bad json"}, 400)
        if not isinstance(b, dict):
            return self.send_json({"ok": False, "error": "expected object"}, 400)
        if u.path.startswith("/api/auth/"):
            parts = u.path.strip("/").split("/")
            action = parts[-1]
            with AUTH_LOCK:
                if action == "cancel":
                    if PENDING:
                        owner, saved = PENDING, PENDING_GRANT
                        clear_auth(owner)
                        if saved:
                            AUTH[owner] = saved
                        PENDING_GRANT = None
                    return self.send_json({"ok": True})
                query = parse_qs(u.query, keep_blank_values=True)
                name = first(parts[2]) if len(parts) == 4 and parts[2] in ("claude", "codex") else query.get("account", [None])[0]
                c = account(name)
                if c is None:
                    return self.send_json({"ok": False, "error": "unknown account"}, 404)
                provider = c["provider"]
                if action in ("start", "token") and PENDING is not None and (action == "start" or PENDING != name):
                    return self.send_json({"ok": False, "error": "another login is in progress"}, 409)
                a = AUTH[name]
                if action in ("finish", "token") and provider != "claude":
                    return self.send_json({"ok": False, "error": "Claude only"}, 400)
                if action == "logout":
                    clear_auth(name)
                    PUSHED.pop(name, None)
                elif action == "start":
                    c["mode"] = "device"
                    PENDING_GRANT = copy.deepcopy(AUTH[name])
                    clear_auth(name)
                    a = AUTH[name]
                    a["code_expires"] = int(time.time()) + 600
                    a.update(state="pending", method="device_code" if provider == "codex" else "oauth")
                    PENDING = name
                    if provider == "codex":
                        a["code_expires"] = int(time.time()) + 600
                        AUTH_TIMERS[name] = {"start": time.monotonic(), "delay": 15}
                    else:
                        a["authorize_url"] = "https://claude.ai/oauth/authorize?client_id=mock-aiq&response_type=code&state=mock-state&code_challenge=mock-pkce&code_challenge_method=S256"
                        return self.send_json({"ok": True, "authorize_url": a["authorize_url"]})
                elif provider == "claude" and action == "finish":
                    code = str(b.get("code", "")).strip()
                    if not code or a["state"] != "pending" or a["method"] != "oauth":
                        return self.send_json({"ok": False, "error": "start OAuth and enter a code"}, 400)
                    AUTH_TIMERS[name] = {"start": time.monotonic(), "delay": 2, "bad": code.split("#")[0] == "bad"}
                elif provider == "claude" and action == "token":
                    token = str(b.get("token", "")).strip()
                    if not token.startswith("sk-ant-oat"):
                        return self.send_json({"ok": False, "error": "invalid setup token"}, 400)
                    clear_auth(name)
                    c["mode"] = "device"
                    AUTH[name].update(state="ok", method="setup_token", expires=int(time.time()) + 365 * 86400)
                    if token.endswith("-no-profile") or token.endswith("-expired"):
                        AUTH_TIMERS[name] = {"start": time.monotonic(), "delay": 2, "bad": True,
                                             "error": "setup-token lacks profile; use OAuth" if token.endswith("-no-profile") else "login again"}
                else:
                    return self.send_json({"ok": False, "error": "not found"}, 404)
            return self.send_json({"ok": True})
        if u.path == "/api/config":
            try:
                with AUTH_LOCK:
                    rb = merge_config(b)
            except ValueError as error:
                return self.send_json({"ok": False, "error": str(error)}, 400)
            return self.send_json({"ok": True, "reboot": rb})
        if u.path == "/api/push":
            p = b.get("provider")
            if "provider" in b and p not in ("claude", "codex"):
                return self.send_json({"ok": False, "error": "bad provider"}, 400)
            name = b.get("account") if "account" in b else first(p)
            c = account(name)
            if c is None:
                return self.send_json({"ok": False, "error": "unknown account"}, 404)
            if p is not None and c["provider"] != p:
                return self.send_json({"ok": False, "error": "account/provider mismatch"}, 400)
            b["updated"] = int(time.time())
            PUSHED[name] = b
            return self.send_json({"ok": True})
        if u.path in ("/api/refresh", "/api/reboot", "/api/factory-reset"):
            if u.path == "/api/factory-reset":
                CONFIG["api_key"] = ""
                LOGIN["password"] = ""
                LOGIN["sessions"].clear()
                with AUTH_LOCK:
                    for name in list(AUTH):
                        clear_auth(name)
                    AUTH.clear()
                    AUTH_TIMERS.clear()
                    PUSHED.clear()
                    CONFIG.clear()
                    CONFIG.update(copy.deepcopy(DEFAULT_CONFIG))
                    for a in CONFIG["accounts"]:
                        clear_auth(a["id"])
            return self.send_json({"ok": True})
        return self.send_json({"error": "not found"}, 404)


def main():
    global AP_MODE
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--api-key", default="")
    ap.add_argument("--ap", action="store_true")
    ap.add_argument("--claude-pro", action="store_true")
    ap.add_argument("--device-mode", action="store_true")
    ap.add_argument("--accounts", type=int, choices=range(7), default=2, help="number of accounts (0..6)")
    a = ap.parse_args()
    CONFIG["api_key"] = a.api_key
    AP_MODE = a.ap
    OPTS["pro"] = a.claude_pro
    entries = copy.deepcopy(CONFIG["accounts"][:a.accounts])
    for i in range(2, a.accounts):
        provider = "claude" if i % 2 == 0 else "codex"
        entries.append(dict(id=f"{provider}{i}", provider=provider, label=f"Account {i+1}",
                            enabled=True, mode="push", token="", interval_min=5))
    merge_config({"accounts": entries})
    if a.device_mode:
        for c in CONFIG["accounts"]:
            c["mode"] = "device"
    srv = ThreadingHTTPServer(("0.0.0.0", a.port), H)
    print(f"Mock AIQ device on http://localhost:{a.port}/  (web root: {WEB})")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
