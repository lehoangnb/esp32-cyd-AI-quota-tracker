//! macOS: ~/Library paths, `open`, LaunchAgent autostart, Claude creds from the login Keychain.

use super::unix;
use super::{home_dir, Platform};
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{Duration, Instant};

pub struct Os;

pub const LABEL: &str = "local.aiq.bridge";
const KEYCHAIN_SERVICE: &str = "Claude Code-credentials";
static KEYCHAIN_OFF: AtomicBool = AtomicBool::new(false);

fn agent_plist() -> PathBuf {
    home_dir().join("Library").join("LaunchAgents").join(format!("{LABEL}.plist"))
}

fn xml_escape(s: &str) -> String {
    s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;")
}

/// LaunchAgent plist. Tray variant: start once at login. Service variant: `--console`, kept alive.
pub fn plist_text(exe: &str, service: bool) -> String {
    let mut args = format!("    <string>{}</string>\n", xml_escape(exe));
    if service {
        args.push_str("    <string>--console</string>\n");
    }
    format!(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\
         <!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n\
         <plist version=\"1.0\">\n<dict>\n\
         \x20 <key>Label</key><string>{LABEL}</string>\n\
         \x20 <key>ProgramArguments</key>\n  <array>\n{args}  </array>\n\
         \x20 <key>RunAtLoad</key><true/>\n\
         \x20 <key>KeepAlive</key>{}\n\
         \x20 <key>ProcessType</key><string>{}</string>\n\
         </dict>\n</plist>\n",
        if service { "<true/>" } else { "<false/>" },
        if service { "Background" } else { "Interactive" }
    )
}

fn gui_domain() -> String {
    format!("gui/{}", unsafe { libc::getuid() })
}

impl Platform for Os {
    fn config_dir() -> PathBuf {
        home_dir().join("Library").join("Application Support").join("aiq-bridge")
    }

    fn log_file() -> PathBuf {
        home_dir().join("Library").join("Logs").join("aiq-bridge.log")
    }

    fn open_url(url: &str) {
        unix::spawn_quiet("/usr/bin/open", &[url]);
    }

    fn open_file(path: &Path) {
        // -t: default text editor (TextEdit) even for .toml / .log
        unix::spawn_quiet("/usr/bin/open", &["-t", &path.to_string_lossy()]);
    }

    fn autostart_enabled() -> bool {
        agent_plist().is_file()
    }

    /// Tray toggle: only writes/removes the plist (launchd picks it up at next login);
    /// it does not bootout, which would kill this very process if launchd started it.
    fn set_autostart(enable: bool) -> Result<(), String> {
        if enable {
            unix::write_file(&agent_plist(), &plist_text(&unix::current_exe()?, false))
        } else {
            unix::remove_file(&agent_plist()).map(|_| ())
        }
    }

    fn install_service() -> Result<Vec<String>, String> {
        let path = agent_plist();
        let p = path.to_string_lossy().into_owned();
        let domain = gui_domain();
        let mut lines = Vec::new();
        if path.is_file() {
            lines.push(unix::run_logged("/bin/launchctl", &["bootout", &format!("{domain}/{LABEL}")]).1);
        }
        unix::write_file(&path, &plist_text(&unix::current_exe()?, true))?;
        lines.push(format!("wrote {p}"));
        let (ok, l) = unix::run_logged("/bin/launchctl", &["bootstrap", &domain, &p]);
        lines.push(l);
        if !ok {
            lines.push(unix::run_logged("/bin/launchctl", &["load", "-w", &p]).1);
        }
        lines.push(format!("status: launchctl print {domain}/{LABEL}   log: {}", Self::log_file().display()));
        Ok(lines)
    }

    fn uninstall_service() -> Result<Vec<String>, String> {
        let path = agent_plist();
        let mut lines = vec![unix::run_logged("/bin/launchctl", &["bootout", &format!("{}/{LABEL}", gui_domain())]).1];
        if unix::remove_file(&path)? {
            lines.push(format!("removed {}", path.display()));
        }
        Ok(lines)
    }

    /// `security find-generic-password -s "Claude Code-credentials" -w`. The first read may
    /// show a Keychain prompt ("Always Allow"), so wait up to 2 minutes. Output is never logged.
    fn claude_secure_store() -> Option<String> {
        // After a denied / cancelled / timed-out prompt, stop asking for the rest of this run
        // (otherwise macOS would prompt every cycle). "Item not found" (exit 44) is retried.
        if KEYCHAIN_OFF.load(Ordering::Relaxed) {
            return None;
        }
        let mut child = Command::new("/usr/bin/security")
            .args(["find-generic-password", "-s", KEYCHAIN_SERVICE, "-w"])
            .stdin(Stdio::null())
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()
            .ok()?;
        // Read stdout on a helper thread so a full pipe can never block the child. Never logged.
        let mut stdout = child.stdout.take()?;
        let reader = std::thread::spawn(move || {
            let mut out = String::new();
            let _ = stdout.read_to_string(&mut out);
            out
        });
        let deadline = Instant::now() + Duration::from_secs(120);
        let status = loop {
            match child.try_wait() {
                Ok(Some(st)) => break Some(st),
                Ok(None) if Instant::now() < deadline => std::thread::sleep(Duration::from_millis(200)),
                _ => {
                    let _ = child.kill();
                    let _ = child.wait();
                    break None;
                }
            }
        };
        let out = reader.join().unwrap_or_default();
        match status {
            Some(st) if st.success() => {
                let out = out.trim();
                if out.is_empty() { None } else { Some(out.to_string()) }
            }
            Some(st) if st.code() == Some(44) => {
                crate::debug!("keychain item '{KEYCHAIN_SERVICE}' not found");
                None
            }
            other => {
                KEYCHAIN_OFF.store(true, Ordering::Relaxed);
                let why = match other {
                    None => "timed out".to_string(),
                    Some(st) => format!("denied or unavailable (exit {:?})", st.code()),
                };
                crate::warn!(
                    "keychain read {why}; not asking again until restart (answer the prompt with 'Always Allow', or set claude_creds)"
                );
                None
            }
        }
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
    #[test]
    fn plist() {
        let t = super::plist_text("/Applications/A&B/aiq-bridge", true);
        assert!(t.contains("<string>/Applications/A&amp;B/aiq-bridge</string>"));
        assert!(t.contains("<string>--console</string>"));
        assert!(t.contains("<key>KeepAlive</key><true/>"));
        assert!(!super::plist_text("/x", false).contains("--console"));
    }
}
