//! aiq-bridge: pushes Claude Code / Codex usage to the AIQ ESP32 dashboard.
//! Windows / macOS / Linux (`--features tray`): no arguments -> tray / menu-bar mode.
//! Headless Linux build, or no display: no arguments -> console loop.
//! --once / --dry-run / --console -> console (Windows: attaches to the parent console).
#![cfg_attr(all(windows, not(test)), windows_subsystem = "windows")]

mod bridge;
mod logger;
mod normalize;
mod platform;
mod settings;
mod tray;

use bridge::Bridge;
use logger::Level;
use platform::{Platform, P};
use settings::{Args, VERSION};
use std::io::Write;

fn out(line: &str) {
    let mut o = std::io::stdout().lock();
    let _ = writeln!(o, "{line}");
    let _ = o.flush();
}

fn run_console(args: &Args) -> i32 {
    let mut bridge = Bridge::default();
    let s = settings::resolve(args);
    info!(
        "aiq-bridge {} console mode, device {}, interval {}s{}",
        VERSION,
        if args.dry_run { "dry-run".to_string() } else { s.devices.join(",") },
        s.interval,
        if s.api_key.is_some() { ", api key set" } else { "" }
    );
    loop {
        let s = settings::resolve(args);
        if let Some(e) = &s.config_error {
            warn!("{e}");
        }
        let (ok, _) = bridge.run_cycle(&s, args.dry_run, &mut |l| out(l));
        if args.once {
            return if ok { 0 } else { 1 };
        }
        std::thread::sleep(bridge.next_delay(s.interval));
    }
}

fn main() {
    let args = match settings::parse_args(std::env::args().skip(1)) {
        Ok(a) => a,
        Err(e) => {
            let text = format!("error: {e}\n\n{}", settings::help());
            if P::attach_console(false) {
                eprintln!("{text}");
            } else {
                P::message_box(&text);
            }
            std::process::exit(2);
        }
    };
    let console = args.console_mode() && P::attach_console(args.console);
    if args.help {
        let h = settings::help();
        if console { out(&h) } else { P::message_box(&h) }
        return;
    }
    if args.version {
        out(&format!("aiq-bridge {VERSION}"));
        return;
    }
    if args.install_service || args.uninstall_service {
        let r = if args.install_service { P::install_service() } else { P::uninstall_service() };
        match r {
            Ok(lines) => lines.iter().for_each(|l| out(l)),
            Err(e) => {
                eprintln!("error: {e}");
                std::process::exit(1);
            }
        }
        return;
    }
    let level = if args.verbose >= 2 {
        Level::Debug
    } else if args.verbose == 1 || !(args.once || args.dry_run) {
        Level::Info
    } else {
        Level::Warn
    };
    // Unix always has stderr (terminal, journald or launchd log); Windows only with a console.
    logger::init(Some(settings::log_path(&args)), level, console || cfg!(unix));

    let code = if args.console_mode() {
        run_console(&args)
    } else {
        tray::run(args.clone()).unwrap_or_else(|| run_console(&args))
    };
    std::process::exit(code);
}
