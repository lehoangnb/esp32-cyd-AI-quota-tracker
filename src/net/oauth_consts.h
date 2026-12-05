#pragma once
#include <stdint.h>
// Verified 2026-12-05 against public source (no local CLI credentials accessed).
// Codex: https://github.com/openai/codex/blob/main/codex-rs/login/src/device_code_auth.rs
//   /api/accounts prefix; JSON usercode/poll; poll 403/404 means pending; 15 minute timeout;
//   code exchange uses server-returned verifier and /deviceauth/callback redirect.
// https://github.com/openai/codex/blob/main/codex-rs/login/src/auth/manager.rs (CLIENT_ID)
// https://github.com/openai/codex/blob/main/codex-rs/login/src/oauth/client.rs
//   exchange is form; ChatGPT refresh is JSON, with NO scope (retain original grant).
// https://github.com/openai/codex/blob/main/codex-rs/login/src/token_data.rs
//   account claim: https://api.openai.com/auth.chatgpt_account_id; expiry: access JWT exp.
// Claude manual copy-code flow cross-checked in BOTH:
// https://github.com/grll/claude-code-login/blob/main/index.ts
// https://github.com/patriceckhart/zot/blob/main/packages/provider/auth/oauth.go
//   authorize code=true, response_type=code, S256; JSON exchange includes state/verifier.
// New loopback implementations use platform.claude.com/v1/oauth/token; manual flow above
// still explicitly uses Console. Do not mix a different redirect URI into this grant.
// https://github.com/anthropics/claude-code/issues/81015 : usage requires user:profile;
// setup-token is usually inference-only and will fail usage with 403.
namespace oauth {
constexpr const char* CODEX_CLIENT_ID = "app_EMoamEEZ73f0CkXaXp7hrann";
constexpr const char* CODEX_USERCODE = "https://auth.openai.com/api/accounts/deviceauth/usercode";
constexpr const char* CODEX_POLL = "https://auth.openai.com/api/accounts/deviceauth/token";
constexpr const char* CODEX_VERIFY = "https://auth.openai.com/codex/device";
constexpr const char* CODEX_REDIRECT = "https://auth.openai.com/deviceauth/callback";
constexpr const char* CODEX_TOKEN = "https://auth.openai.com/oauth/token";
constexpr const char* CODEX_REFRESH_SCOPE = ""; // deliberately OMIT, matches current official CLI
constexpr const char* CLAUDE_CLIENT_ID = "9d1c250a-e61b-44d9-88ed-5944d1962f5e";
constexpr const char* CLAUDE_AUTHORIZE = "https://claude.ai/oauth/authorize";
constexpr const char* CLAUDE_REDIRECT = "https://console.anthropic.com/oauth/code/callback";
constexpr const char* CLAUDE_TOKEN = "https://console.anthropic.com/v1/oauth/token";
constexpr const char* CLAUDE_SCOPE = "org:create_api_key user:profile user:inference";
constexpr uint32_t LOGIN_TTL_S = 900;
constexpr uint32_t REFRESH_LEAD_S = 600;
}
