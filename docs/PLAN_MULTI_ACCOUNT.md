# Plan — Multiple Claude / Codex accounts + account slideshow on the TFT

Status: approved plan, to be implemented by Codex in 3 phases. Read `docs/CONTRACT.md` first;
this plan amends it (update CONTRACT.md §5–§10 as part of Phase 1).

## 0. Goal

- The device tracks **N accounts** (any mix of Claude and Codex), not exactly one per provider.
- Each account has its own mode (`push` | `direct` | `device`), credentials, quota, 24 h history, login.
- The TFT **slides through the accounts' quotas** (overview carousel + one detail page per account).
- WebUI manages accounts (add / rename / remove / reorder, per-account login) and shows all of them.
- The Rust bridge can push several accounts (several credential files per provider).
- Existing single-account installs keep working after OTA with **no reconfiguration**.

## 1. Hard constraints

- ESP32-WROOM, **no PSRAM**. Keep the added static RAM under ~12 KB. Free heap after boot must stay
  ≥ 60 KB and max alloc block ≥ 40 KB (TLS needs it). Log both at boot (`log_i`).
- `MAX_ACCOUNTS = 6` (`#define` in `app_state.h`, total across providers).
- Only **one login flow may be pending at a time** (device-wide). The large login fields
  (`authorize_url[768]`, PKCE verifier, device-code ids) live in ONE shared pending-login struct, not per
  account. Starting a login for account B while A is pending → 409 `"another login is in progress"`.
- Net task stays strictly sequential (one TLS at a time). Do not create more tasks.
- TFT text ASCII only. LVGL v8 API. Only the visible page exists (current memory strategy).
- Do not reintroduce a Python bridge. Bridge is `bridge/rust` only.
- Secrets never in config JSON responses (mask `********`), never on Serial (first 6 chars max).

## 2. Data model (`src/app_state.h`, `src/config.h`)

```cpp
#define MAX_ACCOUNTS 6
#define ACC_ID_LEN   13   // 12 chars + NUL, [a-z0-9_-], NVS-key safe (<=15)
#define ACC_LABEL_LEN 17  // 16 chars ASCII shown on TFT

struct AccountCfg {               // config.h
  char     id[ACC_ID_LEN];        // stable, unique, never reused while the account exists
  Provider provider;
  char     label[ACC_LABEL_LEN];  // "" -> UI shows provider name
  bool     enabled = true;
  ProvMode mode = MODE_PUSH;
  String   token;                 // direct mode
  String   account_id;            // codex direct mode
  uint16_t interval_min = 5;
};
// AppConfig: replace `ProviderCfg claude, codex` with
//   AccountCfg accounts[MAX_ACCOUNTS]; uint8_t account_n;
// + display: bool acc_slide = true; uint16_t acc_slide_sec = 6;

struct AccountState {             // app_state.h — one per slot, index == config slot
  QuotaData   quota;
  HistoryRing history;
  AuthInfoLite auth;              // state, method, expires, error[48] (no big URL/code buffers)
  uint32_t    rev = 0;
};
struct PendingLogin {             // app_state.h — single, device-wide
  int8_t   slot = -1;             // account slot being logged in, -1 = none
  uint32_t code_expires;
  char authorize_url[768], user_code[32], verification_uri[96];
};
// AppState: AccountState acc[MAX_ACCOUNTS]; PendingLogin login; uint32_t rev_accounts;
//   (rev_accounts bumps when the account LIST changes: add/remove/reorder/rename)
```

Rules:
- Slot index is the runtime handle; `id` is the external handle (API, NVS, bridge).
- Removing an account: erase its auth NVS blob, clear its `AccountState`, compact the arrays
  (move later slots down under the lock, keep their history), bump `rev_accounts`.
- Helper: `int account_find(const char* id)`, `int account_first(Provider p)` (under lock).

## 3. Config JSON + migration (`src/config.cpp`)

New shape (replaces top-level `claude` / `codex`):
```json
"accounts":[
  {"id":"claude","provider":"claude","label":"","enabled":true,"mode":"push","token":"","interval_min":5},
  {"id":"codex","provider":"codex","label":"","enabled":true,"mode":"push","token":"","account_id":"","interval_min":5},
  {"id":"work","provider":"claude","label":"Work","enabled":true,"mode":"device","token":"","interval_min":5}],
"display":{..., "acc_slide":true, "acc_slide_sec":6}
```
- **Migration on load:** if `accounts` is absent, build it from legacy `claude` / `codex` objects with
  ids `"claude"` and `"codex"` (exactly these ids → the existing NVS auth blobs `aiqauth/claude` and
  `aiqauth/codex` load unchanged, and old bridges that push `provider` only still land correctly).
  Fresh device default = those same two accounts.
- `POST /api/config` with `accounts`: the array is the full desired list (order = display order).
  Entries match existing ones by `id`; entries without `id` are new (device generates
  `c1..`, `x1..` style unique ids). Missing existing ids are removed (see §2 removal). Token
  `"********"` keeps the existing secret of that id. Changing an account's `provider` is rejected (400).
  Validate: ≤ MAX_ACCOUNTS, ids unique and `[a-z0-9_-]{1,12}`, label ASCII printable ≤16.
- Legacy partial posts `{"claude":{...}}` / `{"codex":{...}}` still accepted → apply to
  `account_first(provider)`.
- Factory reset: `Preferences("aiqauth").clear()` instead of per-key erase.

## 4. Net / auth (`src/net/*`)

- `net_task.cpp`: jobs = `JOB_WEATHER` + one job per account slot (`JOB_ACC0 + i`). Signature per job
  includes account id + mode + token tail. When the account list changes (`rev_accounts`) rebuild all
  account jobs (reset backoff). Keep "one due job per loop iteration".
- `quota.cpp`: `claude_fetch()` / `codex_fetch()` become `account_fetch(int slot)` dispatching on
  provider; all `g_state.quota[p]` → `g_state.acc[slot].quota`. Stale-result guard (`usage_current`)
  must also check the slot still holds the same account id (list may change during the GET).
- `history_sample_all`: iterate slots.
- `auth.cpp`: per-slot `Tokens` (access/refresh/expiry/account) keyed by account **id** in NVS
  namespace `aiqauth` (key = id). `s_login`/PKCE/device-code → single pending login bound to a slot +
  account id. All public functions take `int slot` instead of `Provider`. Logout/removal invalidates
  in-flight work via the existing generation counter (per slot).
- `net_apply_push(body)`: target = `body.account` (id) if present → that slot, must match `provider`
  if both given; else `account_first(provider)`. Unknown id → 404 `"unknown account"`. Pushing to an
  account whose mode is not `push` is still accepted (current behavior) .

## 5. REST API (`src/web/web_server.cpp`) — update CONTRACT.md §7/§10

- `GET /api/status`: add `"accounts":[{ "id","provider","label","enabled","mode","ok","updated","error",
  "plan","five_hour","seven_day","extra","auth","interval_min" }]` in display order.
  Keep legacy `"claude"` / `"codex"` keys = first account of that provider (or omitted if none).
  Watch the response size: build with a sized `JsonDocument`, stream with `AsyncResponseStream`.
- `GET /api/history?account=<id>` (legacy `provider=` → first account of provider).
- `GET /api/auth/status` → `{"login":{"account":"<id>|null","authorize_url","user_code",
  "verification_uri","code_expires"}, "accounts":{"<id>":{"mode","method","state","expires","error"}}}`.
- `POST /api/auth/start?account=<id>` (Claude → returns `authorize_url`; Codex → device code via status
  poll), `POST /api/auth/finish?account=<id>` body `{"code":..}`, `POST /api/auth/token?account=<id>`
  (Claude setup-token), `POST /api/auth/logout?account=<id>`, `POST /api/auth/cancel` (drops pending login).
  Keep the old `/api/auth/claude/*` and `/api/auth/codex/*` routes as aliases to the first account.
- `POST /api/push` body gains optional `"account":"<id>"`.

## 6. TFT UI (`src/ui/*`, `src/display/*`)

Pages become dynamic: `Overview, Account[0..n-1] (enabled only), Weather, System`.
- `ui_internal.h`: replace `PAGE_CLAUDE/PAGE_CODEX` with a page descriptor
  `{ kind: OVERVIEW|ACCOUNT|WEATHER|SYSTEM, slot }`; build the page list from the snapshot whenever
  `rev_accounts`/config changes. Page dots: one per page, cap at 10 dots (if more pages, show
  "3/9"-style label instead of dots). Dirty bits: `DIRTY_ACC` (any account data) + `DIRTY_ACCLIST`.
- `UiSnapshot`: `AccountView acc[MAX_ACCOUNTS]` (quota, auth-lite, label, provider, mode, enabled),
  `PendingLogin` copy, `UiHist` per slot. Chart buffers in `ui_quota.cpp`: keep only TWO static
  buffer sets (incoming + outgoing page) indexed by a toggle, not one per account.
- **Overview carousel (the "slide" feature):** the right column keeps 2 quota cards but shows
  accounts in pairs: page k shows accounts 2k, 2k+1. Every `acc_slide_sec` (when `acc_slide` and >2
  enabled accounts) animate to the next pair (slide-up of the two card contents, or fade 200 ms —
  reuse the cards, just update their content + a short `lv_anim` on y/opa; do NOT rebuild screens).
  Vertical swipe on the right column = next/previous pair manually (horizontal swipe remains page
  navigation). Small indicator "1/3" under the cards. Pause the carousel 30 s after a touch.
  Odd count: last pair shows one card + an empty placeholder; ≤2 accounts: static, no indicator.
- Card title = `label` if set, else provider name; accent color by provider (Claude coral, Codex teal),
  plus a 2-char badge of the label initials so two Claude accounts are distinguishable.
- **Account detail page** = current `page_quota_*` parameterized by slot (title bar shows
  "Claude · Work"). Auto-rotate cycles Overview → each account → Weather.
- Auth panel (`ui_auth.h`): device-mode account with state none/error → "Login in WebUI"; the account
  that owns the pending login shows user code + QR (Codex). Overview banner if any login pending.
- Top bar alert: iterate all enabled accounts.
- After changes: verify heap/LVGL pool usage on the overview with 6 accounts (`lv_mem_monitor`).

## 7. WebUI (`web/*`)

- Dashboard: one card per account from `status.accounts` (grid, wraps), title = label or provider,
  provider color, mode badge, gauges, extras, history chart (`/api/history?account=`), login CTA.
- Settings → new "Accounts" section replacing the fixed Claude/Codex blocks: list with drag/up-down
  reorder, enable toggle, label, provider (read-only after creation), mode, interval, token /
  account_id (direct), login / logout buttons (device), delete (confirm). "Add account" button with
  provider choice, disabled at 6. Save posts the full `accounts` array.
- Login modal per account using the new `/api/auth/*?account=` endpoints; show "another login in
  progress" with a Cancel button.
- Display settings: "Slide accounts on overview" toggle + seconds (3–60).
- Bridge help section: show each push-mode account's id and the matching bridge config line.
- All new strings bilingual (vi/en) in the existing `T` table. Rebuild `src/web/web_assets.h` via the
  PlatformIO pre-script (do not hand-edit it).

## 8. Bridge (`bridge/rust`)

- Config: keep `claude_creds` / `codex_auth` (→ device accounts `claude` / `codex`, as today). Add
  repeatable lines `account = 'provider|device_account_id|path'`, e.g.
  `account = 'claude|work|C:\Users\me\.claude-work\.credentials.json'`
  `account = 'codex|home|C:\Users\me\.codex-home\auth.json'`.
  (`parse_config` must collect repeated `account` keys into a Vec.) CLI: `--account provider|id|path`
  repeatable.
- `run_cycle` iterates configured accounts (default = the two legacy ones, filtered by `only`);
  failures/backoff keyed per account id; push body includes `"account":"<id>"`.
- Tray: tooltip/menu lists every account (`id: 5h x% 7d y%`); icon color = worst account.
- Tests: parse_config with repeated accounts, push body contains account, legacy config unchanged.
- README (bridge): how to run several Claude/Codex logins on one PC (`CLAUDE_CONFIG_DIR`,
  `CODEX_HOME`) and point the bridge at each file.

## 9. Phases (each ends with a clean build; commit per phase)

**Phase 1 — core + contract** (`app_state.*`, `config.*`, `net/*`, `web/web_server.cpp`, `web/ota.cpp` if
touched, `docs/CONTRACT.md`). Keep UI and WebUI compiling with a minimal shim (UI reads account
slots 0/1 only) so the build is green. Bump `FW_VERSION` to `1.2.0`.
Verify: `pio run -e cyd35r` and `pio run -e cyd35c` succeed; RAM report in build output does not grow
by more than 12 KB vs. `main`; `tools/mock_server.py` updated to serve the new `/api/status`
shape and `accounts` config.

**Phase 2 — TFT UI** (`src/ui/*`): dynamic pages, overview carousel, account detail pages.
Verify: both envs build; RAM/flash numbers reported.

**Phase 3 — WebUI + bridge** (`web/*`, `bridge/rust/*`, `bridge/README.md`, `README.md`).
Verify: both envs build (assets regenerated); `cargo test` and `cargo clippy -- -D warnings` in
`bridge/rust` pass; WebUI works against `tools/mock_server.py` with 0, 1, 3 and 6 accounts.

## 10. Acceptance checklist

- [ ] Old NVS config (legacy `claude`/`codex`) boots into 2 accounts, device-mode logins preserved.
- [ ] Old bridge (no `account` field) still updates the first Claude/Codex account.
- [ ] 6 accounts: overview slides pairs every N s, swipe up/down works, detail pages for each.
- [ ] Add/remove/reorder/rename in WebUI reflected on TFT without reboot; removed account's auth
      blob erased.
- [ ] Two Claude device-mode accounts can each log in (sequentially) and refresh independently.
- [ ] Concurrent login attempt → 409; cancel works.
- [ ] Free heap ≥ 60 KB / max block ≥ 40 KB after boot with 6 accounts (log line).
- [ ] No secrets in `/api/config`, `/api/auth/status`, Serial.
- [ ] Builds: cyd35r, cyd35c; bridge tests + clippy green.
