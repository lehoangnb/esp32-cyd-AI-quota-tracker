//! OS abstraction. Every OS module implements the same [`Platform`] trait so the rest of the
//! crate is OS-independent. Call sites use the alias `P`, e.g. `P::config_dir()`.
//!
//! | OS      | module        | config / log                                                           | autostart                          |
//! |---------|---------------|------------------------------------------------------------------------|------------------------------------|
//! | Windows | `windows.rs`  | `%APPDATA%\aiq-bridge\{config.toml,bridge.log}`                         | HKCU\...\Run "AIQ Bridge"          |
//! | macOS   | `macos.rs`    | `~/Library/Application Support/aiq-bridge/`, `~/Library/Logs/aiq-bridge.log` | LaunchAgent `local.aiq.bridge`  |
//! | Linux   | `linux.rs`    | `$XDG_CONFIG_HOME/aiq-bridge/`, `$XDG_STATE_HOME/aiq-bridge/bridge.log` | XDG autostart / systemd user unit  |

use std::path::{Path, PathBuf};

#[cfg_attr(not(has_tray), allow(dead_code))]
pub trait Platform {
    /// Directory holding `config.toml` (and the single-instance lock on Unix).
    fn config_dir() -> PathBuf;
    /// Default log file.
    fn log_file() -> PathBuf;
    /// Open a URL in the default browser.
    fn open_url(url: &str);
    /// Open a text file (config / log) in an editor or viewer.
    fn open_file(path: &Path);
    /// Is "Run at login" (tray autostart) enabled?
    fn autostart_enabled() -> bool;
    /// Enable/disable "Run at login" for the tray app.
    fn set_autostart(enable: bool) -> Result<(), String>;
    /// `--install-service`: background autostart for headless use. Returns human-readable lines.
    fn install_service() -> Result<Vec<String>, String>;
    /// `--uninstall-service`.
    fn uninstall_service() -> Result<Vec<String>, String>;
    /// Claude credentials JSON from an OS secure store (macOS Keychain). Never logged.
    fn claude_secure_store() -> Option<String> {
        None
    }
    /// Extra credential file candidates, e.g. Windows-side files seen from WSL.
    fn extra_cred_paths(_sub: &str, _name: &str) -> Vec<PathBuf> {
        Vec::new()
    }
    /// Make stdout/stderr usable (Windows GUI subsystem attaches to the parent console).
    fn attach_console(_alloc: bool) -> bool {
        true
    }
    /// "YYYY-MM-DD HH:MM:SS" in local time, for log lines.
    fn local_time_string() -> String;
    /// Show an error to the user (dialog on Windows, stderr elsewhere).
    fn message_box(text: &str) {
        eprintln!("{text}");
    }
    /// False if another tray instance is already running.
    fn single_instance() -> bool;
}

pub fn home_dir() -> PathBuf {
    #[cfg(windows)]
    let keys = ["USERPROFILE", "HOME"];
    #[cfg(not(windows))]
    let keys = ["HOME", "USERPROFILE"];
    keys.iter()
        .filter_map(std::env::var_os)
        .find(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."))
}

/// Env var as a path if set and non-empty.
#[allow(dead_code)]
pub fn env_path(key: &str) -> Option<PathBuf> {
    std::env::var_os(key).filter(|v| !v.is_empty()).map(PathBuf::from)
}

#[cfg(windows)]
mod windows;
#[cfg(windows)]
pub use self::windows::Os as P;

#[cfg(unix)]
mod unix;

#[cfg(target_os = "macos")]
mod macos;
#[cfg(target_os = "macos")]
pub use self::macos::Os as P;

#[cfg(target_os = "linux")]
mod linux;
#[cfg(target_os = "linux")]
pub use self::linux::Os as P;
