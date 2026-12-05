// Emits `cfg(has_tray)` when this build has a tray/menu-bar UI:
// always on Windows and macOS, on Linux only with `--features tray` (needs GTK3 + appindicator).
fn main() {
    println!("cargo::rustc-check-cfg=cfg(has_tray)");
    let os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let tray_feature = std::env::var_os("CARGO_FEATURE_TRAY").is_some();
    if os == "windows" || os == "macos" || (os == "linux" && tray_feature) {
        println!("cargo::rustc-cfg=has_tray");
    }
}
