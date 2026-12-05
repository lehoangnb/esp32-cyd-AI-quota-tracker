// Device configuration persistence (W1). Interface: src/config.h. JSON schema: CONTRACT §8.
#include "config.h"
#include "app_state.h"
#include "net/auth.h"
#include <Preferences.h>

static AppConfig g_config;
static const char* NVS_NS  = "aiq";
static const char* NVS_KEY = "cfg";
static const char* MASK    = "********";

const AppConfig& config_get() { return g_config; }

// ---------------- serialize ----------------

static void put_secret(JsonObject o, const char* key, const String& v, bool mask) {
  if (mask) o[key] = v.length() ? MASK : "";
  else      o[key] = v;
}

static void provider_to_json(JsonObject o, const ProviderCfg& p, bool codex, bool mask) {
  o["enabled"] = p.enabled;
  o["mode"] = prov_mode_name(p.mode);
  put_secret(o, "token", p.token, mask);
  if (codex) o["account_id"] = p.account_id;
  o["interval_min"] = p.interval_min;
}

void config_to_json(JsonDocument& doc, bool mask) {
  StateGuard g;
  const AppConfig& c = g_config;
  doc.clear();
  JsonObject r = doc.to<JsonObject>();
  r["device_name"] = c.device_name;
  JsonObject w = r["wifi"].to<JsonObject>();
  w["ssid"] = c.wifi_ssid;
  put_secret(w, "pass", c.wifi_pass, mask);
  put_secret(r, "api_key", c.api_key, mask);
  r["timezone"] = c.timezone;
  r["tz_label"] = c.tz_label;
  r["units"] = c.imperial ? "imperial" : "metric";
  JsonObject l = r["location"].to<JsonObject>();
  l["city"] = c.city;
  l["lat"] = serialized(String(c.lat, 4));
  l["lon"] = serialized(String(c.lon, 4));
  r["weather_interval_min"] = c.weather_interval_min;
  provider_to_json(r["claude"].to<JsonObject>(), c.claude, false, mask);
  provider_to_json(r["codex"].to<JsonObject>(), c.codex, true, mask);
  JsonObject d = r["display"].to<JsonObject>();
  d["brightness"] = c.display.brightness;
  d["auto_dim"] = c.display.auto_dim;
  d["night_brightness"] = c.display.night_brightness;
  d["night_start"] = c.display.night_start;
  d["night_end"] = c.display.night_end;
  d["rotate_screens"] = c.display.rotate_screens;
  d["rotate_sec"] = c.display.rotate_sec;
  d["theme"] = c.display.theme;
  d["flip"] = c.display.flip;
  JsonObject a = r["alerts"].to<JsonObject>();
  a["warn_pct"] = c.warn_pct;
  a["crit_pct"] = c.crit_pct;
  a["led"] = c.led_alerts;
}

// ---------------- merge ----------------

template <typename T>
static void get_num(JsonVariantConst v, T& out, long lo, long hi) {
  if (!v.is<float>() && !v.is<long>()) return;      // absent / wrong type -> keep
  long x = lroundf(v.as<float>());
  if (x < lo) x = lo;
  if (x > hi) x = hi;
  out = (T)x;
}

static void get_float(JsonVariantConst v, float& out, float lo, float hi) {
  if (!v.is<float>() && !v.is<long>()) return;
  float x = v.as<float>();
  if (isnan(x) || x < lo || x > hi) return;
  out = x;
}

static void get_bool(JsonVariantConst v, bool& out) {
  if (v.is<bool>()) out = v.as<bool>();
}

static void get_str(JsonVariantConst v, String& out, size_t maxlen) {
  if (!v.is<const char*>()) return;
  String s = v.as<const char*>();
  if (s.length() > maxlen) s = s.substring(0, maxlen);
  out = s;
}

// "********" = keep existing value
static void get_secret(JsonVariantConst v, String& out, size_t maxlen) {
  if (!v.is<const char*>()) return;
  if (strcmp(v.as<const char*>(), MASK) == 0) return;
  get_str(v, out, maxlen);
}

static void merge_provider(JsonVariantConst in, ProviderCfg& p) {
  if (!in.is<JsonObjectConst>()) return;
  get_bool(in["enabled"], p.enabled);
  if (in["mode"].is<const char*>()) {
    const char* mode = in["mode"];
    if (!strcmp(mode, "device")) p.mode = MODE_DEVICE;
    else if (!strcmp(mode, "direct")) p.mode = MODE_DIRECT;
    else if (!strcmp(mode, "push")) p.mode = MODE_PUSH;
  }
  get_secret(in["token"], p.token, 4096);
  get_str(in["account_id"], p.account_id, 128);
  get_num(in["interval_min"], p.interval_min, 1, 1440);
}

bool config_merge_json(JsonVariantConst in) {
  if (!in.is<JsonObjectConst>()) return false;
  StateGuard g;
  AppConfig& c = g_config;
  String old_ssid = c.wifi_ssid, old_pass = c.wifi_pass;

  get_str(in["device_name"], c.device_name, 32);
  JsonVariantConst w = in["wifi"];
  if (w.is<JsonObjectConst>()) {
    get_str(w["ssid"], c.wifi_ssid, 32);
    get_secret(w["pass"], c.wifi_pass, 64);
  }
  get_secret(in["api_key"], c.api_key, 64);
  get_str(in["timezone"], c.timezone, 64);
  get_str(in["tz_label"], c.tz_label, 64);
  if (in["units"].is<const char*>()) c.imperial = strcmp(in["units"].as<const char*>(), "imperial") == 0;
  JsonVariantConst l = in["location"];
  if (l.is<JsonObjectConst>()) {
    get_str(l["city"], c.city, 48);
    get_float(l["lat"], c.lat, -90.f, 90.f);
    get_float(l["lon"], c.lon, -180.f, 180.f);
  }
  get_num(in["weather_interval_min"], c.weather_interval_min, 5, 1440);
  merge_provider(in["claude"], c.claude);
  merge_provider(in["codex"], c.codex);
  JsonVariantConst d = in["display"];
  if (d.is<JsonObjectConst>()) {
    get_num(d["brightness"], c.display.brightness, 0, 100);
    get_bool(d["auto_dim"], c.display.auto_dim);
    get_num(d["night_brightness"], c.display.night_brightness, 0, 100);
    get_num(d["night_start"], c.display.night_start, 0, 23);
    get_num(d["night_end"], c.display.night_end, 0, 23);
    get_bool(d["rotate_screens"], c.display.rotate_screens);
    get_num(d["rotate_sec"], c.display.rotate_sec, 3, 3600);
    get_str(d["theme"], c.display.theme, 16);
    get_bool(d["flip"], c.display.flip);
  }
  JsonVariantConst a = in["alerts"];
  if (a.is<JsonObjectConst>()) {
    get_num(a["warn_pct"], c.warn_pct, 0, 100);
    get_num(a["crit_pct"], c.crit_pct, 0, 100);
    get_bool(a["led"], c.led_alerts);
  }
  if (c.device_name.isEmpty()) c.device_name = "AIQ-Dash";
  if (c.timezone.isEmpty()) c.timezone = "UTC0";

  g_state.rev_config++;
  return c.wifi_ssid != old_ssid || c.wifi_pass != old_pass;
}

// ---------------- NVS ----------------

void config_load() {
  Preferences p;
  if (!p.begin(NVS_NS, false)) {
    log_e("NVS open failed, using defaults");
    return;
  }
  // Stored as a blob (NVS string entries are limited to 4000 B; Codex JWTs are large).
  String s;
  size_t len = p.isKey(NVS_KEY) ? p.getBytesLength(NVS_KEY) : 0;
  if (len > 0 && len < 16384) {
    char* buf = (char*)malloc(len + 1);
    if (buf) {
      p.getBytes(NVS_KEY, buf, len);
      buf[len] = 0;
      s = buf;
      free(buf);
    }
  }
  p.end();
  if (s.isEmpty()) {
    log_i("no stored config, using defaults");
    StateGuard g;
    g_state.rev_config++;
    return;
  }
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, s);
  if (e) {
    log_e("stored config invalid (%s), using defaults", e.c_str());
    return;
  }
  config_merge_json(doc.as<JsonVariantConst>());
}

bool config_save() {
  String s;
  {
    JsonDocument doc;
    config_to_json(doc, false);
    serializeJson(doc, s);
  }
  Preferences p;
  if (!p.begin(NVS_NS, false)) return false;
  size_t n = p.putBytes(NVS_KEY, s.c_str(), s.length());
  p.end();
  if (n != s.length()) log_e("config save failed");
  return n == s.length();
}

void config_factory_reset() {
  auth_factory_reset();
  Preferences p;
  if (p.begin(NVS_NS, false)) {
    p.clear();
    p.end();
  }
  StateGuard g;
  g_config = AppConfig();
  g_state.rev_config++;
}
