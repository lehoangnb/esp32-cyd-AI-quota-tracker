//! Credential reading, provider fetch, device push and one bridge cycle.
//! Tokens are read fresh from disk every cycle and only sent to their own host.

use crate::normalize::{apply_claude_profile, clip, normalize_claude, normalize_codex, normalize_tokens, to_epoch, ErrorPush, Push, Tokens, MAX_ERROR};
use crate::platform::{env_path, home_dir, Platform, P};
use crate::settings::{Account, Settings, VERSION};
use crate::{debug, info, warn};
use serde_json::Value;
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

pub const CLAUDE_USAGE_URL: &str = "https://api.anthropic.com/api/oauth/usage";
pub const CLAUDE_PROFILE_URL: &str = "https://api.anthropic.com/api/oauth/profile";
pub const CODEX_USAGE_URL: &str = "https://chatgpt.com/backend-api/wham/usage";
pub const CODEX_PROFILE_URL: &str = "https://chatgpt.com/backend-api/wham/profiles/me";
const CLAUDE_PROFILE_TTL: Duration = Duration::from_secs(6 * 3600);
const CODEX_TOKENS_TTL: Duration = Duration::from_secs(1800);
const DETAIL_RETRY: Duration = Duration::from_secs(300);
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
    profile: Cached,
    tokens: Cached<Tokens>,
}

/// A slowly changing response: kept between cycles, refetched when due or when the token changes.
pub struct Cached<T = Value> {
    key: String,
    due: Option<Instant>,
    value: Option<T>,
}

impl<T> Default for Cached<T> {
    fn default() -> Self {
        Cached { key: String::new(), due: None, value: None }
    }
}

impl<T: Clone> Cached<T> {
    fn get(&mut self, key: &str, ttl: Duration, fetch: impl FnOnce() -> Option<T>) -> Option<T> {
        if self.key != key {
            *self = Cached { key: key.into(), due: None, value: None };
        }
        if self.due.is_none_or(|d| d <= Instant::now()) {
            let fresh = fetch();
            self.due = Some(Instant::now() + if fresh.is_some() { ttl } else { DETAIL_RETRY });
            if fresh.is_some() {
                self.value = fresh;
            }
        }
        self.value.clone()
    }
}

impl Default for Fetcher {
    fn default() -> Self {
        Fetcher { api: agent(20), profile: Cached::default(), tokens: Cached::default() }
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

    /// GET a detail endpoint; failures only mean the detail is missing this time.
    fn get_json(api: &ureq::Agent, url: &str, headers: &[(&'static str, String)]) -> Option<Value> {
        let h: Vec<(&str, &str)> = headers.iter().map(|(k, v)| (*k, v.as_str())).collect();
        match http_get(api, url, &h) {
            Ok((200, body)) => serde_json::from_str(&body).ok(),
            Ok((st, _)) => { debug!("{url}: HTTP {st}"); None }
            Err(e) => { debug!("{url}: {e}"); None }
        }
    }

    fn claude_profile(&mut self, token: &str) -> Value {
        let api = &self.api;
        self.profile
            .get(token, CLAUDE_PROFILE_TTL, || Self::get_json(api, CLAUDE_PROFILE_URL, &Self::claude_headers(token)))
            .unwrap_or(Value::Null)
    }

    fn claude_plan(oauth: &Value, profile: &Value) -> String {
        if let Some(p) = str_field(oauth, "subscriptionType") {
            return p.to_string();
        }
        let org = profile.get("organization").unwrap_or(&Value::Null);
        let acc = profile.get("account").unwrap_or(&Value::Null);
        if let Some(ot) = str_field(org, "organization_type") {
            ot.replace("claude_", "")
        } else if acc.get("has_claude_max").and_then(|v| v.as_bool()) == Some(true) {
            "max".into()
        } else if acc.get("has_claude_pro").and_then(|v| v.as_bool()) == Some(true) {
            "pro".into()
        } else {
            String::new()
        }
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
        let profile = self.claude_profile(&token);
        let mut push = normalize_claude(&js, &Self::claude_plan(&oauth, &profile));
        apply_claude_profile(push.plan_info.get_or_insert_default(), &profile);
        Ok(push)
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
        let mut push = normalize_codex(&js, now());
        let api = &self.api;
        push.tokens = self.tokens.get(token, CODEX_TOKENS_TTL, || {
            Self::get_json(api, CODEX_PROFILE_URL, &headers).as_ref().and_then(normalize_tokens)
        });
        Ok(push)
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

/// Result of one account in one cycle.
#[derive(Clone, Debug)]
pub struct Outcome {
    pub account: String,
    pub result: Result<Push, String>,
    /// None in dry-run; Some(Ok(url)) / Some(Err(reason)) otherwise.
    pub push: Option<Result<String, String>>,
}

#[derive(Default)]
pub struct Bridge {
    fetchers: HashMap<String, Fetcher>,
    pub device: Device,
    pub failures: HashMap<String, u32>,
    due: HashMap<String, Instant>,
    sources: HashMap<String, Account>,
}

impl Bridge {
    pub fn refresh(&mut self) {
        self.due.clear();
    }

    pub fn accounts(s: &Settings) -> Vec<Account> {
        let list = if s.accounts.is_empty() {
            vec![
                Account { provider: Provider::Claude, id: "claude".into(), path: s.claude_creds.clone() },
                Account { provider: Provider::Codex, id: "codex".into(), path: s.codex_auth.clone() },
            ]
        } else { s.accounts.clone() };
        list.into_iter().filter(|a| s.only.as_deref().is_none_or(|p| p == a.provider.name())).collect()
    }

    fn payload(id: &str, p: Provider, result: &Result<Push,String>) -> String {
        let mut body = match result {
            Ok(push) => serde_json::to_value(push),
            Err(e) => serde_json::to_value(ErrorPush { provider: p.name().into(), error:e.clone() }),
        }.expect("serializable push");
        body["account"] = Value::String(id.into());
        body.to_string()
    }

    /// Fetch + push every due account. `print` receives dry-run JSON lines.
    pub fn run_cycle(&mut self, s: &Settings, dry_run: bool, print: &mut dyn FnMut(&str)) -> (bool, Vec<Outcome>) {
        if s.config_error.is_some() { return (false,Vec::new()); }
        let accounts = Self::accounts(s);
        self.failures.retain(|id,_| accounts.iter().any(|a| &a.id == id));
        self.due.retain(|id,_| accounts.iter().any(|a| &a.id == id));
        self.fetchers.retain(|id,_| accounts.iter().any(|a| &a.id == id));
        self.sources.retain(|id,_| accounts.iter().any(|a| &a.id == id));
        let mut all_ok = true;
        let mut outs = Vec::new();
        for a in accounts {
            if self.sources.get(&a.id) != Some(&a) {
                self.due.remove(&a.id);
                self.failures.remove(&a.id);
                self.fetchers.remove(&a.id);
                self.sources.insert(a.id.clone(),a.clone());
            }
            if self.due.get(&a.id).is_some_and(|due| *due > Instant::now()) { continue; }
            let p = a.provider;
            let mut account_settings = s.clone();
            match p {
                Provider::Claude => account_settings.claude_creds = a.path.clone(),
                Provider::Codex => account_settings.codex_auth = a.path.clone(),
            }
            let result = self.fetchers.entry(a.id.clone()).or_default().fetch(p, &account_settings)
                .and_then(|push| if push.error.is_empty() { Ok(push) } else { Err(push.error) })
                .map_err(|e| clip(&e, MAX_ERROR));
            match &result {
                Ok(push) => {
                    self.failures.insert(a.id.clone(), 0);
                    info!("{}: plan={} 5h={:.1}% 7d={:.1}%", a.id, push.plan, push.five_hour.pct, push.seven_day.pct);
                }
                Err(e) => {
                    *self.failures.entry(a.id.clone()).or_insert(0) += 1;
                    all_ok = false;
                    warn!("{}: {}",a.id,e);
                }
            }
            let body = Self::payload(&a.id,p,&result);
            let push = if dry_run {
                print(&body);
                None
            } else {
                let r = self.device.push(s, &body);
                match &r {
                    Ok(u) => info!("{}: pushed to {}", a.id, u),
                    Err(e) => {
                        warn!("{}: push failed: {}", a.id, e);
                        all_ok = false;
                    }
                }
                Some(r)
            };
            let failures = self.failures[&a.id];
            let base = if failures == 0 { s.interval } else { s.interval.saturating_mul(1u64 << failures.min(4)).min(900) };
            self.due.insert(a.id.clone(),Instant::now() + Duration::from_secs(base));
            outs.push(Outcome { account: a.id, result, push });
        }
        (all_ok, outs)
    }

    /// Next delay in seconds: interval, doubled per consecutive fetch failure (cap 15 min), + jitter.
    pub fn next_delay(&self, interval: u64) -> Duration {
        let base = self.due.values().map(|due| due.saturating_duration_since(Instant::now())).min().unwrap_or(Duration::from_secs(interval));
        let jitter_ms = (std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.subsec_nanos())
            .unwrap_or(0)
            % 5000) as u64;
        base + Duration::from_millis(jitter_ms)

    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn settings() -> Settings {
        Settings { devices: vec![], api_key: None, interval: 120, only: None, warn_pct: 75.0,
            crit_pct: 90.0, claude_creds: Some("old-claude.json".into()), codex_auth: Some("old-codex.json".into()),
            accounts: vec![], config_error: None }
    }

    #[test]
    fn legacy_and_explicit_accounts() {
        let mut s = settings();
        let legacy = Bridge::accounts(&s);
        assert_eq!(legacy.iter().map(|a| a.id.as_str()).collect::<Vec<_>>(), ["claude","codex"]);
        assert_eq!(legacy[0].path, s.claude_creds);
        assert_eq!(legacy[1].path, s.codex_auth);
        s.accounts = vec![crate::settings::parse_account("claude|work|work.json").unwrap(), crate::settings::parse_account("codex|home|home.json").unwrap()];
        s.only = Some("claude".into());
        assert_eq!(Bridge::accounts(&s).iter().map(|a| a.id.as_str()).collect::<Vec<_>>(), ["work"]);
    }

    #[test]
    fn push_payload_targets_account_on_success_and_error() {
        let good = Ok(normalize_claude(&serde_json::json!({"five_hour":{"utilization":12}}),"pro"));
        for result in [good,Err("no creds".into())] {
            let v: Value = serde_json::from_str(&Bridge::payload("work",Provider::Claude,&result)).unwrap();
            assert_eq!(v["account"],"work");
            assert_eq!(v["provider"],"claude");
        }
    }

    #[test]
    fn failures_and_backoff_are_independent() {
        let mut s = settings();
        s.accounts = vec![crate::settings::parse_account("claude|work|missing-work.json").unwrap(), crate::settings::parse_account("claude|home|missing-home.json").unwrap()];
        let mut bridge = Bridge::default();
        let (ok,outs) = bridge.run_cycle(&s,true,&mut |_| {});
        assert!(!ok);
        assert_eq!(outs.len(),2);
        assert_eq!(bridge.failures["work"],1);
        assert_eq!(bridge.failures["home"],1);
        bridge.due.insert("home".into(),Instant::now());
        let (_,outs) = bridge.run_cycle(&s,true,&mut |_| {});
        assert_eq!(outs.len(),1);
        assert_eq!(outs[0].account,"home");
        assert_eq!(bridge.failures["work"],1);
        assert_eq!(bridge.failures["home"],2);
        s.accounts.remove(1);
        bridge.run_cycle(&s,true,&mut |_| {});
        assert!(!bridge.failures.contains_key("home"));
        bridge.refresh();
        assert_eq!(bridge.run_cycle(&s,true,&mut |_| {}).1.len(),1);
        s.accounts[0].path = Some("changed-missing.json".into());
        assert_eq!(bridge.run_cycle(&s,true,&mut |_| {}).1.len(),1);
        assert_eq!(bridge.failures["work"],1);
    }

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
