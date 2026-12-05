//! CLI flags, env vars and config.toml in the OS config dir (see `platform`).
//! Precedence: flag > env var > config file > default.

use std::path::{Path, PathBuf};
use crate::bridge::Provider;

pub const VERSION: &str = env!("CARGO_PKG_VERSION");
pub const DEFAULT_DEVICE: &str = "http://aiq.local";

pub fn help() -> String {
    use crate::platform::{Platform, P};
    let default_mode = if cfg!(has_tray) {
        "run in the system tray / menu bar (console loop if no tray is available)"
    } else {
        "run the console loop (no tray in this build; Linux: --features tray)"
    };
    let svc = if cfg!(windows) {
        "HKCU Run key (tray app at login)"
    } else if cfg!(target_os = "macos") {
        "LaunchAgent local.aiq.bridge (--console)"
    } else {
        "systemd user unit aiq-bridge.service (--console)"
    };
    format!(
        "aiq-bridge {VERSION} - push Claude Code / Codex usage limits to the AIQ ESP32 dashboard

USAGE: aiq-bridge [options]
  (no options)          {default_mode}
  --device URL          device base URL, e.g. http://192.168.1.50 (env AIQ_DEVICE;
                        default http://aiq.local)
  --api-key KEY         X-API-Key for /api/push (env AIQ_API_KEY)
  --interval SECS       seconds between cycles (default 120, min 30; env AIQ_INTERVAL)
  --only claude|codex   only this provider
  --once                run one cycle in the console and exit (exit code 1 on any error)
  --dry-run             print normalized JSON (no tokens), do not push
  --console             run the loop in the console (headless / service mode)
  --install-service     start at login: {svc}
  --uninstall-service   remove it again
  --claude-creds PATH   Claude .credentials.json (env AIQ_CLAUDE_CREDS)
  --codex-auth PATH     Codex auth.json (env AIQ_CODEX_AUTH)
  --account SPEC        provider|device_account_id|path (repeatable; replaces config accounts)
  --config PATH         config file (default {cfg})
  --log-file PATH       log file (default {log})
  -v / -vv              info / debug logging
  --version, --help
",
        cfg = P::config_dir().join("config.toml").display(),
        log = P::log_file().display(),
    )
}

pub const CONFIG_TEMPLATE: &str = r#"# aiq-bridge configuration (command-line flags override these values)
# Device base URL (IP is more reliable than mDNS):
device = "http://aiq.local"
# X-API-Key, only if api_key is set in the device WebUI:
api_key = ""
# Seconds between cycles (min 30; >=120 recommended, Claude rate-limits the usage endpoint):
interval = 120
# "" = both, or "claude" / "codex":
only = ""
# Tray icon thresholds (percent):
warn_pct = 75
crit_pct = 90
# Optional credential file overrides:
# (Windows example: 'C:\Users\you\.claude\.credentials.json'; macOS default is the Keychain)
# claude_creds = '/home/you/.claude/.credentials.json'
# codex_auth = '/home/you/.codex/auth.json'
# Repeated account lines replace the two legacy defaults; --only still filters by provider.
# id: 1..12 lowercase a-z, digits, _ or -. CLI --account replaces this entire list.
# Use literal single quotes for Windows paths. Each id must exist in the device WebUI.
# account = 'claude|work|C:\Users\you\.claude-work\.credentials.json'
# account = 'codex|home|C:\Users\you\.codex-home\auth.json'
"#;

#[derive(Default, Debug, Clone)]
pub struct Args {
    pub device: Option<String>,
    pub api_key: Option<String>,
    pub interval: Option<u64>,
    pub only: Option<String>,
    pub once: bool,
    pub dry_run: bool,
    pub console: bool,
    pub claude_creds: Option<PathBuf>,
    pub codex_auth: Option<PathBuf>,
    pub accounts: Vec<Account>,
    pub config: Option<PathBuf>,
    pub log_file: Option<PathBuf>,
    pub verbose: u8,
    pub help: bool,
    pub version: bool,
    pub install_service: bool,
    pub uninstall_service: bool,
}

impl Args {
    pub fn console_mode(&self) -> bool {
        self.once || self.dry_run || self.console || self.help || self.version || self.install_service || self.uninstall_service
    }
}

pub fn parse_args<I: IntoIterator<Item = String>>(it: I) -> Result<Args, String> {
    let mut a = Args::default();
    let mut it = it.into_iter();
    while let Some(arg) = it.next() {
        let (key, inline) = match arg.split_once('=') {
            Some((k, v)) if k.starts_with("--") => (k.to_string(), Some(v.to_string())),
            _ => (arg.clone(), None),
        };
        let mut val = |name: &str| -> Result<String, String> {
            match inline.clone() {
                Some(v) => Ok(v),
                None => it.next().ok_or_else(|| format!("{name} needs a value")),
            }
        };
        match key.as_str() {
            "--device" => a.device = Some(val("--device")?),
            "--api-key" => a.api_key = Some(val("--api-key")?),
            "--interval" => {
                let v = val("--interval")?;
                a.interval = Some(v.parse().map_err(|_| format!("bad --interval: {v}"))?);
            }
            "--only" => {
                let v = val("--only")?;
                if v != "claude" && v != "codex" {
                    return Err("--only must be claude or codex".into());
                }
                a.only = Some(v);
            }
            "--claude-creds" => a.claude_creds = Some(val("--claude-creds")?.into()),
            "--codex-auth" => a.codex_auth = Some(val("--codex-auth")?.into()),
            "--account" => a.accounts.push(parse_account(&val("--account")?)?),
            "--config" => a.config = Some(val("--config")?.into()),
            "--log-file" => a.log_file = Some(val("--log-file")?.into()),
            "--once" => a.once = true,
            "--dry-run" => a.dry_run = true,
            "--console" => a.console = true,
            "--install-service" => a.install_service = true,
            "--uninstall-service" => a.uninstall_service = true,
            "--verbose" => a.verbose += 1,
            "-h" | "--help" | "/?" => a.help = true,
            "-V" | "--version" => a.version = true,
            s if s.starts_with("-v") && s[1..].chars().all(|c| c == 'v') => a.verbose += (s.len() - 1) as u8,
            other => return Err(format!("unknown argument: {other}")),
        }
    }
    validate_accounts(&a.accounts)?;
    Ok(a)
}

/// Values from config.toml (simple TOML subset: `key = "str" | 'str' | 123 | true`).
#[derive(Default, Debug, Clone, PartialEq)]
pub struct FileConfig {
    pub device: Option<String>,
    pub api_key: Option<String>,
    pub interval: Option<u64>,
    pub only: Option<String>,
    pub warn_pct: Option<f64>,
    pub crit_pct: Option<f64>,
    pub claude_creds: Option<String>,
    pub codex_auth: Option<String>,
    pub accounts: Vec<String>,
}

fn strip_comment(line: &str) -> &str {
    let mut in_d = false;
    let mut in_s = false;
    let mut prev = '\0';
    for (i, c) in line.char_indices() {
        match c {
            '"' if !in_s && prev != '\\' => in_d = !in_d,
            '\'' if !in_d => in_s = !in_s,
            '#' if !in_d && !in_s => return &line[..i],
            _ => {}
        }
        prev = c;
    }
    line
}

fn parse_value(v: &str) -> Option<String> {
    let v = v.trim();
    if v.len() >= 2 && v.starts_with('"') && v.ends_with('"') {
        let inner = &v[1..v.len() - 1];
        let mut out = String::new();
        let mut chars = inner.chars();
        while let Some(c) = chars.next() {
            if c == '\\' {
                match chars.next() {
                    Some('n') => out.push('\n'),
                    Some('t') => out.push('\t'),
                    Some(o) => out.push(o),
                    None => {}
                }
            } else {
                out.push(c);
            }
        }
        return Some(out);
    }
    if v.len() >= 2 && v.starts_with('\'') && v.ends_with('\'') {
        return Some(v[1..v.len() - 1].to_string());
    }
    if v.is_empty() {
        None
    } else {
        Some(v.to_string())
    }
}

pub fn parse_config(text: &str) -> FileConfig {
    let mut c = FileConfig::default();
    for raw in text.lines() {
        let line = strip_comment(raw.trim_start_matches('\u{feff}')).trim();
        if line.is_empty() || line.starts_with('[') {
            continue;
        }
        let Some((k, v)) = line.split_once('=') else { continue };
        let Some(v) = parse_value(v) else { continue };
        let non_empty = |s: String| if s.trim().is_empty() { None } else { Some(s) };
        match k.trim() {
            "device" => c.device = non_empty(v),
            "api_key" => c.api_key = non_empty(v),
            "interval" => c.interval = v.parse().ok(),
            "only" => c.only = non_empty(v).filter(|s| s == "claude" || s == "codex"),
            "warn_pct" => c.warn_pct = v.parse().ok(),
            "crit_pct" => c.crit_pct = v.parse().ok(),
            "claude_creds" => c.claude_creds = non_empty(v),
            "codex_auth" => c.codex_auth = non_empty(v),
            "account" => c.accounts.push(v),
            _ => {}
        }
    }
    c
}

pub fn config_path(args: &Args) -> PathBuf {
    use crate::platform::{Platform, P};
    args.config.clone().unwrap_or_else(|| P::config_dir().join("config.toml"))
}

pub fn log_path(args: &Args) -> PathBuf {
    use crate::platform::{Platform, P};
    args.log_file.clone().unwrap_or_else(P::log_file)
}

/// Create the config file from the template if it does not exist.
#[cfg_attr(not(has_tray), allow(dead_code))]
pub fn ensure_config_file(path: &Path) -> std::io::Result<()> {
    if !path.exists() {
        if let Some(p) = path.parent() {
            std::fs::create_dir_all(p)?;
        }
        std::fs::write(path, CONFIG_TEMPLATE)?;
    }
    Ok(())
}

/// Explicit accounts use files; legacy accounts retain environment/secure-store discovery.
#[derive(Debug, Clone, PartialEq)]
pub struct Account {
    pub provider: Provider,
    pub id: String,
    pub path: Option<PathBuf>,
}

pub fn parse_account(spec: &str) -> Result<Account, String> {
    let mut parts = spec.splitn(3, '|');
    let provider = match parts.next() {
        Some("claude") => Provider::Claude,
        Some("codex") => Provider::Codex,
        _ => return Err("account provider must be claude or codex".into()),
    };
    let id = parts.next().unwrap_or_default();
    if id.is_empty() || id.len() > 12 || !id.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_' || b == b'-') {
        return Err("account id must match [a-z0-9_-]{1,12}".into());
    }
    let path = parts.next().filter(|p| !p.trim().is_empty()).ok_or("account needs a credentials file path")?;
    Ok(Account { provider, id: id.into(), path: Some(path.into()) })
}

fn validate_accounts(accounts: &[Account]) -> Result<(), String> {
    let mut ids = std::collections::HashSet::new();
    for a in accounts {
        if !ids.insert(&a.id) { return Err(format!("duplicate account id: {}",a.id)); }
    }
    Ok(())
}

/// Fully resolved settings for one cycle.
#[derive(Debug, Clone, PartialEq)]
pub struct Settings {
    pub devices: Vec<String>,
    pub api_key: Option<String>,
    pub interval: u64,
    pub only: Option<String>,
    pub warn_pct: f64,
    pub crit_pct: f64,
    pub claude_creds: Option<PathBuf>,
    pub codex_auth: Option<PathBuf>,
    pub accounts: Vec<Account>,
    pub config_error: Option<String>,
}

fn env_nonempty(k: &str) -> Option<String> {
    std::env::var(k).ok().filter(|s| !s.trim().is_empty())
}

pub fn resolve(args: &Args) -> Settings {
    let path = config_path(args);
    let (fc, mut config_error) = match std::fs::read(&path) {
        Ok(bytes) => (parse_config(&String::from_utf8_lossy(&bytes)), None),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => (FileConfig::default(), None),
        Err(e) => (FileConfig::default(), Some(format!("cannot read {}: {e}", path.display()))),
    };
    let device = args.device.clone().or_else(|| env_nonempty("AIQ_DEVICE")).or(fc.device);
    let api_key = args.api_key.clone().or_else(|| env_nonempty("AIQ_API_KEY")).or(fc.api_key);
    let interval = args
        .interval
        .or_else(|| env_nonempty("AIQ_INTERVAL").and_then(|s| s.trim().parse().ok()))
        .or(fc.interval)
        .unwrap_or(120)
        .max(30);
    let devices = vec![device.unwrap_or_else(|| DEFAULT_DEVICE.to_string()).trim_end_matches('/').to_string()];
    let accounts = if args.accounts.is_empty() {
        match fc.accounts.iter().map(|s| parse_account(s)).collect::<Result<Vec<_>,_>>() {
            Ok(list) => list,
            Err(e) => { config_error = Some(e); Vec::new() }
        }
    } else { args.accounts.clone() };
    if let Err(e) = validate_accounts(&accounts) { config_error = Some(e); }
    Settings {
        devices,
        accounts,
        api_key: api_key.filter(|k| !k.is_empty()),
        interval,
        only: args.only.clone().or(fc.only),
        warn_pct: fc.warn_pct.unwrap_or(75.0),
        crit_pct: fc.crit_pct.unwrap_or(90.0),
        claude_creds: args
            .claude_creds
            .clone()
            .or_else(|| env_nonempty("AIQ_CLAUDE_CREDS").map(PathBuf::from))
            .or_else(|| fc.claude_creds.map(PathBuf::from)),
        codex_auth: args
            .codex_auth
            .clone()
            .or_else(|| env_nonempty("AIQ_CODEX_AUTH").map(PathBuf::from))
            .or_else(|| fc.codex_auth.map(PathBuf::from)),
        config_error,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn args(v: &[&str]) -> Result<Args, String> {
        parse_args(v.iter().map(|s| s.to_string()))
    }

    #[test]
    fn flags() {
        let a = args(&["--device", "http://x", "--api-key=k", "--interval", "60", "--once", "--dry-run", "--only", "codex", "-vv"]).unwrap();
        assert_eq!(a.device.as_deref(), Some("http://x"));
        assert_eq!(a.api_key.as_deref(), Some("k"));
        assert_eq!(a.interval, Some(60));
        assert!(a.once && a.dry_run && a.console_mode());
        assert_eq!(a.only.as_deref(), Some("codex"));
        assert_eq!(a.verbose, 2);
        assert!(args(&["--only", "gpt"]).is_err());
        assert!(args(&["--bogus"]).is_err());
        assert!(args(&["--device"]).is_err());
        assert!(!args(&[]).unwrap().console_mode());
    }

    #[test]
    fn config_file() {
        let c = parse_config(
            "\u{feff}# comment\ndevice = \"http://192.168.1.50\" # trailing\napi_key = 'a#b'\ninterval = 300\nonly = \"\"\nwarn_pct = 70\n[section]\njunk\n",
        );
        assert_eq!(c.device.as_deref(), Some("http://192.168.1.50"));
        assert_eq!(c.api_key.as_deref(), Some("a#b"));
        assert_eq!(c.interval, Some(300));
        assert_eq!(c.only, None);
        assert_eq!(c.warn_pct, Some(70.0));
        let t = parse_config(CONFIG_TEMPLATE);
        assert_eq!(t.device.as_deref(), Some("http://aiq.local"));
        assert_eq!(t.api_key, None);
        assert_eq!(t.interval, Some(120));
    }

    #[test]
    fn repeated_accounts_and_cli_override() {
        let c = parse_config("claude_creds = 'old.json'\ncodex_auth = 'old-auth.json'\naccount = 'claude|work|C:\\Users\\me\\.claude-work\\.credentials.json'\naccount = 'codex|home|/tmp/codex/auth.json'\n");
        assert_eq!(c.accounts.len(), 2);
        let work = parse_account(&c.accounts[0]).unwrap();
        assert_eq!(work.id, "work");
        assert_eq!(work.path.unwrap(), PathBuf::from(r"C:\Users\me\.claude-work\.credentials.json"));
        assert_eq!(c.claude_creds.as_deref(), Some("old.json"));
        assert_eq!(c.codex_auth.as_deref(), Some("old-auth.json"));
        let a = args(&["--account", "claude|one|one.json", "--account=claude|two|two.json"]).unwrap();
        assert_eq!(a.accounts.len(), 2);
        assert!(args(&["--account", "claude|same|a", "--account", "codex|same|b"]).is_err());
        for invalid in ["other|x|a", "claude||a", "claude|UPPER|a", "codex|1234567890123|a", "codex|x|", "claude|bad.id|a"] {
            assert!(parse_account(invalid).is_err(), "{invalid}");
        }
        assert!(parse_config(CONFIG_TEMPLATE).accounts.is_empty());
    }

    #[test]
    fn resolve_accounts_precedence_and_validation() {
        let path = std::env::temp_dir().join(format!("aiq-accounts-{}.toml",std::process::id()));
        std::fs::write(&path,"account = 'claude|work|a.json'\naccount = 'codex|home|b.json'\n").unwrap();
        let mut a = Args { config:Some(path.clone()), ..Args::default() };
        let s = resolve(&a);
        assert!(s.config_error.is_none());
        assert_eq!(s.accounts.iter().map(|a| a.id.as_str()).collect::<Vec<_>>(),["work","home"]);
        a.accounts.push(parse_account("claude|cli|cli.json").unwrap());
        assert_eq!(resolve(&a).accounts[0].id,"cli");
        assert_eq!(resolve(&a).accounts.len(),1);
        std::fs::write(&path,"account = 'claude|same|a'\naccount = 'codex|same|b'\n").unwrap();
        a.accounts.clear();
        assert!(resolve(&a).config_error.unwrap().contains("duplicate"));
        std::fs::write(&path,"account = 'other|bad|a'\n").unwrap();
        assert!(resolve(&a).config_error.unwrap().contains("provider"));
        std::fs::remove_file(&path).unwrap();
    }
}
