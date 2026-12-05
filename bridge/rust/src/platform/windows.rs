//! Windows: Win32 console attach, HKCU Run autostart, ShellExecute, named-mutex single instance.

use super::{env_path, home_dir, Platform};
use std::ffi::OsStr;
use std::os::windows::ffi::OsStrExt;
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut};
use windows_sys::Win32::Foundation::{GetLastError, ERROR_ALREADY_EXISTS, ERROR_SUCCESS, GENERIC_READ, GENERIC_WRITE, INVALID_HANDLE_VALUE, SYSTEMTIME};
use windows_sys::Win32::Storage::FileSystem::{CreateFileW, FILE_SHARE_READ, FILE_SHARE_WRITE, OPEN_EXISTING};
use windows_sys::Win32::System::Console::{AllocConsole, AttachConsole, GetStdHandle, SetStdHandle, ATTACH_PARENT_PROCESS, STD_ERROR_HANDLE, STD_OUTPUT_HANDLE};
use windows_sys::Win32::System::Registry::{RegDeleteKeyValueW, RegGetValueW, RegSetKeyValueW, HKEY_CURRENT_USER, REG_SZ, RRF_RT_REG_SZ};
use windows_sys::Win32::System::SystemInformation::GetLocalTime;
use windows_sys::Win32::System::Threading::CreateMutexW;
use windows_sys::Win32::UI::Shell::ShellExecuteW;
use windows_sys::Win32::UI::WindowsAndMessaging::{MessageBoxW, MB_ICONWARNING, MB_OK, SW_SHOWNORMAL};

pub struct Os;

fn wide(s: &str) -> Vec<u16> {
    OsStr::new(s).encode_wide().chain(std::iter::once(0)).collect()
}

const RUN_KEY: &str = r"Software\Microsoft\Windows\CurrentVersion\Run";
const RUN_VALUE: &str = "AIQ Bridge";

/// ShellExecute "open" (URL or file); `app` optionally names the program (e.g. notepad.exe).
fn shell_open(target: &str, app: Option<&str>) {
    let verb = wide("open");
    unsafe {
        match app {
            Some(a) => {
                let (a, t) = (wide(a), wide(&format!("\"{target}\"")));
                ShellExecuteW(null_mut(), verb.as_ptr(), a.as_ptr(), t.as_ptr(), null(), SW_SHOWNORMAL);
            }
            None => {
                let t = wide(target);
                ShellExecuteW(null_mut(), verb.as_ptr(), t.as_ptr(), null(), null(), SW_SHOWNORMAL);
            }
        }
    }
}

fn has_std_out() -> bool {
    unsafe {
        let h = GetStdHandle(STD_OUTPUT_HANDLE);
        !h.is_null() && h != INVALID_HANDLE_VALUE
    }
}

impl Platform for Os {
    fn config_dir() -> PathBuf {
        env_path("APPDATA").unwrap_or_else(|| home_dir().join("AppData").join("Roaming")).join("aiq-bridge")
    }

    fn log_file() -> PathBuf {
        Self::config_dir().join("bridge.log")
    }

    fn open_url(url: &str) {
        shell_open(url, None);
    }

    fn open_file(path: &Path) {
        shell_open(&path.to_string_lossy(), Some("notepad.exe"));
    }

    fn autostart_enabled() -> bool {
        let (k, v) = (wide(RUN_KEY), wide(RUN_VALUE));
        let mut size: u32 = 0;
        unsafe { RegGetValueW(HKEY_CURRENT_USER, k.as_ptr(), v.as_ptr(), RRF_RT_REG_SZ, null_mut(), null_mut(), &mut size) == ERROR_SUCCESS }
    }

    /// HKCU\...\Run\"AIQ Bridge" = "<exe>" (tray mode, no args).
    fn set_autostart(enable: bool) -> Result<(), String> {
        let (k, v) = (wide(RUN_KEY), wide(RUN_VALUE));
        let rc = unsafe {
            if enable {
                let exe = std::env::current_exe().map_err(|e| e.to_string())?;
                let data = wide(&format!("\"{}\"", exe.display()));
                RegSetKeyValueW(HKEY_CURRENT_USER, k.as_ptr(), v.as_ptr(), REG_SZ, data.as_ptr() as *const _, (data.len() * 2) as u32)
            } else {
                RegDeleteKeyValueW(HKEY_CURRENT_USER, k.as_ptr(), v.as_ptr())
            }
        };
        if rc == ERROR_SUCCESS || (!enable && rc == 2) {
            Ok(())
        } else {
            Err(format!("registry error {rc}"))
        }
    }

    fn install_service() -> Result<Vec<String>, String> {
        Self::set_autostart(true)?;
        Ok(vec![
            format!(r"set HKCU\{RUN_KEY}\{RUN_VALUE} (tray app starts at login)"),
            "same as the tray menu 'Run at login'; install_task_windows.ps1 is the Task Scheduler alternative".into(),
        ])
    }

    fn uninstall_service() -> Result<Vec<String>, String> {
        Self::set_autostart(false)?;
        Ok(vec![format!(r"removed HKCU\{RUN_KEY}\{RUN_VALUE}")])
    }

    /// Attach to the parent console (or allocate one if `alloc`). Returns true if output is usable.
    fn attach_console(alloc: bool) -> bool {
        unsafe {
            let attached = AttachConsole(ATTACH_PARENT_PROCESS) != 0 || (alloc && AllocConsole() != 0);
            if attached {
                // A GUI-subsystem process may have no std handles even after attaching;
                // keep inherited handles (pipes/redirection) and only fill in missing ones.
                for id in [STD_OUTPUT_HANDLE, STD_ERROR_HANDLE] {
                    let h = GetStdHandle(id);
                    if h.is_null() || h == INVALID_HANDLE_VALUE {
                        let name = wide("CONOUT$");
                        let c = CreateFileW(name.as_ptr(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, null(), OPEN_EXISTING, 0, null_mut());
                        if c != INVALID_HANDLE_VALUE {
                            SetStdHandle(id, c);
                        }
                    }
                }
            }
            attached || has_std_out()
        }
    }

    fn local_time_string() -> String {
        let mut t: SYSTEMTIME = unsafe { std::mem::zeroed() };
        unsafe { GetLocalTime(&mut t) };
        format!("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond)
    }

    fn message_box(text: &str) {
        let (t, c) = (wide(text), wide("AIQ Bridge"));
        unsafe { MessageBoxW(null_mut(), t.as_ptr(), c.as_ptr(), MB_OK | MB_ICONWARNING) };
    }

    fn single_instance() -> bool {
        let n = wide(r"Local\aiq-bridge-tray");
        unsafe {
            let h = CreateMutexW(null(), 0, n.as_ptr());
            // Handle intentionally leaked: it must live for the whole process.
            !(h.is_null() || GetLastError() == ERROR_ALREADY_EXISTS)
        }
    }
}
