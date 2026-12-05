//! Tiny logger: capped/rotated file (+ stderr when a console is attached).
//! Never pass secrets to it; tokens are only ever shown via `redact()`.

use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::PathBuf;
use std::sync::Mutex;

const MAX_LOG_BYTES: u64 = 512 * 1024;

#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
pub enum Level {
    Debug = 0,
    Info = 1,
    Warn = 2,
}

struct State {
    file: Option<PathBuf>,
    level: Level,
    stderr: bool,
}

static STATE: Mutex<State> = Mutex::new(State { file: None, level: Level::Info, stderr: false });

pub fn init(file: Option<PathBuf>, level: Level, stderr: bool) {
    if let Some(p) = file.as_ref().and_then(|f| f.parent()) {
        let _ = fs::create_dir_all(p);
    }
    if let Ok(mut s) = STATE.lock() {
        s.file = file;
        s.level = level;
        s.stderr = stderr;
    }
}

pub fn enabled(level: Level) -> bool {
    STATE.lock().map(|s| level >= s.level).unwrap_or(false)
}

/// First 6 chars of a secret only.
pub fn redact(s: &str) -> String {
    if s.is_empty() {
        return "<none>".into();
    }
    format!("{}...", s.chars().take(6).collect::<String>())
}

pub fn log(level: Level, msg: &str) {
    let Ok(s) = STATE.lock() else { return };
    if level < s.level {
        return;
    }
    let tag = match level {
        Level::Debug => "DEBUG",
        Level::Info => "INFO",
        Level::Warn => "WARNING",
    };
    let line = format!("{} {} {}\n", <crate::platform::P as crate::platform::Platform>::local_time_string(), tag, msg);
    if s.stderr {
        let _ = std::io::stderr().write_all(line.as_bytes());
    }
    if let Some(path) = &s.file {
        if fs::metadata(path).map(|m| m.len() > MAX_LOG_BYTES).unwrap_or(false) {
            let mut old = path.clone().into_os_string();
            old.push(".1");
            let _ = fs::remove_file(&old);
            let _ = fs::rename(path, &old);
        }
        if let Ok(mut f) = OpenOptions::new().create(true).append(true).open(path) {
            let _ = f.write_all(line.as_bytes());
        }
    }
}

#[macro_export]
macro_rules! info { ($($t:tt)*) => { $crate::logger::log($crate::logger::Level::Info, &format!($($t)*)) } }
#[macro_export]
macro_rules! warn { ($($t:tt)*) => { $crate::logger::log($crate::logger::Level::Warn, &format!($($t)*)) } }
#[macro_export]
macro_rules! debug { ($($t:tt)*) => { if $crate::logger::enabled($crate::logger::Level::Debug) { $crate::logger::log($crate::logger::Level::Debug, &format!($($t)*)) } } }
