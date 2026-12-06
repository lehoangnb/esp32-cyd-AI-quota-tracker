//! Pure normalization of the provider responses into the contract §7 push schema.
//! Mirrors the device-side parsing in `src/net/quota.cpp` (same field preferences).

use serde::Serialize;
use serde_json::Value;

// Firmware field limits (src/app_state.h): char[16] / char[48], 4 extras.
pub const MAX_LABEL: usize = 15;
pub const MAX_TEXT: usize = 15;
pub const MAX_PLAN: usize = 15;
pub const MAX_ERROR: usize = 47;
pub const MAX_EXTRA: usize = 4;
pub const USAGE_DAYS: i64 = 30;
pub const MAX_SOURCES: usize = 4;
pub const MAX_BILLING: usize = 23;

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Window {
    pub pct: f64,
    pub reset: i64,
}

impl Window {
    pub fn unknown() -> Self {
        Window { pct: -1.0, reset: 0 }
    }
}

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Extra {
    pub label: String,
    pub pct: f64,
    pub reset: i64,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub text: Option<String>,
}

/// Full push payload (contract §7).
#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Push {
    pub provider: String,
    pub plan: String,
    pub five_hour: Window,
    pub seven_day: Window,
    pub extra: Vec<Extra>,
    pub error: String,
    /// Codex only: tokens per day from the account profile.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub tokens: Option<Tokens>,
    /// Claude only: subscription details.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub plan_info: Option<PlanInfo>,
}

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Tokens {
    /// 00:00 UTC of the last entry in `daily`, 0 if there is no daily data.
    pub end: i64,
    pub lifetime: u64,
    pub peak: u64,
    pub streak: u64,
    /// Oldest first, `USAGE_DAYS` entries (empty without daily data).
    pub daily: Vec<u64>,
}

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Source {
    pub name: String,
    pub share: f64,
}

#[derive(Serialize, Clone, Debug, PartialEq, Default)]
pub struct PlanInfo {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub tier: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub status: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub billing: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub since: Option<i64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub extra_usage: Option<bool>,
    #[serde(skip_serializing_if = "Vec::is_empty")]
    pub sources: Vec<Source>,
}

/// Error-only push: the device keeps its last good data.
#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct ErrorPush {
    pub provider: String,
    pub error: String,
}

// ------------------------------------------------------------------ helpers

/// Truthiness of a JSON value (null/false/0/""/[]/{} are false).
pub fn truthy(v: &Value) -> bool {
    match v {
        Value::Null => false,
        Value::Bool(b) => *b,
        Value::Number(n) => n.as_f64().map(|f| f != 0.0).unwrap_or(false),
        Value::String(s) => !s.is_empty(),
        Value::Array(a) => !a.is_empty(),
        Value::Object(o) => !o.is_empty(),
    }
}

/// Clip to `n` chars; longer strings end with `~`.
pub fn clip(s: &str, n: usize) -> String {
    if s.chars().count() <= n {
        return s.to_string();
    }
    let mut out: String = s.chars().take(n.saturating_sub(1)).collect();
    out.push('~');
    out
}

fn num_of(v: &Value) -> Option<f64> {
    match v {
        Value::Number(n) => n.as_f64(),
        Value::String(s) => s.trim().parse::<f64>().ok(),
        _ => None,
    }
}

/// Percent 0..100 rounded to 1 decimal, or -1.0 if unknown.
pub fn to_pct(v: &Value) -> f64 {
    match num_of(v) {
        Some(f) if !f.is_nan() => {
            let c = f.clamp(0.0, 100.0);
            (c * 10.0).round() / 10.0
        }
        _ => -1.0,
    }
}

fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

/// Civil date/time from epoch seconds (UTC): (y, m, d, hh, mm, ss).
#[cfg_attr(windows, allow(dead_code))]
pub fn civil_from_epoch(t: i64) -> (i64, i64, i64, i64, i64, i64) {
    let days = t.div_euclid(86400);
    let secs = t.rem_euclid(86400);
    let z = days + 719468;
    let era = if z >= 0 { z } else { z - 146096 } / 146097;
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = if m <= 2 { y + 1 } else { y };
    (y, m, d, secs / 3600, (secs % 3600) / 60, secs % 60)
}

/// "2026-12-05T04:49:59.829870+00:00" -> epoch seconds (fraction truncated). 0 if unknown.
pub fn iso_to_epoch(s: &str) -> i64 {
    parse_iso(s.trim()).unwrap_or(0).max(0)
}

fn parse_iso(s: &str) -> Option<i64> {
    let b = s.as_bytes();
    let num = |from: usize, len: usize| -> Option<i64> {
        let part = s.get(from..from + len)?;
        if !part.bytes().all(|c| c.is_ascii_digit()) {
            return None;
        }
        part.parse::<i64>().ok()
    };
    if b.len() < 10 || b[4] != b'-' || b[7] != b'-' {
        return None;
    }
    let (y, mo, d) = (num(0, 4)?, num(5, 2)?, num(8, 2)?);
    if !(1..=12).contains(&mo) || !(1..=31).contains(&d) {
        return None;
    }
    let (mut h, mut mi, mut se) = (0, 0, 0);
    let mut i = 10;
    if b.len() > 10 {
        if b[10] != b'T' && b[10] != b't' && b[10] != b' ' {
            return None;
        }
        if b.len() < 16 || b[13] != b':' {
            return None;
        }
        h = num(11, 2)?;
        mi = num(14, 2)?;
        i = 16;
        if b.len() >= 19 && b[16] == b':' {
            se = num(17, 2)?;
            i = 19;
        }
        if i < b.len() && (b[i] == b'.' || b[i] == b',') {
            i += 1;
            while i < b.len() && b[i].is_ascii_digit() {
                i += 1;
            }
        }
    }
    if h > 23 || mi > 59 || se > 60 {
        return None;
    }
    let mut offset = 0i64;
    if i < b.len() {
        match b[i] {
            b'Z' | b'z' => {
                if i + 1 != b.len() {
                    return None;
                }
            }
            b'+' | b'-' => {
                let sign = if b[i] == b'+' { 1 } else { -1 };
                let rest = &s[i + 1..];
                let (oh, om) = if rest.len() == 5 && rest.as_bytes()[2] == b':' {
                    (num(i + 1, 2)?, num(i + 4, 2)?)
                } else if rest.len() == 4 {
                    (num(i + 1, 2)?, num(i + 3, 2)?)
                } else if rest.len() == 2 {
                    (num(i + 1, 2)?, 0)
                } else {
                    return None;
                };
                offset = sign * (oh * 3600 + om * 60);
            }
            _ => return None,
        }
    }
    Some(days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - offset)
}

/// Accept int/float epoch seconds (or ms), digit strings or ISO strings. 0 if unknown.
pub fn to_epoch(v: &Value) -> i64 {
    match v {
        Value::Number(n) => {
            let mut t = if let Some(i) = n.as_i64() {
                i
            } else {
                n.as_f64().map(|f| f as i64).unwrap_or(0)
            };
            if t > 10_000_000_000 {
                t /= 1000;
            }
            t.max(0)
        }
        Value::String(s) => {
            if !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit()) {
                s.parse::<i64>().map(|i| to_epoch(&Value::from(i))).unwrap_or(0)
            } else {
                iso_to_epoch(s)
            }
        }
        _ => 0,
    }
}

/// String form of plan / balance fields; null/false/"" -> "".
fn py_str_or_empty(v: &Value) -> String {
    if !truthy(v) {
        return String::new();
    }
    match v {
        Value::String(s) => s.clone(),
        other => other.to_string(),
    }
}

/// C `%g` formatting (6 significant digits, trailing zeros removed).
pub fn fmt_g(x: f64) -> String {
    if x == 0.0 {
        return "0".into();
    }
    if !x.is_finite() {
        return format!("{x}");
    }
    let exp = x.abs().log10().floor() as i32;
    if !(-4..6).contains(&exp) {
        let s = format!("{:.5e}", x);
        // e.g. 1.23450e7 -> 1.2345e+07
        if let Some((m, e)) = s.split_once('e') {
            let m = m.trim_end_matches('0').trim_end_matches('.');
            let e: i32 = e.parse().unwrap_or(0);
            return format!("{m}e{}{:02}", if e < 0 { '-' } else { '+' }, e.abs());
        }
        return s;
    }
    let decimals = (5 - exp).max(0) as usize;
    let s = format!("{:.*}", decimals, x);
    if s.contains('.') {
        s.trim_end_matches('0').trim_end_matches('.').to_string()
    } else {
        s
    }
}

// ------------------------------------------------------------------ Claude

fn claude_window(js: &Value, key: &str) -> Option<Window> {
    let w = js.get(key)?;
    if !w.is_object() {
        return None;
    }
    let pct = match w.get("utilization_precise") {
        Some(v) if !v.is_null() => v,
        _ => w.get("utilization").unwrap_or(&Value::Null),
    };
    let reset = match w.get("resets_at") {
        Some(Value::String(s)) => iso_to_epoch(s),
        _ => 0,
    };
    Some(Window { pct: to_pct(pct), reset })
}

pub fn normalize_claude(js: &Value, plan: &str) -> Push {
    let mut out = Push {
        provider: "claude".into(),
        plan: clip(plan, MAX_PLAN),
        five_hour: claude_window(js, "five_hour").unwrap_or_else(Window::unknown),
        seven_day: claude_window(js, "seven_day").unwrap_or_else(Window::unknown),
        extra: Vec::new(),
        error: String::new(),
        tokens: None,
        plan_info: None,
    };
    let mut info = PlanInfo {
        extra_usage: js.get("extra_usage").and_then(|e| e.get("is_enabled")).and_then(Value::as_bool),
        ..PlanInfo::default()
    };
    if let Some(Value::Array(rows)) = js.get("seven_day_breakdown").and_then(|b| b.get("rows")) {
        for r in rows {
            let share = to_pct(r.get("percent").unwrap_or(&Value::Null));
            if let Some(name) = r.get("display_name").and_then(Value::as_str)
                && share >= 0.0 && info.sources.len() < MAX_SOURCES {
                    info.sources.push(Source { name: clip(name, MAX_LABEL), share });
                }
        }
    }
    if info != PlanInfo::default() {
        out.plan_info = Some(info);
    }
    for (key, label) in [("seven_day_opus", "7d Opus"), ("seven_day_sonnet", "7d Sonnet")] {
        if let Some(w) = claude_window(js, key) {
            out.extra.push(Extra { label: label.into(), pct: w.pct, reset: w.reset, text: None });
        }
    }
    if let Some(ex) = js.get("extra_usage").filter(|v| v.is_object())
        && truthy(ex.get("is_enabled").unwrap_or(&Value::Null)) {
            let used = ex.get("used_credits").unwrap_or(&Value::Null);
            let limit = ex.get("monthly_limit").unwrap_or(&Value::Null);
            let dp = ex.get("decimal_places").unwrap_or(&Value::Null);
            let mut text = String::new();
            if !used.is_null() && !limit.is_null() {
                let div = if dp.is_null() {
                    Some(1.0)
                } else {
                    num_of(dp).map(|d| 10f64.powi(d.trunc() as i32))
                };
                text = match (num_of(used), num_of(limit), div) {
                    (Some(u), Some(l), Some(dv)) => format!("{}/{}", fmt_g(u / dv), fmt_g(l / dv)),
                    _ => format!("{}/{}", py_str_or_empty(used), py_str_or_empty(limit)),
                };
            }
            out.extra.push(Extra {
                label: "Extra usage".into(),
                pct: to_pct(ex.get("utilization").unwrap_or(&Value::Null)),
                reset: 0,
                text: if text.is_empty() { None } else { Some(clip(&text, MAX_TEXT)) },
            });
        }
    out.extra.truncate(MAX_EXTRA);
    if out.five_hour.pct < 0.0 && out.seven_day.pct < 0.0 {
        out.error = "no usage data in response".into();
    }
    out
}

/// Add the subscription fields of `/api/oauth/profile`. Only `organization` is read (no name/email).
/// Mirrors `plan_tier` in `src/net/quota.cpp`.
pub fn apply_claude_profile(info: &mut PlanInfo, profile: &Value) {
    let Some(org) = profile.get("organization").filter(|v| v.is_object()) else { return };
    let text = |k: &str| org.get(k).and_then(Value::as_str).filter(|s| !s.is_empty());
    if let Some(kind) = text("organization_type") {
        let kind = kind.strip_prefix("claude_").unwrap_or(kind);
        let limit = text("rate_limit_tier").unwrap_or("");
        let mult = match kind {
            "max" if limit.contains("max_20x") => " 20x",
            "max" if limit.contains("max_5x") => " 5x",
            _ => "",
        };
        let mut tier = format!("{kind}{mult}");
        if let Some(first) = tier.get_mut(0..1) {
            first.make_ascii_uppercase();
        }
        info.tier = Some(clip(&tier, MAX_PLAN));
    }
    info.status = text("subscription_status").map(|s| clip(s, MAX_PLAN));
    info.billing = text("billing_type").map(|s| clip(s, MAX_BILLING));
    info.since = text("subscription_created_at").map(iso_to_epoch).filter(|t| *t > 0);
    if let Some(b) = org.get("has_extra_usage_enabled").and_then(Value::as_bool) {
        info.extra_usage = Some(b);
    }
}

/// `/backend-api/wham/profiles/me` -> daily token totals. Only `stats`/`metadata` are read.
pub fn normalize_tokens(js: &Value) -> Option<Tokens> {
    let stats = js.get("stats").filter(|v| v.is_object())?;
    let int = |k: &str| stats.get(k).and_then(Value::as_u64).unwrap_or(0);
    let day_of = |v: Option<&Value>| v.and_then(Value::as_str).map(|s| iso_to_epoch(s) / 86400).unwrap_or(0);
    let buckets: Vec<(i64, u64)> = stats
        .get("daily_usage_buckets")
        .and_then(Value::as_array)
        .map(|a| a.iter().map(|d| (day_of(d.get("start_date")), d.get("tokens").and_then(Value::as_u64).unwrap_or(0))).collect())
        .unwrap_or_default();
    let as_of = day_of(js.get("metadata").and_then(|m| m.get("stats_as_of")));
    let last = buckets.iter().map(|b| b.0).fold(as_of, i64::max);
    let mut daily = Vec::new();
    if last > 0 {
        daily = vec![0; USAGE_DAYS as usize];
        for (day, tokens) in buckets {
            if day > 0 && day <= last && last - day < USAGE_DAYS {
                daily[(USAGE_DAYS - 1 - (last - day)) as usize] = tokens;
            }
        }
    }
    Some(Tokens { end: last * 86400, lifetime: int("lifetime_tokens"), peak: int("peak_daily_tokens"), streak: int("current_streak_days"), daily })
}

// ------------------------------------------------------------------ Codex

fn codex_window(w: Option<&Value>, now: i64) -> Option<Window> {
    let w = w?;
    if !w.is_object() {
        return None;
    }
    let mut reset = to_epoch(w.get("reset_at").unwrap_or(&Value::Null));
    if reset == 0
        && let Some(Value::Number(n)) = w.get("reset_after_seconds")
            && let Some(f) = n.as_f64() {
                reset = now + f as i64;
            }
    Some(Window { pct: to_pct(w.get("used_percent").unwrap_or(&Value::Null)), reset })
}

pub fn normalize_codex(js: &Value, now: i64) -> Push {
    let null = Value::Null;
    let rl = js.get("rate_limit").filter(|v| v.is_object()).unwrap_or(&null);
    let mut out = Push {
        provider: "codex".into(),
        plan: clip(&py_str_or_empty(js.get("plan_type").unwrap_or(&null)), MAX_PLAN),
        five_hour: codex_window(rl.get("primary_window"), now).unwrap_or_else(Window::unknown),
        seven_day: codex_window(rl.get("secondary_window"), now).unwrap_or_else(Window::unknown),
        extra: Vec::new(),
        error: String::new(),
        tokens: None,
        plan_info: None,
    };
    if let Some(cr) = js.get("credits").filter(|v| v.is_object() && truthy(v)) {
        let text = if truthy(cr.get("unlimited").unwrap_or(&null)) {
            "unlimited".to_string()
        } else {
            match cr.get("balance") {
                None | Some(Value::Null) => "0".to_string(),
                Some(Value::String(s)) if s.is_empty() => "0".to_string(),
                Some(Value::String(s)) => s.clone(),
                Some(other) => other.to_string(),
            }
        };
        out.extra.push(Extra {
            label: "Credits".into(),
            pct: -1.0,
            reset: 0,
            text: Some(clip(&text, MAX_TEXT)),
        });
    }
    if let Some(crl) = js.get("code_review_rate_limit").filter(|v| v.is_object())
        && let Some(w) = codex_window(crl.get("primary_window"), now) {
            out.extra.push(Extra { label: "Code review".into(), pct: w.pct, reset: w.reset, text: None });
        }
    if let Some(Value::Array(items)) = js.get("additional_rate_limits") {
        for item in items {
            if !item.is_object() {
                continue;
            }
            let pw = item.get("rate_limit").filter(|v| v.is_object()).and_then(|r| r.get("primary_window"));
            let Some(w) = codex_window(pw, now) else { continue };
            let mut label = py_str_or_empty(item.get("limit_name").unwrap_or(&null));
            if label.is_empty() {
                label = py_str_or_empty(item.get("metered_feature").unwrap_or(&null));
            }
            if label.is_empty() {
                label = "Other".into();
            }
            out.extra.push(Extra { label: clip(&label, MAX_LABEL), pct: w.pct, reset: w.reset, text: None });
        }
    }
    out.extra.truncate(MAX_EXTRA);
    if out.five_hour.pct < 0.0 && out.seven_day.pct < 0.0 {
        out.error = "no usage data in response".into();
    }
    out
}

// ------------------------------------------------------------------ tests
#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn fixture(name: &str) -> Value {
        let p = format!("{}/tests/fixtures/{}", env!("CARGO_MANIFEST_DIR"), name);
        serde_json::from_str(&std::fs::read_to_string(p).unwrap()).unwrap()
    }

    #[test]
    fn iso_six_digit_fraction() {
        assert_eq!(iso_to_epoch("2026-12-05T04:49:59.829870+00:00"), 1796446199);
        assert_eq!(iso_to_epoch("2026-12-05T04:49:59.8+00:00"), 1796446199);
        assert_eq!(iso_to_epoch("2026-12-05T04:49:59Z"), 1796446199);
        assert_eq!(iso_to_epoch("2026-12-05T11:49:59.123456789+07:00"), 1796446199);
        assert_eq!(iso_to_epoch("2026-12-05T04:49:59"), 1796446199);
        assert_eq!(iso_to_epoch("garbage"), 0);
        assert_eq!(iso_to_epoch(""), 0);
        assert_eq!(civil_from_epoch(1796446199), (2026, 12, 5, 4, 49, 59));
    }

    #[test]
    fn epoch_variants() {
        assert_eq!(to_epoch(&json!(1796446375)), 1796446375);
        assert_eq!(to_epoch(&json!(1796446375123i64)), 1796446375);
        assert_eq!(to_epoch(&json!("1796446375")), 1796446375);
        assert_eq!(to_epoch(&json!(null)), 0);
        assert_eq!(to_epoch(&json!(true)), 0);
    }

    #[test]
    fn pct_rules() {
        assert_eq!(to_pct(&json!(20.44)), 20.4);
        assert_eq!(to_pct(&json!(150)), 100.0);
        assert_eq!(to_pct(&json!(-3)), 0.0);
        assert_eq!(to_pct(&json!("12")), 12.0);
        assert_eq!(to_pct(&json!("bad")), -1.0);
        assert_eq!(to_pct(&json!(null)), -1.0);
        assert_eq!(to_pct(&json!(true)), -1.0);
    }

    #[test]
    fn claude_pro_null_opus_sonnet() {
        let p = normalize_claude(&fixture("claude_pro.json"), "pro");
        let got = serde_json::to_string(&p).unwrap();
        assert_eq!(
            got,
            r#"{"provider":"claude","plan":"pro","five_hour":{"pct":20.4,"reset":1796446199},"seven_day":{"pct":22.6,"reset":1796849999},"extra":[],"error":"","plan_info":{"extra_usage":false}}"#
        );
    }

    #[test]
    fn claude_max_with_extras() {
        let p = normalize_claude(&fixture("claude_max.json"), "max");
        assert_eq!(p.five_hour, Window { pct: 37.0, reset: 1796464800 });
        assert_eq!(p.seven_day.pct, 12.0);
        assert_eq!(p.extra.len(), 3);
        assert_eq!(p.extra[0], Extra { label: "7d Opus".into(), pct: 0.0, reset: 0, text: None });
        assert_eq!(p.extra[1].label, "7d Sonnet");
        assert_eq!(p.extra[1].pct, 5.0);
        assert_eq!(p.extra[1].reset, 1796849999);
        assert_eq!(p.extra[2].label, "Extra usage");
        assert_eq!(p.extra[2].pct, 24.7);
        assert_eq!(p.extra[2].text.as_deref(), Some("12.34/50"));
        assert_eq!(p.error, "");
    }

    #[test]
    fn claude_garbage_does_not_panic() {
        for v in [json!(null), json!([]), json!({"five_hour": "x", "seven_day": 5}), json!({"extra_usage": {"is_enabled": true}})] {
            let p = normalize_claude(&v, "");
            assert_eq!(p.error, "no usage data in response");
            assert_eq!(p.five_hour, Window::unknown());
        }
    }

    #[test]
    fn codex_with_credits() {
        let p = normalize_codex(&fixture("codex_plus.json"), 1_796_440_550);
        let got = serde_json::to_string(&p).unwrap();
        assert_eq!(
            got,
            r#"{"provider":"codex","plan":"plus","five_hour":{"pct":29.0,"reset":1796446375},"seven_day":{"pct":10.0,"reset":1796888387},"extra":[{"label":"Credits","pct":-1.0,"reset":0,"text":"0"}],"error":""}"#
        );
        assert!(!got.contains('@'), "email must never be forwarded");
    }

    #[test]
    fn codex_unlimited_reset_after_and_extras() {
        let js = json!({
            "plan_type": "pro",
            "rate_limit": {"primary_window": {"used_percent": "bad", "reset_after_seconds": 60},
                           "secondary_window": {"used_percent": 41, "reset_at": 1796888387}},
            "credits": {"unlimited": true, "balance": "12"},
            "code_review_rate_limit": {"primary_window": {"used_percent": 3, "reset_at": 1796888387}},
            "additional_rate_limits": [
                {"limit_name": "A very long limit name here", "rate_limit": {"primary_window": {"used_percent": 7}}},
                {"metered_feature": "x"},
                "junk"
            ]
        });
        let p = normalize_codex(&js, 1000);
        assert_eq!(p.five_hour, Window { pct: -1.0, reset: 1060 });
        assert_eq!(p.seven_day, Window { pct: 41.0, reset: 1796888387 });
        assert_eq!(p.extra[0].text.as_deref(), Some("unlimited"));
        assert_eq!(p.extra[1].label, "Code review");
        assert_eq!(p.extra[2].label, "A very long li~");
        assert_eq!(p.extra.len(), 3);
        assert_eq!(p.error, "");
    }

    #[test]
    fn codex_daily_tokens() {
        let js = json!({"stats": {"lifetime_tokens": 2554760129u64, "current_streak_days": 4, "daily_usage_buckets": [
            {"start_date": "2026-01-01", "tokens": 99}, {"start_date": "2026-12-02", "tokens": 5}, {"start_date": "2026-12-04", "tokens": 8}]},
            "metadata": {"stats_as_of": "2026-12-04"}, "profile": {"display_name": "someone"}});
        let t = normalize_tokens(&js).unwrap();
        assert_eq!(t.end, iso_to_epoch("2026-12-04"));
        assert_eq!((t.lifetime, t.streak, t.daily.len()), (2554760129, 4, 30));
        assert_eq!((t.daily[29], t.daily[27], t.daily.iter().sum::<u64>()), (8, 5, 13));
        assert!(normalize_tokens(&json!({})).is_none());
    }

    #[test]
    fn claude_plan_info() {
        let mut p = normalize_claude(&json!({"seven_day_breakdown": {"rows": [{"display_name": "Claude Code", "percent": 100}]}}), "max");
        let info = p.plan_info.as_mut().unwrap();
        apply_claude_profile(info, &json!({"account": {"email": "a@b"}, "organization": {"organization_type": "claude_max",
            "rate_limit_tier": "default_claude_max_5x", "subscription_status": "active", "has_extra_usage_enabled": true,
            "subscription_created_at": "2026-10-29T01:32:26.296608Z"}}));
        assert_eq!(info.tier.as_deref(), Some("Max 5x"));
        assert_eq!(info.extra_usage, Some(true));
        assert_eq!(info.sources, [Source { name: "Claude Code".into(), share: 100.0 }]);
        assert!(info.since.unwrap() > 0);
        assert!(!serde_json::to_string(&p).unwrap().contains('@'));
    }

    #[test]
    fn codex_empty() {
        let p = normalize_codex(&json!({}), 0);
        assert_eq!(p.plan, "");
        assert!(p.extra.is_empty());
        assert_eq!(p.error, "no usage data in response");
    }

    #[test]
    fn error_push_shape() {
        let e = ErrorPush { provider: "claude".into(), error: clip("token expired: open Claude Code", MAX_ERROR) };
        assert_eq!(serde_json::to_string(&e).unwrap(), r#"{"provider":"claude","error":"token expired: open Claude Code"}"#);
    }

    #[test]
    fn g_format() {
        assert_eq!(fmt_g(12.34), "12.34");
        assert_eq!(fmt_g(50.0), "50");
        assert_eq!(fmt_g(0.5), "0.5");
        assert_eq!(fmt_g(1234567.0), "1.23457e+06");
        assert_eq!(clip("abcdef", 4), "abc~");
    }
}
