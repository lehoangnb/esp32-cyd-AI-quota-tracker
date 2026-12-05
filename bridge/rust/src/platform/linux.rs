//! Linux: XDG paths, xdg-open, XDG autostart (tray build) and a systemd user unit (headless).
//! WSL: Windows-side credential files under /mnt/c/Users/*/ are used as a fallback.

use super::unix;
use super::{env_path, home_dir, Platform};
use std::path::{Path, PathBuf};

pub struct Os;

const UNIT_NAME: &str = "aiq-bridge.service";

fn xdg_config_home() -> PathBuf {
    env_path("XDG_CONFIG_HOME").filter(|p| p.is_absolute()).unwrap_or_else(|| home_dir().join(".config"))
}

fn xdg_state_home() -> PathBuf {
    env_path("XDG_STATE_HOME").filter(|p| p.is_absolute()).unwrap_or_else(|| home_dir().join(".local").join("state"))
}

fn autostart_file() -> PathBuf {
    xdg_config_home().join("autostart").join("aiq-bridge.desktop")
}

fn unit_file() -> PathBuf {
    xdg_config_home().join("systemd").join("user").join(UNIT_NAME)
}

pub fn is_wsl() -> bool {
    std::fs::read_to_string("/proc/sys/kernel/osrelease")
        .or_else(|_| std::fs::read_to_string("/proc/version"))
        .map(|s| s.to_lowercase().contains("microsoft"))
        .unwrap_or(false)
}

/// systemd unit text. `%` must be doubled in unit files; the path is quoted.
pub fn unit_text(exe: &str) -> String {
    let exe = exe.replace('%', "%%").replace('"', "\\\"");
    format!(
        "[Unit]\n\
         Description=AIQ usage bridge (Claude Code / Codex limits -> ESP32 dashboard)\n\
         After=network-online.target\n\
         Wants=network-online.target\n\
         \n\
         [Service]\n\
         ExecStart=\"{exe}\" --console\n\
         Restart=always\n\
         RestartSec=30\n\
         \n\
         [Install]\n\
         WantedBy=default.target\n"
    )
}

pub fn desktop_text(exe: &str) -> String {
    let exe = exe.replace('"', "\\\"");
    format!(
        "[Desktop Entry]\nType=Application\nName=AIQ Bridge\n\
         Comment=Claude Code / Codex usage limits for the AIQ ESP32 dashboard\n\
         Exec=\"{exe}\"\nTerminal=false\nX-GNOME-Autostart-enabled=true\n"
    )
}

impl Platform for Os {
    fn config_dir() -> PathBuf {
        xdg_config_home().join("aiq-bridge")
    }

    fn log_file() -> PathBuf {
        xdg_state_home().join("aiq-bridge").join("bridge.log")
    }

    fn open_url(url: &str) {
        unix::spawn_quiet("xdg-open", &[url]);
    }

    fn open_file(path: &Path) {
        unix::spawn_quiet("xdg-open", &[&path.to_string_lossy()]);
    }

    fn autostart_enabled() -> bool {
        autostart_file().is_file()
    }

    fn set_autostart(enable: bool) -> Result<(), String> {
        if enable {
            unix::write_file(&autostart_file(), &desktop_text(&unix::current_exe()?))
        } else {
            unix::remove_file(&autostart_file()).map(|_| ())
        }
    }

    fn install_service() -> Result<Vec<String>, String> {
        let path = unit_file();
        unix::write_file(&path, &unit_text(&unix::current_exe()?))?;
        let mut lines = vec![format!("wrote {}", path.display())];
        let mut ok = true;
        for args in [&["--user", "daemon-reload"][..], &["--user", "enable", "--now", UNIT_NAME][..]] {
            let (r, line) = unix::run_logged("systemctl", args);
            ok &= r;
            lines.push(line);
        }
        if ok {
            lines.push(format!("status: systemctl --user status {UNIT_NAME}   logs: journalctl --user -u {UNIT_NAME} -f"));
            lines.push("tip: `loginctl enable-linger $USER` keeps it running without an open login session".into());
        } else {
            lines.push("systemctl --user failed (no systemd user session? e.g. WSL without systemd).".into());
            lines.push("Run it another way, e.g. from your shell profile: aiq-bridge --console &".into());
        }
        Ok(lines)
    }

    fn uninstall_service() -> Result<Vec<String>, String> {
        let mut lines = Vec::new();
        let (_, l) = unix::run_logged("systemctl", &["--user", "disable", "--now", UNIT_NAME]);
        lines.push(l);
        let path = unit_file();
        if unix::remove_file(&path)? {
            lines.push(format!("removed {}", path.display()));
        }
        let (_, l) = unix::run_logged("systemctl", &["--user", "daemon-reload"]);
        lines.push(l);
        if unix::remove_file(&autostart_file())? {
            lines.push(format!("removed {}", autostart_file().display()));
        }
        Ok(lines)
    }

    /// On WSL, the Windows-side CLI logins: /mnt/c/Users/<user>/<sub>/<name>.
    fn extra_cred_paths(sub: &str, name: &str) -> Vec<PathBuf> {
        if !is_wsl() {
            return Vec::new();
        }
        let mut out: Vec<PathBuf> = std::fs::read_dir("/mnt/c/Users")
            .map(|rd| rd.filter_map(|e| e.ok()).map(|e| e.path().join(sub).join(name)).filter(|p| p.is_file()).collect())
            .unwrap_or_default();
        out.sort();
        out
    }

    fn local_time_string() -> String {
        unix::local_time_string()
    }

    fn single_instance() -> bool {
        unix::lock_file(&Self::config_dir())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unit_and_desktop() {
        let u = unit_text("/opt/aiq 100%/aiq-bridge");
        assert!(u.contains("ExecStart=\"/opt/aiq 100%%/aiq-bridge\" --console"));
        assert!(u.contains("WantedBy=default.target"));
        assert!(desktop_text("/usr/local/bin/aiq-bridge").contains("Exec=\"/usr/local/bin/aiq-bridge\""));
    }
}
