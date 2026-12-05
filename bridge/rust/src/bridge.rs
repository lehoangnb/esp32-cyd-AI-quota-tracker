//! Credential reading, provider fetch, device push and one bridge cycle.
//! Tokens are read fresh from disk every cycle and only sent to their own host.

use crate::normalize::{clip, normalize_claude, normalize_codex, to_epoch, ErrorPush, Push, MAX_ERROR};
use crate::platform::{env_path, home_dir, Platform, P};
use crate::settings::{Settings, VERSION};
use crate::{debug, info, warn};
use serde_json::Value;
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::time::Duration;

pub const CLAUDE_USAGE_URL: &str = "https://api.anthropic.com/api/oauth/usage";
pub const CLAUDE_PROFILE_URL: &str = "https://api.anthropic.com/api/oauth/profile";
pub const CODEX_USAGE_URL: &str = "https://chatgpt.com/backend-api/wham/usage";
const CLAUDE_UA: &str = "claude-code/2.0.0";
const CODEX_UA: &str = "codex_cli_rs/0.50.0";

pub fn now() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

fn agent(timeout_s: u64) -> ureq::Agent {
    ureq::AgentBuilder::new()
        .timeout_connect(Duration::from_secs(10))
        .timeout(Duration::from_secs(timeout_s))
        .redirects(0)
        .build()
}

fn transport_msg(t: &ureq::Transport) -> String {
    clip(&format!("network: {}", t.kind()), MAX_ERROR)
}

/// GET returning (status, body). Err only for transport errors (token-free message).
fn http_get(agent: &ureq::Agent, url: &str, headers: &[(&str, &str)]) -> Result<(u16, String), String> {
    let mut req = agent.get(url);
    for (k, v) in headers {
        req = req.set(k, v);
    }
    match req.call() {
        Ok(r) => {
            let st = r.status();
            let body = r.into_string().map_err(|e| clip(&format!("network: read {}", e.kind()), MAX_ERROR))?;
            Ok((st, body))
        }
        Err(ureq::Error::Status(code, r)) => Ok((code, r.into_string().unwrap_or_default())),
        Err(ureq::Error::Transport(t)) => Err(transport_msg(&t)),
    }
}

pub fn http_error_message(status: u16, body: &str) -> String {
    match status {
        401 => return "token expired/invalid (401)".into(),
        403 => {
            let l = body.to_lowercase();
            return if l.contains("<html") || l.contains("cloudflare") {
                "blocked by Cloudflare (403)".into()
            } else {
                "forbidden (403)".into()
            };
        }
        429 => return "rate limited (429)".into(),
        _ => {}
    }
    let mut msg = String::new();
    if let Ok(v) = serde_json::from_str::<Value>(body) {
        match v.get("error") {
            Some(Value::Object(e)) => {
                for k in ["message", "type"] {
                    if let Some(Value::String(s)) = e.get(k)
                        && !s.is_empty() {
                            msg = s.clone();
                            break;
                        }
                }
            }
            Some(Value::String(s)) => msg = s.clone(),
            _ => {}
        }
        if msg.is_empty()
            && let Some(Value::String(s)) = v.get("detail") {
                msg = s.clone();
            }
    }
    clip(format!("HTTP {status} {msg}").trim(), MAX_ERROR)
}

fn read_json(path: &Path) -> Result<Value, &'static str> {
    let bytes = std::fs::read(path).map_err(|_| "read error")?;
    let text = String::from_utf8_lossy(&bytes);
    serde_json::from_str(text.trim_start_matches('\u{feff}')).map_err(|_| "invalid JSON")
}

/// Where a credential JSON came from (for debug logs; never the content).
enum CredSource {
    File(PathBuf),
    SecureStore,
}

/// Load a CLI credential JSON. Order: explicit path (flag/env/config) > `$<env_dir>/<name>` >
/// OS secure store (macOS Keychain, Claude only) > `~/<sub>/<name>` > platform extras (WSL).
fn load_creds(explicit: &Option<PathBuf>, env_dir: &str, sub: &str, name: &str, secure_store: bool) -> Option<Result<(Value, CredSource), String>> {
    let read = |p: PathBuf| Some(read_json(&p).map(|v| (v, CredSource::File(p))).map_err(|e| e.to_string()));
    if let Some(p) = explicit {
        return if p.is_file() { read(p.clone()) } else { None };
    }
    if let Some(p) = env_path(env_dir).map(|d| d.join(name)).filter(|p| p.is_file()) {
        return read(p);
    }
    if secure_store
        && let Some(text) = P::claude_secure_store() {
            return Some(
                serde_json::from_str::<Value>(text.trim_start_matches('\u{feff}'))
                    .map(|v| (v, CredSource::SecureStore))
                    .map_err(|_| "invalid JSON in Keychain item".to_string()),
            );
        }
    let mut cands = vec![home_dir().join(sub).join(name)];
    cands.extend(P::extra_cred_paths(sub, name));
    cands.into_iter().find(|p| p.is_file()).and_then(read)
}

fn describe(src: &CredSource) -> String {
    match src {
        CredSource::File(p) => p.display().to_string(),
        CredSource::SecureStore => "OS secure store (Keychain)".into(),
    }
}

fn str_field<'a>(v: &'a Value, k: &str) -> Option<&'a str> {
    v.get(k).and_then(|x| x.as_str()).filter(|s| !s.is_empty())
}

#[derive(Clone, Copy, PartialEq, Eq, Debug, Hash)]
pub enum Provider {
    Claude,
    Codex,
}

impl Provider {
    pub fn name(self) -> &'static str {
        match self {
            Provider::Claude => "claude",
            Provider::Codex => "codex",
        }
    }
}

pub struct Fetcher {
    api: ureq::Agent,
    plan_cache: Option<(String, String)>,
}

impl Default for Fetcher {
    fn default() -> Self {
        Fetcher { api: agent(20), plan_cache: None }
    }
}

impl Fetcher {
    pub fn fetch(&mut self, p: Provider, s: &Settings) -> Result<Push, String> {
        match p {
            Provider::Claude => self.fetch_claude(s),
            Provider::Codex => self.fetch_codex(s),
        }
    }

    fn claude_headers(token: &str) -> [(&'static str, String); 4] {
        [
            ("Authorization", format!("Bearer {token}")),
            ("anthropic-beta", "oauth-2025-04-20".into()),
            ("User-Agent", CLAUDE_UA.into()),
            ("Accept", "application/json".into()),
        ]
    }

    fn get(&self, url: &str, headers: &[(&'static str, String)]) -> Result<(u16, String), String> {
        let h: Vec<(&str, &str)> = headers.iter().map(|(k, v)| (*k, v.as_str())).collect();
        http_get(&self.api, url, &h)
    }

    fn claude_plan(&mut self, oauth: &Value, token: &str) -> String {
        if let Some(p) = str_field(oauth, "subscriptionType") {
            return p.to_string();
        }
        let key: String = token.chars().take(12).collect();
        if let Some((k, p)) = &self.plan_cache
            && *k == key {
                return p.clone();
            }
        let mut plan = String::new();
        match self.get(CLAUDE_PROFILE_URL, &Self::claude_headers(token)) {
            Ok((200, body)) => {
                if let Ok(js) = serde_json::from_str::<Value>(&body) {
                    let org = js.get("organization").cloned().unwrap_or(Value::Null);
                    let acc = js.get("account").cloned().unwrap_or(Value::Null);
                    if let Some(ot) = str_field(&org, "organization_type") {
                        plan = ot.replace("claude_", "");
                    } else if acc.get("has_claude_max").and_then(|v| v.as_bool()) == Some(true) {
                        plan = "max".into();
                    } else if acc.get("has_claude_pro").and_then(|v| v.as_bool()) == Some(true) {
                        plan = "pro".into();
                    }
                }
            }
            Ok((st, _)) => debug!("claude profile HTTP {st}"),
            Err(e) => debug!("claude profile failed: {e}"),
        }
        self.plan_cache = Some((key, plan.clone()));
        plan
    }

    fn fetch_claude(&mut self, s: &Settings) -> Result<Push, String> {
        let (data, src) = load_creds(&s.claude_creds, "CLAUDE_CONFIG_DIR", ".claude", ".credentials.json", true)
            .ok_or("no Claude creds (run claude login)")?
            .map_err(|e| format!("bad creds file: {e}"))?;
        debug!("claude creds: {}", describe(&src));
        let oauth = data.get("claudeAiOauth").filter(|v| v.is_object()).cloned().unwrap_or(Value::Null);
        let token = str_field(&oauth, "accessToken").ok_or("no accessToken in creds")?.to_string();
        let exp = to_epoch(oauth.get("expiresAt").unwrap_or(&Value::Null));
        let expired = exp != 0 && exp < now();
        debug!("claude token {} expires in {:.1} h", crate::logger::redact(&token), (exp - now()) as f64 / 3600.0);
        if expired {
            info!("claude access token past expiresAt; open Claude Code to refresh it");
        }
        let (st, body) = self.get(CLAUDE_USAGE_URL, &Self::claude_headers(&token))?;
        if st != 200 {
            if st == 401 && expired {
                return Err("token expired: open Claude Code".into());
            }
            return Err(http_error_message(st, &body));
        }
        let js: Value = serde_json::from_str(&body).map_err(|_| "bad JSON from Claude".to_string())?;
        if !js.is_object() {
            return Err("bad JSON from Claude".into());
        }
        let plan = self.claude_plan(&oauth, &token);
        Ok(normalize_claude(&js, &plan))
    }

    fn fetch_codex(&mut self, s: &Settings) -> Result<Push, String> {
        let (data, src) = load_creds(&s.codex_auth, "CODEX_HOME", ".codex", "auth.json", false)
            .ok_or("no Codex auth.json (run codex login)")?
            .map_err(|e| format!("bad auth.json: {e}"))?;
        debug!("codex auth: {}", describe(&src));
        let tokens = data.get("tokens").cloned().unwrap_or(Value::Null);
        let Some(token) = str_field(&tokens, "access_token") else {
            if data.get("OPENAI_API_KEY").map(crate::normalize::truthy).unwrap_or(false) {
                return Err("API-key login has no plan limits".into());
            }
            return Err("no access_token in auth.json".into());
        };
        let mut headers: Vec<(&'static str, String)> = vec![
            ("Authorization", format!("Bearer {token}")),
            ("User-Agent", CODEX_UA.into()),
            ("Accept", "application/json".into()),
        ];
        if let Some(acc) = str_field(&tokens, "account_id") {
            headers.push(("ChatGPT-Account-Id", acc.to_string()));
        }
        debug!("codex token {}", crate::logger::redact(token));
        let (st, body) = self.get(CODEX_USAGE_URL, &headers)?;
        if st != 200 {
            if st == 401 {
                return Err("token expired: run codex once".into());
            }
            return Err(http_error_message(st, &body));
        }
        let js: Value = serde_json::from_str(&body).map_err(|_| "bad JSON from ChatGPT".to_string())?;
        if !js.is_object() {
            return Err("bad JSON from ChatGPT".into());
        }
        Ok(normalize_codex(&js, now()))
    }
}

pub struct Device {
    agent: ureq::Agent,
    pub active: Option<String>,
}

impl Default for Device {
    fn default() -> Self {
        Device { agent: agent(10), active: None }
    }
}

impl Device {
    /// POST to /api/push. Ok(base_url) or Err(token-free reason).
    pub fn push(&mut self, s: &Settings, body: &str) -> Result<String, String> {
        let mut order: Vec<String> = Vec::new();
        if let Some(a) = self.active.clone().filter(|a| s.devices.contains(a)) {
            order.push(a);
        }
        order.extend(s.devices.iter().filter(|u| Some(*u) != self.active.as_ref()).cloned());
        let mut last = "no device URL".to_string();
        for base in order {
            let mut req = self
                .agent
                .post(&format!("{base}/api/push"))
                .set("Content-Type", "application/json")
                .set("User-Agent", &format!("aiq-bridge-rs/{VERSION}"));
            if let Some(k) = &s.api_key {
                req = req.set("X-API-Key", k);
            }
            match req.send_string(body) {
                Ok(r) if r.status() == 200 => {
                    self.active = Some(base.clone());
                    return Ok(base);
                }
                Ok(r) => last = format!("{base}: HTTP {}", r.status()),
                Err(ureq::Error::Status(code, r)) => {
                    let txt = r.into_string().unwrap_or_default();
                    last = format!("{base}: HTTP {code} {}", clip(&txt, 80));
                    if code == 401 || code == 403 {
                        last.push_str(" (check --api-key)");
                        break;
                    }
                }
                Err(ureq::Error::Transport(t)) => last = format!("{base}: {}", t.kind()),
            }
        }
        self.active = None;
        Err(last)
    }
}

/// Result of one provider in one cycle.
#[derive(Clone, Debug)]
pub struct Outcome {
    pub provider: Provider,
    pub result: Result<Push, String>,
    /// None in dry-run; Some(Ok(url)) / Some(Err(reason)) otherwise.
    pub push: Option<Result<String, String>>,
}

#[derive(Default)]
pub struct Bridge {
    fetcher: Fetcher,
    pub device: Device,
    pub failures: HashMap<Provider, u32>,
}

impl Bridge {
    pub fn providers(s: &Settings) -> Vec<Provider> {
        match s.only.as_deref() {
            Some("claude") => vec![Provider::Claude],
            Some("codex") => vec![Provider::Codex],
            _ => vec![Provider::Claude, Provider::Codex],
        }
    }

    /// Fetch + push every provider. `print` receives dry-run JSON lines.
    pub fn run_cycle(&mut self, s: &Settings, dry_run: bool, print: &mut dyn FnMut(&str)) -> (bool, Vec<Outcome>) {
        let mut all_ok = true;
        let mut outs = Vec::new();
        for p in Self::providers(s) {
            let result = self.fetcher.fetch(p, s).map_err(|e| clip(&e, MAX_ERROR));
            let body = match &result {
                Ok(push) => {
                    self.failures.insert(p, 0);
                    info!(
                        "{}: plan={} 5h={:.1}% 7d={:.1}%",
                        p.name(),
                        if push.plan.is_empty() { "?" } else { &push.plan },
                        push.five_hour.pct,
                        push.seven_day.pct
                    );
                    serde_json::to_string(push)
                }
                Err(e) => {
                    *self.failures.entry(p).or_insert(0) += 1;
                    all_ok = false;
                    warn!("{}: {}", p.name(), e);
                    serde_json::to_string(&ErrorPush { provider: p.name().into(), error: e.clone() })
                }
            }
            .unwrap_or_default();
            if let Ok(push) = &result
                && !push.error.is_empty() {
                    warn!("{}: {}", p.name(), push.error);
                }
            let push = if dry_run {
                print(&body);
                None
            } else {
                let r = self.device.push(s, &body);
                match &r {
                    Ok(u) => info!("{}: pushed to {}", p.name(), u),
                    Err(e) => {
                        warn!("{}: push failed: {}", p.name(), e);
                        all_ok = false;
                    }
                }
                Some(r)
            };
            outs.push(Outcome { provider: p, result, push });
        }
        (all_ok, outs)
    }

    /// Next delay in seconds: interval, doubled per consecutive fetch failure (cap 15 min), + jitter.
    pub fn next_delay(&self, interval: u64) -> Duration {
        let worst = self.failures.values().copied().max().unwrap_or(0);
        let base = if worst == 0 { interval } else { (interval * (1u64 << worst.min(4))).min(900) };
        let jitter_ms = (std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.subsec_nanos())
            .unwrap_or(0)
            % 5000) as u64;
        if worst > 0 {
            info!("next cycle in {}s (backoff)", base);
        }
        Duration::from_secs(base) + Duration::from_millis(jitter_ms)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn error_messages() {
        assert_eq!(http_error_message(401, ""), "token expired/invalid (401)");
        assert_eq!(http_error_message(403, "<html>cf</html>"), "blocked by Cloudflare (403)");
        assert_eq!(http_error_message(429, ""), "rate limited (429)");
        assert_eq!(
            http_error_message(500, r#"{"type":"error","error":{"type":"api_error","message":"Internal"}}"#),
            "HTTP 500 Internal"
        );
        assert_eq!(http_error_message(502, r#"{"detail":"bad gateway"}"#), "HTTP 502 bad gateway");
        assert_eq!(http_error_message(503, "not json"), "HTTP 503");
    }
}
