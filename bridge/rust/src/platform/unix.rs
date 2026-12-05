//! Helpers shared by macOS and Linux.

use std::path::Path;
use std::process::{Command, Stdio};

/// Local time "YYYY-MM-DD HH:MM:SS" via localtime_r.
#[allow(deprecated)] // libc::time_t on musl
pub fn local_time_string() -> String {
    let t = crate::bridge::now() as libc::time_t;
    let mut tm: libc::tm = unsafe { std::mem::zeroed() };
    if unsafe { libc::localtime_r(&t, &mut tm) }.is_null() {
        let (y, m, d, hh, mm, ss) = crate::normalize::civil_from_epoch(t as i64);
        return format!("{y:04}-{m:02}-{d:02} {hh:02}:{mm:02}:{ss:02}Z");
    }
    format!(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
        tm.tm_year + 1900,
        tm.tm_mon + 1,
        tm.tm_mday,
        tm.tm_hour,
        tm.tm_min,
        tm.tm_sec
    )
}

#[cfg_attr(not(has_tray), allow(dead_code))]
/// Exclusive non-blocking flock on `<dir>/tray.lock`; the fd is leaked on purpose
/// so the lock lives as long as the process.
pub fn lock_file(dir: &Path) -> bool {
    use std::os::unix::io::IntoRawFd;
    let _ = std::fs::create_dir_all(dir);
    let Ok(f) = std::fs::OpenOptions::new().create(true).truncate(false).write(true).open(dir.join("tray.lock")) else {
        return true; // cannot lock -> do not block startup
    };
    let fd = f.into_raw_fd();
    unsafe { libc::flock(fd, libc::LOCK_EX | libc::LOCK_NB) == 0 }
}

/// Start a program detached (opener commands); output discarded, reaped on a helper thread.
#[cfg_attr(not(has_tray), allow(dead_code))]
pub fn spawn_quiet(prog: &str, args: &[&str]) {
    if let Ok(mut child) = Command::new(prog).args(args).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn() {
        std::thread::spawn(move || child.wait());
    }
}

/// Run a command for --install-service and describe it: "$ cmd args -> ok/exit N".
pub fn run_logged(prog: &str, args: &[&str]) -> (bool, String) {
    let shown = format!("$ {} {}", prog, args.join(" "));
    match Command::new(prog).args(args).stdin(Stdio::null()).output() {
        Ok(o) if o.status.success() => (true, format!("{shown}  -> ok")),
        Ok(o) => {
            let err = String::from_utf8_lossy(&o.stderr).trim().to_string();
            (false, format!("{shown}  -> exit {} {}", o.status.code().unwrap_or(-1), err))
        }
        Err(e) => (false, format!("{shown}  -> cannot run: {e}")),
    }
}

/// Write a file, creating parent dirs.
pub fn write_file(path: &Path, content: &str) -> Result<(), String> {
    if let Some(p) = path.parent() {
        std::fs::create_dir_all(p).map_err(|e| format!("{}: {e}", p.display()))?;
    }
    std::fs::write(path, content).map_err(|e| format!("{}: {e}", path.display()))
}

pub fn remove_file(path: &Path) -> Result<bool, String> {
    match std::fs::remove_file(path) {
        Ok(()) => Ok(true),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(false),
        Err(e) => Err(format!("{}: {e}", path.display())),
    }
}

pub fn current_exe() -> Result<String, String> {
    std::env::current_exe()
        .and_then(|p| p.canonicalize())
        .map(|p| p.to_string_lossy().into_owned())
        .map_err(|e| format!("cannot find own executable: {e}"))
}
