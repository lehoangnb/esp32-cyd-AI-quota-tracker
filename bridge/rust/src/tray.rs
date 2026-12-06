//! Tray mode: one OS-independent tray app (`app::TrayApp`: menu, icon, worker thread running the
//! bridge cycles) driven by a per-OS event loop: Win32 message loop (Windows), tao/NSApplication
//! (macOS), GTK main loop (Linux, `--features tray`). Headless Linux builds have no tray.
#![cfg_attr(not(has_tray), allow(dead_code, unused_imports))]

use crate::bridge::{Bridge, Outcome};
use crate::normalize::{clip, Push};
use crate::settings::{self, Args};
use std::collections::HashMap;

/// Last known state per account, shared with the UI thread.
#[derive(Default, Clone, Debug)]
pub struct AccountStatus {
    pub last: Option<Push>,
    pub error: Option<String>,
}

#[derive(Clone, Debug)]
pub struct Status {
    pub accounts: HashMap<String, AccountStatus>,
    pub enabled: Vec<String>,
    pub device: Option<Result<String, String>>,
    pub device_url: String,
    pub warn_pct: f64,
    pub crit_pct: f64,
    pub rev: u64,
}

impl Default for Status {
    fn default() -> Self {
        Status {
            accounts: HashMap::new(),
            enabled: vec!["claude".into(), "codex".into()],
            device: None,
            device_url: settings::DEFAULT_DEVICE.into(),
            warn_pct: 75.0,
            crit_pct: 90.0,
            rev: 0,
        }
    }
}

impl Status {
    pub fn apply(&mut self, outs: &[Outcome]) {
        self.accounts.retain(|id,_| self.enabled.contains(id));
        for o in outs {
            let ps = self.accounts.entry(o.account.clone()).or_default();
            match &o.result {
                Ok(p) => {
                    ps.last = Some(p.clone());
                    ps.error = if p.error.is_empty() { None } else { Some(p.error.clone()) };
                }
                // Keep the last good data, like the device does.
                Err(e) => ps.error = Some(e.clone()),
            }
            if let Some(r) = &o.push {
                self.device = Some(r.clone());
            }
        }
        self.rev += 1;
    }

    /// Highest known 5h/7d percent over enabled accounts.
    pub fn max_pct(&self) -> Option<f64> {
        self.enabled
            .iter()
            .filter_map(|id| self.accounts.get(id)?.last.as_ref())
            .flat_map(|p| [p.five_hour.pct, p.seven_day.pct])
            .filter(|v| *v >= 0.0)
            .fold(None, |m: Option<f64>, v| Some(m.map_or(v, |m| m.max(v))))
    }

    pub fn tooltip(&self) -> String {
        let mut tip = self.enabled.iter().map(|id| self.line(id)).collect::<Vec<_>>().join(" | ");
        // Windows permits 127 UTF-16 units. Keep every id when detailed lines will not fit;
        // the menu always contains full per-account percentages and errors.
        if tip.len() > 100 { tip = format!("{} | max {}",self.enabled.join(", "),self.max_pct().map(|v| format!("{v:.0}%")).unwrap_or_else(|| "?".into())); }
        match &self.device {
            Some(Err(e)) if e.contains("api-key") => tip.push_str(" | bad API key"),
            Some(Err(_)) => tip.push_str(" | offline"),
            _ => {}
        }
        clip(&tip,127)
    }

    pub fn color(&self) -> [u8; 3] {
        match self.max_pct() {
            None => [0x6B, 0x72, 0x80],
            Some(v) if v >= self.crit_pct => [0xEF, 0x44, 0x44],
            Some(v) if v >= self.warn_pct => [0xF5, 0x9E, 0x0B],
            Some(_) => [0x22, 0xC5, 0x5E],
        }
    }
}

pub const ICON_SIZE: u32 = 32;

/// Donut gauge icon (RGBA 32x32): arc length = max pct, color = threshold color.
pub fn icon_rgba(pct: Option<f64>, color: [u8; 3]) -> Vec<u8> {
    let n = ICON_SIZE as usize;
    let mut buf = vec![0u8; n * n * 4];
    let c = n as f64 / 2.0;
    let (outer, inner, dot) = (15.5f64, 9.0f64, 4.5f64);
    let frac = pct.map(|p| (p / 100.0).clamp(0.0, 1.0)).unwrap_or(1.0);
    let track = [0x9C, 0xA3, 0xAF];
    for y in 0..n {
        for x in 0..n {
            let (dx, dy) = (x as f64 + 0.5 - c, y as f64 + 0.5 - c);
            let r = (dx * dx + dy * dy).sqrt();
            let ring = (outer - r + 0.5).clamp(0.0, 1.0) * (r - inner + 0.5).clamp(0.0, 1.0);
            let center = (dot - r + 0.5).clamp(0.0, 1.0);
            let mut a = dx.atan2(-dy); // 0 at 12 o'clock, clockwise
            if a < 0.0 {
                a += std::f64::consts::TAU;
            }
            let on_arc = a / std::f64::consts::TAU <= frac;
            let (rgb, alpha) = if ring > 0.0 {
                if on_arc { (color, ring) } else { (track, ring * 0.55) }
            } else if center > 0.0 {
                (color, center)
            } else {
                continue;
            };
            let i = (y * n + x) * 4;
            buf[i..i + 3].copy_from_slice(&rgb);
            buf[i + 3] = (alpha * 255.0).round() as u8;
        }
    }
    buf
}

impl Status {
    /// One menu line per account (Linux has no tooltips).
    #[cfg_attr(windows, allow(dead_code))]
    pub fn line(&self, name: &str) -> String {
        let pct = |v: f64| if v < 0.0 { "?".to_string() } else { format!("{v:.0}%") };
        if !self.enabled.iter().any(|id| id == name) { return format!("{name}: off"); }
        let Some(st) = self.accounts.get(name) else { return format!("{name}: --"); };
        match (&st.last, &st.error) {
            (Some(l), err) => format!(
                "{name}: 5h {} / 7d {}{}",
                pct(l.five_hour.pct),
                pct(l.seven_day.pct),
                if err.is_some() { " (!)" } else { "" }
            ),
            (None, Some(e)) => format!("{name}: {}", clip(e, 40)),
            (None, None) => format!("{name}: --"),
        }
    }

    #[cfg_attr(windows, allow(dead_code))]
    pub fn device_line(&self) -> String {
        match &self.device {
            None => "Device: --".into(),
            Some(Ok(_)) => format!("Device: ok ({})", clip(&self.device_url, 40)),
            Some(Err(e)) if e.contains("api-key") => "Device: bad API key".into(),
            Some(Err(_)) => "Device: unreachable".into(),
        }
    }
}

/// Tray UI shared by all OSes; each OS only supplies the event loop (see `run`).
#[cfg(has_tray)]
mod app {
    use super::*;
    use crate::logger;
    use crate::platform::{Platform, P};
    use crate::{info, warn};
    use std::path::PathBuf;
    use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
    use std::sync::{Arc, Mutex};
    use std::thread::JoinHandle;
    use tray_icon::menu::{CheckMenuItem, Menu, MenuEvent, MenuItem, PredefinedMenuItem};
    use tray_icon::{Icon, TrayIcon, TrayIconBuilder, TrayIconEvent};

    /// Wakes the UI loop (Windows: posts a thread message; elsewhere the loop polls).
    pub type Waker = Arc<dyn Fn() + Send + Sync>;

    enum Cmd {
        Refresh,
        Quit,
    }

    fn make_icon(st: &Status) -> Option<Icon> {
        Icon::from_rgba(icon_rgba(st.max_pct(), st.color()), ICON_SIZE, ICON_SIZE).ok()
    }

    fn worker(args: Args, status: Arc<Mutex<Status>>, rx: Receiver<Cmd>, wake: Waker) {
        let mut bridge = Bridge::default();
        loop {
            let s = settings::resolve(&args);
            if let Some(e) = &s.config_error {
                warn!("{e}");
            }
            let (_, outs) = bridge.run_cycle(&s, false, &mut |_| {});
            if let Ok(mut st) = status.lock() {
                st.enabled = Bridge::accounts(&s).into_iter().map(|a| a.id).collect();
                st.device_url = bridge.device.active.clone().unwrap_or_else(|| s.devices[0].clone());
                st.warn_pct = s.warn_pct;
                st.crit_pct = s.crit_pct;
                st.apply(&outs);
            }
            wake();
            match rx.recv_timeout(bridge.next_delay(s.interval)) {
                Ok(Cmd::Refresh) => { bridge.refresh(); info!("refresh requested"); }
                Ok(Cmd::Quit) | Err(RecvTimeoutError::Disconnected) => break,
                Err(RecvTimeoutError::Timeout) => {}
            }
        }
    }

    pub struct TrayApp {
        tray: TrayIcon,
        menu: Menu,
        login: CheckMenuItem,
        /// Status lines at the top of the menu, updated when the account list changes.
        lines: Vec<MenuItem>,
        status: Arc<Mutex<Status>>,
        cmd_tx: Sender<Cmd>,
        menu_rx: Receiver<String>,
        cfg_path: PathBuf,
        log_path: PathBuf,
        shown_rev: u64,
        handle: Option<JoinHandle<()>>,
    }

    impl TrayApp {
        /// Must run on the UI (main) thread, after the OS event loop / GTK is initialised.
        pub fn new(args: &Args, wake: Waker) -> Result<TrayApp, String> {
            let s = settings::resolve(args);
            info!(
                "aiq-bridge {} tray mode, device {}, interval {}s, api key {}",
                settings::VERSION,
                s.devices.join(","),
                s.interval,
                if s.api_key.is_some() { "set" } else { "not set" }
            );
            let status = Arc::new(Mutex::new(Status {
                enabled: Bridge::accounts(&s).into_iter().map(|a| a.id).collect(),
                device_url: s.devices[0].clone(),
                warn_pct: s.warn_pct,
                crit_pct: s.crit_pct,
                ..Status::default()
            }));
            let initial = status.lock().map(|s| s.clone()).unwrap_or_default();

            let menu = Menu::new();
            let lines: Vec<MenuItem> = initial.enabled.iter().enumerate().map(|(i,id)|
                MenuItem::with_id(format!("st_{i}"),initial.line(id),false,None))
                .chain(std::iter::once(MenuItem::with_id("st_device",initial.device_line(),false,None))).collect();
            let open = MenuItem::with_id("open", "Open dashboard", true, None);
            let refresh = MenuItem::with_id("refresh", "Refresh now", true, None);
            let login = CheckMenuItem::with_id("login", "Run at login", true, P::autostart_enabled(), None);
            let config = MenuItem::with_id("config", "Open config file", true, None);
            let log = MenuItem::with_id("log", "Open log file", true, None);
            let quit = MenuItem::with_id("quit", "Quit", true, None);
            let sep0 = PredefinedMenuItem::separator();
            let sep1 = PredefinedMenuItem::separator();
            let sep2 = PredefinedMenuItem::separator();
            for l in &lines {
                let _ = menu.append(l);
            }
            if !lines.is_empty() {
                let _ = menu.append(&sep0);
            }
            for item in [&open as &dyn tray_icon::menu::IsMenuItem, &refresh, &sep1, &login, &config, &log, &sep2, &quit] {
                let _ = menu.append(item);
            }

            let (menu_tx, menu_rx) = channel::<String>();
            let menu_tx = Arc::new(Mutex::new(menu_tx));
            let (tx, wk) = (menu_tx.clone(), wake.clone());
            MenuEvent::set_event_handler(Some(Arc::new(move |e: MenuEvent| {
                if let Ok(tx) = tx.lock() {
                    let _ = tx.send(e.id.0.clone());
                }
                wk();
            })));
            let wk = wake.clone();
            TrayIconEvent::set_event_handler(Some(move |e: TrayIconEvent| {
                if let TrayIconEvent::DoubleClick { .. } = e {
                    if let Ok(tx) = menu_tx.lock() {
                        let _ = tx.send("open".into());
                    }
                    wk();
                }
            }));

            let mut builder = TrayIconBuilder::new().with_menu(Box::new(menu.clone())).with_tooltip("AIQ Bridge: starting...");
            if let Some(icon) = make_icon(&initial) {
                builder = builder.with_icon(icon);
            }
            let tray = builder.build().map_err(|e| format!("cannot create tray icon: {e}"))?;

            let (cmd_tx, cmd_rx) = channel::<Cmd>();
            let (worker_status, worker_args) = (status.clone(), args.clone());
            let handle = std::thread::spawn(move || worker(worker_args, worker_status, cmd_rx, wake));
            Ok(TrayApp {
                tray,
                menu,
                login,
                lines,
                status,
                cmd_tx,
                menu_rx,
                cfg_path: settings::config_path(args),
                log_path: settings::log_path(args),
                shown_rev: u64::MAX,
                handle: Some(handle),
            })
        }

        fn open_dashboard(&self) {
            let url = self.status.lock().map(|s| s.device_url.clone()).unwrap_or_default();
            if url.starts_with("http://") || url.starts_with("https://") {
                P::open_url(&url);
            }
        }

        /// Handle pending menu clicks and refresh the icon. Returns false on Quit.
        pub fn poll(&mut self) -> bool {
            while let Ok(id) = self.menu_rx.try_recv() {
                match id.as_str() {
                    "open" => self.open_dashboard(),
                    "refresh" => {
                        let _ = self.cmd_tx.send(Cmd::Refresh);
                    }
                    "login" => {
                        let want = !P::autostart_enabled();
                        match P::set_autostart(want) {
                            Ok(()) => info!("run at login {}", if want { "enabled" } else { "disabled" }),
                            Err(e) => warn!("run at login: {e}"),
                        }
                        self.login.set_checked(P::autostart_enabled());
                    }
                    "config" => {
                        if let Err(e) = settings::ensure_config_file(&self.cfg_path) {
                            warn!("cannot create {}: {e}", self.cfg_path.display());
                        }
                        P::open_file(&self.cfg_path);
                    }
                    "log" => {
                        logger::log(logger::Level::Info, "log opened from tray");
                        P::open_file(&self.log_path);
                    }
                    "quit" => return false,
                    _ => {}
                }
            }
            let snapshot = self.status.lock().ok().filter(|s| s.rev != self.shown_rev).map(|s| s.clone());
            if let Some(st) = snapshot {
                self.shown_rev = st.rev;
                let _ = self.tray.set_tooltip(Some(st.tooltip()));
                let _ = self.tray.set_icon(make_icon(&st));
                let texts: Vec<String> = st.enabled.iter().map(|id| st.line(id)).chain(std::iter::once(st.device_line())).collect();
                if self.lines.len() != texts.len() {
                    for item in self.lines.drain(..) { let _ = self.menu.remove(&item); }
                    for (i,text) in texts.iter().enumerate() {
                        let item = MenuItem::with_id(format!("st_{i}"),text,false,None);
                        let _ = self.menu.insert(&item,i);
                        self.lines.push(item);
                    }
                } else {
                    for (item,text) in self.lines.iter().zip(&texts) { item.set_text(text); }
                }
                if !cfg!(windows) { self.tray.set_title(st.max_pct().map(|v| format!("{v:.0}%"))); }

            }
            true
        }

        pub fn shutdown(mut self) {
            let _ = self.cmd_tx.send(Cmd::Quit);
            let handle = self.handle.take();
            drop(self);
            if let Some(h) = handle {
                let _ = h.join();
            }
            info!("stopped");
        }
    }
}

/// Windows: Win32 message loop on the main thread (unchanged behaviour from 1.0).
#[cfg(windows)]
pub fn run(args: Args) -> Option<i32> {
    use crate::info;
    use crate::platform::{Platform, P};
    use std::sync::Arc;
    use windows_sys::Win32::System::Threading::GetCurrentThreadId;
    use windows_sys::Win32::UI::WindowsAndMessaging::{
        DispatchMessageW, GetMessageW, PostThreadMessageW, SetTimer, TranslateMessage, MSG, WM_APP, WM_TIMER,
    };
    const WM_APP_WAKE: u32 = WM_APP + 1;

    if !P::single_instance() {
        info!("another tray instance is already running; exiting");
        return Some(0);
    }
    let tid = unsafe { GetCurrentThreadId() };
    let wake: app::Waker = Arc::new(move || unsafe {
        PostThreadMessageW(tid, WM_APP_WAKE, 0, 0);
    });
    let mut tray = match app::TrayApp::new(&args, wake) {
        Ok(t) => t,
        Err(e) => {
            crate::warn!("{e}");
            P::message_box(&e);
            return Some(1);
        }
    };
    unsafe { SetTimer(std::ptr::null_mut(), 0, 2000, None) };
    let mut msg: MSG = unsafe { std::mem::zeroed() };
    loop {
        let r = unsafe { GetMessageW(&mut msg, std::ptr::null_mut(), 0, 0) };
        if r == 0 || r == -1 {
            break;
        }
        let thread_msg = msg.hwnd.is_null();
        if !(thread_msg && (msg.message == WM_APP_WAKE || msg.message == WM_TIMER)) {
            unsafe {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if !tray.poll() {
            break;
        }
    }
    tray.shutdown();
    Some(0)
}

/// macOS: menu-bar item on a tao (NSApplication) event loop, Accessory policy = no Dock icon.
#[cfg(target_os = "macos")]
pub fn run(args: Args) -> Option<i32> {
    use crate::info;
    use crate::platform::{Platform, P};
    use std::sync::{Arc, Mutex};
    use std::time::{Duration, Instant};
    use tao::event::{Event, StartCause};
    use tao::event_loop::{ControlFlow, EventLoopBuilder};
    use tao::platform::macos::{ActivationPolicy, EventLoopExtMacOS};

    if !P::single_instance() {
        info!("another tray instance is already running; exiting");
        return Some(0);
    }
    let mut event_loop = EventLoopBuilder::<()>::with_user_event().build();
    event_loop.set_activation_policy(ActivationPolicy::Accessory);
    let proxy = Mutex::new(event_loop.create_proxy());
    let wake: app::Waker = Arc::new(move || {
        if let Ok(p) = proxy.lock() {
            let _ = p.send_event(());
        }
    });
    let mut tray: Option<app::TrayApp> = None;
    event_loop.run(move |event, _, cf| {
        *cf = ControlFlow::WaitUntil(Instant::now() + Duration::from_millis(500));
        if let Event::NewEvents(StartCause::Init) = event {
            match app::TrayApp::new(&args, wake.clone()) {
                Ok(t) => tray = Some(t),
                Err(e) => {
                    crate::warn!("{e}");
                    *cf = ControlFlow::ExitWithCode(1);
                    return;
                }
            }
        }
        if let Some(t) = tray.as_mut()
            && !t.poll()
        {
            if let Some(t) = tray.take() {
                t.shutdown();
            }
            *cf = ControlFlow::Exit;
        }
    })
}

/// Linux (`--features tray`): AppIndicator / StatusNotifier icon on the GTK main loop.
/// Returns None (-> console loop) when there is no display.
#[cfg(all(target_os = "linux", has_tray))]
pub fn run(args: Args) -> Option<i32> {
    use crate::platform::{Platform, P};
    use crate::{info, warn};
    use std::cell::RefCell;
    use std::rc::Rc;
    use std::sync::Arc;
    use std::time::Duration;

    if let Err(e) = gtk::init() {
        warn!("no tray (GTK init failed: {e}); running console loop");
        return None;
    }
    if !P::single_instance() {
        info!("another tray instance is already running; exiting");
        return Some(0);
    }
    let tray = match app::TrayApp::new(&args, Arc::new(|| {})) {
        Ok(t) => Rc::new(RefCell::new(Some(t))),
        Err(e) => {
            warn!("{e}; running console loop");
            return None;
        }
    };
    gtk::glib::timeout_add_local(Duration::from_millis(500), move || {
        let mut slot = tray.borrow_mut();
        if let Some(t) = slot.as_mut()
            && t.poll()
        {
            return gtk::glib::ControlFlow::Continue;
        }
        if let Some(t) = slot.take() {
            t.shutdown();
        }
        gtk::main_quit();
        gtk::glib::ControlFlow::Break
    });
    gtk::main();
    Some(0)
}

/// Headless Linux build (no `tray` feature): caller runs the console loop.
#[cfg(not(has_tray))]
pub fn run(_args: Args) -> Option<i32> {
    crate::info!("built without tray support; running console loop");
    None
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::normalize::Window;

    fn push(provider: &str, p5: f64, p7: f64) -> Push {
        Push {
            provider: provider.into(),
            plan: "pro".into(),
            five_hour: Window { pct: p5, reset: 0 },
            seven_day: Window { pct: p7, reset: 0 },
            extra: vec![],
            error: String::new(),
            tokens: None,
            plan_info: None,
        }
    }

    #[test]
    fn tooltip_and_color() {
        let mut st = Status::default();
        assert_eq!(st.tooltip(), "claude: -- | codex: --");
        assert_eq!(st.color(), [0x6B, 0x72, 0x80]);
        st.apply(&[
            Outcome { account: "claude".into(), result: Ok(push("claude", 24.3, 23.0)), push: Some(Ok("x".into())) },
            Outcome { account: "codex".into(), result: Ok(push("codex", 29.0, 10.0)), push: Some(Ok("x".into())) },
        ]);
        assert_eq!(st.tooltip(), "claude: 5h 24% / 7d 23% | codex: 5h 29% / 7d 10%");
        assert_eq!(st.color(), [0x22, 0xC5, 0x5E]);
        st.apply(&[Outcome { account: "claude".into(), result: Err("rate limited (429)".into()), push: Some(Err("dev: timeout".into())) }]);
        assert_eq!(st.tooltip(), "claude: 5h 24% / 7d 23% (!) | codex: 5h 29% / 7d 10% | offline");
        st.apply(&[Outcome { account: "codex".into(), result: Ok(push("codex", 80.0, 91.0)), push: None }]);
        assert_eq!(st.color(), [0xEF, 0x44, 0x44]);
        st.apply(&[Outcome { account: "codex".into(), result: Ok(push("codex", 80.0, -1.0)), push: None }]);
        assert_eq!(st.color(), [0xF5, 0x9E, 0x0B]);
    }

    #[test]
    fn menu_lines() {
        let mut st = Status { enabled: vec!["claude".into()], device_url: "http://aiq.local".into(), ..Status::default() };
        assert_eq!(st.line("claude"), "claude: --");
        assert_eq!(st.line("codex"), "codex: off");
        assert_eq!(st.device_line(), "Device: --");
        st.apply(&[Outcome { account: "claude".into(), result: Ok(push("claude", 24.3, -1.0)), push: Some(Ok("x".into())) }]);
        assert_eq!(st.line("claude"), "claude: 5h 24% / 7d ?");
        assert_eq!(st.device_line(), "Device: ok (http://aiq.local)");
        st.apply(&[Outcome { account: "claude".into(), result: Err("e".into()), push: Some(Err("401 bad api-key".into())) }]);
        assert_eq!(st.line("claude"), "claude: 5h 24% / 7d ? (!)");
        assert_eq!(st.device_line(), "Device: bad API key");
    }

    #[test]
    fn icon_size() {
        let px = icon_rgba(Some(42.0), [1, 2, 3]);
        assert_eq!(px.len(), (ICON_SIZE * ICON_SIZE * 4) as usize);
        assert!(px.chunks(4).any(|p| p[3] == 255));
        assert_eq!(icon_rgba(None, [0, 0, 0]).len(), px.len());
    }

    #[test]
    fn six_accounts_and_two_of_same_provider() {
        let mut st = Status { enabled: (0..6).map(|i| format!("account_id_{i}")).collect(), ..Status::default() };
        for i in 0..6 {
            st.apply(&[Outcome { account: format!("account_id_{i}"), result: Ok(push("claude",if i == 5 {95.0} else {10.0},20.0)), push:None }]);
        }
        assert_eq!(st.accounts.len(),6);
        for id in &st.enabled { assert!(st.tooltip().contains(id)); assert!(st.line(id).contains("5h")); }
        assert_eq!(st.color(),[0xEF,0x44,0x44]);
        assert_eq!(st.accounts["account_id_0"].last.as_ref().unwrap().five_hour.pct,10.0);
    }
}
