# Usage APIs: verified facts (W4)

Verified on 2026-12-05 from a Windows 11 PC with real Claude Pro and ChatGPT Plus logins.
All calls were read-only GETs. No token was refreshed. Values below are samples, and
identifiers (email, uuid, user_id) are left out.

## 0. Differences from CONTRACT.md §5 (for coordinator / W1 firmware)

| # | Contract says | Reality | Impact |
|---|---|---|---|
| D1 | Claude `seven_day_opus` / `seven_day_sonnet` are objects | On a Pro account both are **`null`**. They may only appear on some plans. | The firmware/bridge must handle `null`. The bridge only emits the "7d Opus"/"7d Sonnet" extras when the object is present, so `extra` is often `[]` for Claude. |
| D2 | Claude window = `{utilization, resets_at}` | Also has `utilization_precise` (one decimal, e.g. 20.4 while `utilization` = 21.0). `utilization` looks rounded up. Also `limit_dollars`, `used_dollars`, `remaining_dollars`, `locked_reason`. | Prefer `utilization_precise` and fall back to `utilization`. The bridge does this. |
| D3 | Claude top-level keys = 5 | ~40 top-level keys, most of them `null` codenames (`tangelo`, `iguana_necktie`, ...). There is also a new **`limits[]`** array (`kind` `session`/`weekly_all`, `percent`, `percent_precise`, `severity`, `resets_at`, `is_active`) plus `spend{}` and `seven_day_breakdown{}`. | The response is **~2.5 KB** and is sent with `Transfer-Encoding: chunked` (no Content-Length). On ESP32 in direct mode, use an ArduinoJson **filter** (`five_hour`, `seven_day`, `seven_day_opus`, `seven_day_sonnet`, `extra_usage`) so you do not deserialize everything. |
| D4 | `resets_at` example has 3 fraction digits | Real values have **6** fraction digits: `2026-12-05T04:49:59.829870+00:00`. | The firmware ISO parser must take a variable-length fraction (or parse only the first 19 chars + offset). |
| D5 | Claude headers: `anthropic-beta`, `User-Agent: claude-code/2.0.0` required | Today, calls succeed **without** `anthropic-beta` and with any User-Agent. | Keep sending both anyway. They are cheap and future-proof. |
| D6 | Codex `ChatGPT-Account-Id` required | Today the call succeeds **without** it, and with a `Python-urllib` User-Agent. | Keep sending it. Accounts with several workspaces need it to pick the right one. |
| D7 | Codex `credits` = `{has_credits, unlimited, balance}` | Also has `overage_limit_reached`, `approx_local_messages[2]`, `approx_cloud_messages[2]`. Top level also has `user_id`, `account_id`, **`email`** (PII), `code_review_rate_limit`, `additional_rate_limits`, `model_usage{}`, `spend_control{}`, `rate_limit_reached_type`, `promo`, `rate_limit_reset_credits{}`. | Do not store or log `email`. Use a filter in direct mode. |
| D8 | Cloudflare may block non-browser TLS | **Not observed.** Python `urllib` (OpenSSL, non-browser JA3) got 200 from both hosts. Both are behind Cloudflare (`Server: cloudflare`, `CF-RAY` header). | Direct mode from ESP32 is plausible but **not verified on hardware**. See §5. |
| D9 | Claude plan from somewhere | `~/.claude/.credentials.json` → `claudeAiOauth.subscriptionType` (`"pro"`; expected `"max"`, `"team"`, `"enterprise"`). The fallback is `GET /api/oauth/profile` → `organization.organization_type` (`"claude_pro"`) or `account.has_claude_max` / `has_claude_pro`. | Push schema `plan` = `subscriptionType` as is. |
| D10 | Codex token lifetime not stated | The Codex `access_token` JWT lives **10 days** (`exp - iat = 864000`). The Claude access token is short-lived (hours: 6.8 h were left on `expiresAt` when checked; community notes say ~8 h). | Direct mode with a pasted token works ~10 days for Codex, but only hours for Claude. Push mode is the practical choice for Claude. |

The push schema (§7) does not change.

## 1. Claude: `GET https://api.anthropic.com/api/oauth/usage`

Headers:
```
Authorization: Bearer <claudeAiOauth.accessToken>    # sk-ant-oat01-..., 108 chars
anthropic-beta: oauth-2025-04-20
User-Agent: claude-code/2.0.0
Accept: application/json
```

Response 200 (trimmed: all-null codename keys removed, sample numbers):
```json
{
  "five_hour":  {"utilization": 21.0, "utilization_precise": 20.4,
                 "resets_at": "2026-12-05T04:49:59.829870+00:00",
                 "limit_dollars": null, "used_dollars": null, "remaining_dollars": null, "locked_reason": null},
  "seven_day":  {"utilization": 23.0, "utilization_precise": 22.6,
                 "resets_at": "2026-12-09T20:59:59.829895+00:00", "...": null},
  "seven_day_oauth_apps": null,
  "seven_day_opus": null,
  "seven_day_sonnet": null,
  "seven_day_cowork": null,
  "extra_usage": {"is_enabled": false, "monthly_limit": null, "used_credits": null, "utilization": null,
                  "currency": null, "decimal_places": null, "disabled_reason": null, "user_disabled": false,
                  "spend_limit_reached": false, "credits_can_pay": "no", "credits_ever_enabled": false,
                  "daily": null, "weekly": null},
  "limits": [
    {"kind": "session",    "group": "session", "percent": 21, "percent_precise": 20.4, "severity": "normal",
     "resets_at": "2026-12-05T04:49:59.829870+00:00", "scope": null, "is_active": false},
    {"kind": "weekly_all", "group": "weekly",  "percent": 23, "percent_precise": 22.6, "severity": "normal",
     "resets_at": "2026-12-09T20:59:59.829895+00:00", "scope": null, "is_active": true}
  ],
  "spend": {"used": {"amount_minor": 0, "currency": "USD", "exponent": 2}, "limit": null, "percent": 0,
            "severity": "normal", "enabled": false, "...": "..."},
  "seven_day_breakdown": {"as_of": "...", "window_started_at": "...",
     "rows": [{"key": "claude_code", "display_name": "Claude Code", "percent": 99, "percent_of_limit": 23},
              {"key": "chat", "display_name": "Chats", "percent": 0, "percent_of_limit": 0}]},
  "member_dashboard_available": false
}
```

Errors:
- Invalid or expired token → `401 {"type":"error","error":{"type":"authentication_error","message":"OAuth access token is invalid."},"request_id":"req_..."}`
- Community reports (early 2026) describe **persistent 429** on this endpoint when it is polled often, sometimes with `retry-after: 0`. Poll at most every 2–5 min, back off on 429, and keep the last good data.

Plan / profile: `GET https://api.anthropic.com/api/oauth/profile` (same headers) →
`{"account":{"has_claude_max":false,"has_claude_pro":true,...},"organization":{"organization_type":"claude_pro","rate_limit_tier":"default_claude_ai","subscription_status":"active",...},"application":{"slug":"claude-code"},"scopes":[...]}`.
It also returns the user's name and email, so do not log it.

### Credentials file `~/.claude/.credentials.json` (keys only)
```
claudeAiOauth.accessToken        str  sk-ant-oat01-... (108)
claudeAiOauth.refreshToken       str  sk-ant-ort01-... (108)
claudeAiOauth.expiresAt          int  epoch **milliseconds**
claudeAiOauth.refreshTokenExpiresAt int epoch ms
claudeAiOauth.scopes             list ["user:file_upload","user:inference","user:mcp_servers","user:plugins","user:profile","user:sessions:claude_code"]
claudeAiOauth.subscriptionType   str  "pro" | "max" | ...
claudeAiOauth.subscriptionTypeSource str
claudeAiOauth.rateLimitTier      str  "default_claude_ai"
organizationUuid                 str
```
Locations: Windows `%USERPROFILE%\.claude\.credentials.json`, Linux/WSL `~/.claude/.credentials.json`
(or `$CLAUDE_CONFIG_DIR/.credentials.json`). macOS stores it in the **login Keychain**, service
`Claude Code-credentials` (`security find-generic-password -s "Claude Code-credentials" -w`) with the same
JSON as the file. The bridge reads it on macOS through `/usr/bin/security` (stdout is parsed, never logged),
then falls back to the file.

### Mapping → push schema
| push | source |
|---|---|
| `plan` | `claudeAiOauth.subscriptionType` (fallback: profile `organization_type` minus `claude_`) |
| `five_hour.pct` | `five_hour.utilization_precise` ?? `five_hour.utilization` (0..100), null → -1 |
| `five_hour.reset` | ISO `five_hour.resets_at` → epoch s, null → 0 |
| `seven_day.*` | same from `seven_day` |
| `extra[] "7d Opus"` | `seven_day_opus` only if not null |
| `extra[] "7d Sonnet"` | `seven_day_sonnet` only if not null |
| `extra[] "Extra usage"` | only if `extra_usage.is_enabled`. `pct` = `utilization`, `text` = `used/limit` scaled by `10^decimal_places`. This scaling is best effort: it is not verified, because extra usage is disabled on the test account. |

## 2. Codex: `GET https://chatgpt.com/backend-api/wham/usage`

Headers:
```
Authorization: Bearer <tokens.access_token>     # JWT, ~1800 chars
ChatGPT-Account-Id: <tokens.account_id>          # uuid
User-Agent: codex_cli_rs/0.50.0
Accept: application/json
```

Response 200 (sample numbers, identifiers removed):
```json
{
  "user_id": "<id>", "account_id": "<uuid>", "email": "<pii>",
  "plan_type": "plus",
  "rate_limit": {"allowed": true, "limit_reached": false,
    "primary_window":   {"used_percent": 29, "limit_window_seconds": 18000,  "reset_after_seconds": 5825,   "reset_at": 1796446375},
    "secondary_window": {"used_percent": 10, "limit_window_seconds": 604800, "reset_after_seconds": 447837, "reset_at": 1796888387}},
  "code_review_rate_limit": null,
  "additional_rate_limits": null,
  "model_usage": {"<model>": {"available": true, "available_at": null, "credits_would_enable": false}},
  "credits": {"has_credits": false, "unlimited": false, "overage_limit_reached": false, "balance": "0",
              "approx_local_messages": [0, 0], "approx_cloud_messages": [0, 0]},
  "spend_control": {"reached": false, "individual_limit": null},
  "rate_limit_reached_type": null,
  "promo": null,
  "rate_limit_reset_credits": {"available_count": 2, "applicable_available_count": 0}
}
```
`used_percent` is an **integer** 0..100. `reset_at` is epoch **seconds**. The contract shape matches.

Errors: bad token → `401 {"detail":"Could not parse your authentication token. Please try signing in again."}`.

### Auth file `~/.codex/auth.json` (keys only)
```
auth_mode            str  "chatgpt"
OPENAI_API_KEY       null (set instead of tokens when logged in with an API key → no plan limits)
tokens.id_token      str  JWT (~1 h lifetime, not needed)
tokens.access_token  str  JWT (10 days lifetime; claims include chatgpt_plan_type, chatgpt_account_id, exp)
tokens.refresh_token str  "rt.1...."
tokens.account_id    str  uuid
last_refresh         str  ISO timestamp
```
Location: `$CODEX_HOME/auth.json`, default `~/.codex/auth.json` (Windows `%USERPROFILE%\.codex\auth.json`).
Codex can also keep creds in the OS keyring (`cli_auth_credentials_store = "keyring"`). The bridge
does not support that mode.

### Mapping → push schema
| push | source |
|---|---|
| `plan` | `plan_type` |
| `five_hour` | `rate_limit.primary_window`: `pct` = `used_percent`, `reset` = `reset_at` (fallback now + `reset_after_seconds`) |
| `seven_day` | `rate_limit.secondary_window` (same) |
| `extra[] "Credits"` | `{"pct":-1,"reset":0,"text": unlimited ? "unlimited" : balance}` |
| `extra[] "Code review"` | `code_review_rate_limit.primary_window` if not null |
| `extra[] <limit_name>` | each `additional_rate_limits[].rate_limit.primary_window` (structure assumed, null today) |

Firmware limits respected by the bridge: label ≤15 chars, text ≤15, plan ≤15, error ≤47, max 4 extras.

### Token statistics: `GET https://chatgpt.com/backend-api/wham/profiles/me`

Same headers. Verified 2026-12-05 (HTTP 200, ~12 KB, Content-Length). The path comes from the official
Codex `backend-client` (`get_token_usage_profile`). Used: `stats.lifetime_tokens`,
`stats.peak_daily_tokens`, `stats.current_streak_days`, `stats.daily_usage_buckets[] = {start_date:
"YYYY-MM-DD", tokens}` (only days with activity) and `metadata.stats_as_of`. `profile` holds personal
data and is filtered out. Fetched every 30 min.

Claude has no per-account token count. The detail card shows `GET /api/oauth/profile` →
`organization.{organization_type, rate_limit_tier, subscription_status, billing_type,
subscription_created_at, has_extra_usage_enabled}` (verified 2026-12-05; fetched every 6 h) and
`seven_day_breakdown.rows[] = {display_name, percent}` from the usage response. No renewal date is
returned.

## 3. Error push

When fetching fails, the bridge sends only:
```json
{"provider":"claude","error":"token expired: open Claude Code"}
```
There are no `plan`/`five_hour`/`seven_day`/`extra` keys. **W1 must keep the last good data**,
set `ok=false` and set `error`, and must not append history for this push. Error strings used:
`no Claude creds (run claude login)`, `token expired/invalid (401)`, `token expired: open Claude Code`,
`token expired: run codex once`, `rate limited (429)`, `blocked by Cloudflare (403)`, `network: ...`,
`HTTP <code> <msg>`, `bad JSON from ...`, `API-key login has no plan limits`.

## 4. Token lifetime and refresh (why the bridge does not refresh)

- **Claude**: the access token lives a few hours (~8 h per community notes; `expiresAt` is in epoch ms). Claude Code refreshes it itself
  when it runs, using `refreshToken`. **The refresh rotates the refresh token.** If a third party
  refreshes, the copy held by a running Claude Code becomes invalid, and it logs out or fails. Hosts
  for the refresh call also differ between community write-ups. So **the bridge never refreshes.**
  If the user has not opened Claude Code for more than ~8 h, the bridge shows
  `token expired: open Claude Code` until the CLI is used again. Any Claude Code start (even
  `claude -p "hi"`) refreshes the file, and the bridge picks it up on the next cycle because it
  re-reads creds every cycle.
- **Codex**: the access token lives 10 days. The CLI refreshes when `last_refresh` is older than
  ~8 days (OpenAI CI/CD auth docs) or on a 401, and rewrites `auth.json`. The refresh token also
  rotates, so the same reasoning applies and the bridge does not refresh.
- So `--refresh-tokens` is **deliberately not implemented**. It cannot be done safely while the CLIs
  may be running and caching the old refresh token.

## 5. Calling directly from ESP32 (direct mode): caveats

- Both hosts are behind **Cloudflare**. Plain non-browser TLS (Python/OpenSSL) passed in testing.
  mbedTLS from ESP32 is not tested here, so treat 403 HTML (`<html`, `cf-ray`) as "blocked" and
  show it as an error.
- TLS: both hosts negotiated TLS 1.3 with certificates issued by **Google Trust Services (WE1
  intermediate)** on 2026-12-05. `setInsecure()` works but skips certificate checks (MITM risk on a
  hostile LAN). Pinning the GTS root is stronger, but breaks if Cloudflare switches CA.
- Memory: the Claude response is ~2.5 KB (**chunked**) and the Codex one ~1.2 KB (Content-Length).
  TLS needs about 40–50 KB of heap free. With `HTTPClient`, either call `http.useHTTP10(true)`
  before `GET()` so you can stream-parse `http.getStream()` without chunk markers, or use
  `http.getString()` (which de-chunks). Parse with
  `deserializeJson(doc, input, DeserializationOption::Filter(filter))`.
- Tokens: the Claude token expires in ~8 h and the device cannot refresh it (see §4), so direct mode
  is impractical for Claude. For Codex a pasted access token lasts up to 10 days, and the CLI also
  rotates it every ~8 days, so the pasted one stops working after that.
- Poll no more often than every 5 min (Claude 429 reports). On 401, show `token expired`.
- Never log tokens over Serial, and mask them in `/api/config` (`"********"`).

## 5b. Bridge implementation (`bridge/rust`, `aiq-bridge`, Windows / macOS / Linux)

One crate for all three OSes. It follows §1–§4: the headers above, the normalization (unit tests use
sanitized fixtures of the responses above), the error-only push, and no token refresh. The HTTP client
is `ureq` 2 + rustls with bundled webpki roots on every OS, so it uses neither an OS cert store nor
OpenSSL. OS-specific code sits behind one `Platform` trait (`src/platform/{windows,macos,linux}.rs`).

Credential lookup order (first hit wins; same on every OS except the marked steps):

| # | Claude | Codex |
|---|---|---|
| 1 | `--claude-creds` / `AIQ_CLAUDE_CREDS` / config `claude_creds` | `--codex-auth` / `AIQ_CODEX_AUTH` / config `codex_auth` |
| 2 | `$CLAUDE_CONFIG_DIR/.credentials.json` | `$CODEX_HOME/auth.json` |
| 3 | macOS only: login Keychain `Claude Code-credentials` | n/a |
| 4 | `~/.claude/.credentials.json` | `~/.codex/auth.json` |
| 5 | WSL only: `/mnt/c/Users/*/.claude/.credentials.json` | WSL only: `/mnt/c/Users/*/.codex/auth.json` |

On macOS a denied or timed-out Keychain prompt disables step 3 until restart, so the user is not
prompted every cycle. "Item not found" (exit 44) is retried.

## 6. Verification evidence (2026-12-05)

```
> aiq-bridge.exe --once --dry-run
{"provider":"claude","plan":"pro","five_hour":{"pct":24.3,"reset":1796446200},"seven_day":{"pct":23.0,"reset":1796850000},"extra":[],"error":""}
{"provider":"codex","plan":"plus","five_hour":{"pct":29.0,"reset":1796446376},"seven_day":{"pct":10.0,"reset":1796888387},"extra":[{"label":"Credits","pct":-1.0,"reset":0,"text":"0"}],"error":""}
```
Mock device test (`--api-key testkey`): both pushes were received with `X-API-Key`.
A wrong key got a 401 and the bridge logged "check --api-key". A missing creds file sent an
error-only push, and the mock kept the last good data.

Linux (Docker `rust:1-bookworm`, creds bind-mounted read-only):
`aiq-bridge --once --dry-run --claude-creds /creds/claude.json --codex-auth /creds/codex.json` printed the
same two payloads as Windows (glibc build; the static musl build was also built). macOS: type-checked
(`cargo clippy --target aarch64-apple-darwin` / `x86_64-apple-darwin`) in Docker; the CI workflow builds it on real macOS runners. The Keychain path
has not been run on a real Mac.

Sources (community, unofficial): Claude usage endpoint 429 reports
(claudeissues.com issues 30930, 31021, 31637); OpenAI Codex CI/CD auth docs
(developers.openai.com/codex/auth/ci-cd-auth) for the 8-day refresh rule.

## 7. Device login (firmware, verified public source 2026-12-05)

This section supersedes the earlier statement that the device cannot refresh: that remains
true for **direct** pasted CLI credentials. In **device** mode the ESP32 obtains its own grant
and refreshes only its own tokens. No local Claude/Codex credential files were read, printed,
changed, or refreshed for this implementation.

### Verified constants and wire formats

All firmware constants are centralized in `src/net/oauth_consts.h`.

| Item | Verified value / behavior | Source |
|---|---|---|
| Codex public client ID | `app_EMoamEEZ73f0CkXaXp7hrann` | [official auth manager](https://github.com/openai/codex/blob/main/codex-rs/login/src/auth/manager.rs), `CLIENT_ID` |
| Codex user-code request | `POST https://auth.openai.com/api/accounts/deviceauth/usercode`, JSON `{"client_id":"..."}`; response `device_auth_id`, `user_code` (alias `usercode`), `interval` (CLI expects a string; firmware accepts string or number) | [official device_code_auth.rs](https://github.com/openai/codex/blob/main/codex-rs/login/src/device_code_auth.rs) |
| Codex verification page | `https://auth.openai.com/codex/device` | same official source |
| Codex poll | `POST https://auth.openai.com/api/accounts/deviceauth/token`, JSON `{"device_auth_id":"...","user_code":"..."}`; 403/404 mean pending; successful response supplies `authorization_code`, `code_verifier`, `code_challenge` | same official source |
| Codex code exchange | `POST https://auth.openai.com/oauth/token`, form `grant_type=authorization_code&client_id=...&code=...&redirect_uri=https%3A%2F%2Fauth.openai.com%2Fdeviceauth%2Fcallback&code_verifier=...`; use the verifier supplied by poll | [official server.rs](https://github.com/openai/codex/blob/main/codex-rs/login/src/server.rs), [official OAuth client](https://github.com/openai/codex/blob/main/codex-rs/login/src/oauth/client.rs) |
| Codex refresh | Same token URL, **JSON** `grant_type=refresh_token`, `client_id`, `refresh_token`; **omit scope**, as the current official CLI does, preserving the original grant | [official auth manager](https://github.com/openai/codex/blob/main/codex-rs/login/src/auth/manager.rs), `request_chatgpt_token_refresh`; [official OAuth client](https://github.com/openai/codex/blob/main/codex-rs/login/src/oauth/client.rs), `refresh` |
| Codex account ID / expiry | JWT payload `"https://api.openai.com/auth".chatgpt_account_id`; prefer ID-token account claim, fall back to access-token claim. Access expiry is **access-token `exp`**, never ID-token `exp` | [official token_data.rs](https://github.com/openai/codex/blob/main/codex-rs/login/src/token_data.rs) |
| Claude client ID | `9d1c250a-e61b-44d9-88ed-5944d1962f5e` | [grll implementation](https://github.com/grll/claude-code-login/blob/main/index.ts), [zot implementation](https://github.com/patriceckhart/zot/blob/main/packages/provider/auth/oauth.go) |
| Claude manual authorize | `https://claude.ai/oauth/authorize`; `code=true`, `response_type=code`, client ID, redirect below, `scope=org:create_api_key user:profile user:inference`, `code_challenge_method=S256`, `code_challenge`, independent random `state` | both implementations above |
| Claude manual redirect | `https://console.anthropic.com/oauth/code/callback` (copy-code page, no PC loopback listener) | both implementations above; zot `AnthropicManualOAuth` |
| Claude exchange | `POST https://console.anthropic.com/v1/oauth/token`, JSON `grant_type=authorization_code`, `client_id`, `redirect_uri`, `code`, `state`, `code_verifier` | both implementations above |
| Claude refresh | Same token URL, JSON `grant_type=refresh_token`, `client_id`, `refresh_token`; save rotated token immediately | [community refresh example](https://github.com/AnotherSava/claude-code-common/blob/main/claude/learnings/anthropic-oauth-usage.md), [zot OAuth implementation](https://github.com/patriceckhart/zot/blob/main/packages/provider/auth/oauth.go) |

There is a real endpoint migration: zot's **loopback** provider uses
`https://platform.claude.com/v1/oauth/token`, while its **manual** provider explicitly retains
the Console token URL and Console redirect above. A further
[current implementation reference](https://github.com/rmk40/opencode-anthropic-auth/blob/rmk/docs/claude-code-auth-and-headers-reference.md)
records `https://claude.com/cai/oauth/authorize` and the Platform manual callback.
Firmware intentionally uses the cross-checked Console manual flow as one consistent set;
it does not automatically retry a one-time code at another host or silently change the redirect.
If Anthropic removes that legacy path, update all three constants together after verifying the
registered callback. Successful login against either host was **not** performed in this task.

The official Codex poll timeout is **15 minutes**, independent of access-token lifetime.
Firmware uses that timeout (and a 15-minute RAM-only Claude PKCE attempt), clamps a missing/zero
Codex interval to at least 1 second (normally server-specified), and backs off 429 by 5 seconds.
Access-token lifetimes are not hardcoded: `expires_in` is used for Claude, access-JWT `exp`
for Codex (fallback `expires_in`); the earlier observed 10-day access / ~1-hour ID-token and
~8-hour Claude access lifetimes are samples, not promises. Refresh-token lifetime is server policy;
`invalid_grant` or explicit reused/expired/invalid refresh-token errors require a new login.

One permitted user-code POST was attempted, without login or polling; this environment returned
HTTP **530**, so no successful live request/response shape is claimed. The shapes above were
verified from the official public source. No existing user session was involved.

### Scope limitation of `claude setup-token`

Usage needs `user:profile`; full OAuth above requests it. A long-lived `claude setup-token`
credential is normally **inference-only**, despite sharing the `sk-ant-oat01-` prefix, and may
return 403 for usage. See [Anthropic issue 81015](https://github.com/anthropics/claude-code/issues/81015)
and [OpenClaw issue 4614](https://github.com/openclaw/openclaw/issues/4614).
Firmware accepts the setup token as requested, stores no refresh token for it, and validates on
the next usage fetch. 401 marks auth error; setup-token 403 shows
`setup-token lacks profile; use OAuth`. The prefix alone cannot establish scopes. To test, paste
the token in WebUI and inspect `/api/auth/status` after Refresh; use the OAuth login if that
scope error appears. Do not copy or refresh the CLI's existing refresh token.

### Firmware state machines and persistence

`src/net/auth.cpp` owns tokens and login requests. `auth_init()` loads NVS namespace `aiqauth`,
one JSON **blob** per provider (`claude`, `codex`) so JWTs are not limited by NVS string size.
Blobs contain only this device's access/refresh tokens, method, access expiry and Codex account ID.
PKCE verifier/state and Codex device-auth ID are RAM-only. ID tokens are decoded for account
metadata and immediately discarded, never persisted. JWT parsing only decodes the payload and
filters account ID / `exp`; it is not signature verification.

- Codex `auth_start_codex()` sets pending and queues a flag. `net_task` calls `auth_tick()`;
  `codex_start()` obtains the user code, then `codex_poll()` respects the returned interval,
  waits through 403/404, exchanges a successful code using the returned verifier, and
  `save_response()` persists before `ok`. Timeout produces `login code expired`, including offline.
- Claude `auth_start_claude()` generates 32 random bytes each for verifier/state using
  `esp_fill_random`, base64url without padding, then SHA-256 S256 via mbedTLS; it returns the
  authorize URL immediately without network. `auth_finish_claude()` accepts a bare code or
  validates the `#state` suffix, then queues `claude_finish()` for net_task exchange.
- `auth_refresh()` proactively refreshes within 600 seconds of expiry. `usage_get()` in
  `quota.cpp` tries refresh and one usage retry on 401; direct mode never refreshes.
  Rotations are written atomically to the provider blob before success is exposed.
  Transient failures retry after 60 seconds; invalid grants show `login again` and stop retrying.
- `auth_setup_claude()` stores the long-lived bearer immediately and reports `ok`; next fetch
  validates usage access. `auth_logout()` invalidates in-flight work, clears RAM and quota/history,
  and erases that blob before responding. Factory reset erases both. Generation checks prevent an
  earlier exchange/refresh from recreating logged-out credentials.

Only net_task opens TLS connections; every HTTP connection closes before the next starts.
OAuth and usage JSON are parsed from the HTTP/1.0 stream with filters. Tokens are never logged
or returned by the APIs. Starts and setup-token POSTs select/persist provider `mode=device` for
convenience; existing push/direct configs retain their behavior. Secrets are not copied into config.
The brief guarded NVS commits serialize logout/reset with rotation, rather than holding the mutex
during any network I/O.

TLS: all Claude / Codex requests, including token exchange and refresh, verify the certificate chain
and host name against the roots in `src/net/tls_roots.h` (GTS R1/R4, ISRG X1/X2; hosts checked with
`openssl s_client -CAfile` on 2026-12-05). The precompiled mbedTLS has no `MBEDTLS_HAVE_TIME_DATE`,
so validity dates are not checked. A provider moving to another CA yields `TLS cert not trusted`
until the root is added. Weather stays on `setInsecure()` (no secrets).

RAM: a verified handshake peaks around 60 KB of byte-addressable heap (measured on cyd35r). Only the
ECC roots (R4, X2) are parsed at first; the RSA roots (R1, X1) are tried if verification fails. A
connection starts only with 68 KB free / 32 KB contiguous (`MALLOC_CAP_8BIT`; `ESP.getFreeHeap()`
overstates this by the IRAM heap). OAuth connections that fail before sending are tried 3 times, and
transport errors while polling the Codex device code keep the login pending. The task watchdog is
raised to 30 s because a handshake plus web traffic can keep IDLE0 off core 0 for more than 5 s.

 Auth blobs use ordinary
NVS, not flash encryption. Production deployments should enable secure storage. Logical logout removes the keys, not a forensic flash erase.

### Exact REST shapes

All auth endpoints require a WebUI login (`X-Session`, CONTRACT §7); none returns credentials.

```text
GET  /api/auth/status
  {"claude":{"mode":"device","method":"oauth|setup_token|none",
    "state":"none|pending|ok|refreshing|error","expires":0,"error":"",
    "authorize_url":"","user_code":"","verification_uri":"","code_expires":0},
   "codex":{"mode":"device","method":"device_code|none",
    "state":"none|pending|ok|refreshing|error","expires":0,"error":"",
    "authorize_url":"","user_code":"","verification_uri":"","code_expires":0}}
POST /api/auth/codex/start       (no body) -> {"ok":true}
POST /api/auth/claude/start      (no body) -> {"ok":true,"authorize_url":"https://claude.ai/oauth/authorize?..."}
POST /api/auth/claude/finish     {"code":"code#state"} -> {"ok":true}
POST /api/auth/claude/token      {"token":"sk-ant-oat01-..."} -> {"ok":true}
POST /api/auth/claude/logout     (no body) -> {"ok":true}
POST /api/auth/codex/logout      (no body) -> {"ok":true}
```

`mode` can also be `push` or `direct`; fields shown with alternatives above are single literal
values in actual responses. Code validation errors return HTTP 400 with `{"ok":false,"error":"..."}`;
bad API keys return 401. `/api/status` Claude/Codex objects add `auth` with
`none|pending|ok|error`; the full `refreshing` state is mapped to `ok` there because §10.2 restricts
the dashboard field to four values. `/api/auth/status` retains `refreshing` in full.
Extra empty `authorize_url` / `code_expires` fields are included consistently for both providers.

TFT Overview and detail pages overlay gauges with `Login in WebUI` for device auth none/error.
Pending Codex login shows the user code plus an LVGL QR of the verification URI on both pages.
This reuses the System page's QR styling/quiet zone. Rendering and TLS heap behavior still need
validation on the physical ESP32; builds and native pure-helper tests do not prove live OAuth.

### CX1 verification evidence (2026-12-05)

Both required builds passed with no compiler warnings in the final logs:

```text
python -m platformio run -e cyd35r
RAM:   35.5% (used 116244 bytes from 327680 bytes)
Flash: 52.5% (used 1651673 bytes from 3145728 bytes)
SUCCESS (14.232 seconds, incremental)

python -m platformio run -e cyd35c
RAM:   35.5% (used 116300 bytes from 327680 bytes)
Flash: 52.7% (used 1656945 bytes from 3145728 bytes)
SUCCESS (14.376 seconds, incremental)
```

The native g++ test lives outside the project in `%TEMP%/aiq-host/test.cpp`. It includes the
actual firmware `oauth_helpers.h`, ArduinoJson 7.2.1 headers, and compiled upstream mbedTLS
2.28.8 `sha256.c` / `platform_util.c`; no substitute hash implementation was used.

```text
PASS PKCE S256 RFC 7636 Appendix B (mbedTLS SHA-256)
PASS base64url known vectors, 257 binary roundtrips, invalid inputs
PASS JWT filtered account claim and exp; malformed envelopes/base64/JSON
PASS code#state present/absent, trimming, mismatch and malformed input
ALL HOST TESTS PASSED
```

This test caught filtered ArduinoJson accepting an irrelevant non-object root; JWT extraction
now additionally requires a JSON object. The first firmware build caught an `AUTH_NONE` name
collision with ESPAsyncWebServer, fixed by namespacing the enum values as `AUTH_S_*`.
No new library or build flag was needed; neither `platformio.ini` nor `include/lv_conf.h` changed.
