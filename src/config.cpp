// Device configuration persistence (W1). Interface: src/config.h. JSON schema: CONTRACT §8.
#include "config.h"
#include "app_state.h"
#include "net/auth.h"
#include <Preferences.h>
#include <utility>

static AppConfig g_config;
static const char* NVS_NS  = "aiq";
static const char* NVS_KEY = "cfg";
static const char* MASK    = "********";

const AppConfig& config_get() { return g_config; }

bool config_is_night() {
  const DisplayCfg& d = g_config.display;
  if (!d.auto_dim || !g_state.sys.time_synced || d.night_start == d.night_end) return false;
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  const int h = lt.tm_hour;
  return d.night_start > d.night_end ? (h >= d.night_start || h < d.night_end)
                                     : (h >= d.night_start && h < d.night_end);
}

// ---------------- serialize ----------------

static void put_secret(JsonObject o, const char* key, const String& v, bool mask) {
  if (mask) o[key] = v.length() ? MASK : "";
  else      o[key] = v;
}

static void provider_to_json(JsonObject o, const AccountCfg& p, bool codex, bool mask) {
  o["id"] = p.id;
  o["provider"] = provider_name(p.provider);
  o["label"] = p.label;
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
  JsonArray accounts = r["accounts"].to<JsonArray>();
  for (int i=0;i<c.account_n;++i)
    provider_to_json(accounts.add<JsonObject>(),c.accounts[i],c.accounts[i].provider==PROV_CODEX,mask);
  // Compatibility for the Phase 1 WebUI. Persist only the canonical array.
  if (mask) for (int p=0;p<PROV_COUNT;++p) {
    int slot=account_first((Provider)p);
    if(slot>=0) provider_to_json(r[provider_name((Provider)p)].to<JsonObject>(),c.accounts[slot],p==PROV_CODEX,mask);
  }
  JsonObject d = r["display"].to<JsonObject>();
  d["brightness"] = c.display.brightness;
  d["auto_dim"] = c.display.auto_dim;
  d["night_brightness"] = c.display.night_brightness;
  d["night_start"] = c.display.night_start;
  d["night_end"] = c.display.night_end;
  d["rotate_screens"] = c.display.rotate_screens;
  d["rotate_sec"] = c.display.rotate_sec;
  d["theme"] = c.display.theme;
  d["lang"] = c.display.vi ? "vi" : "en";
  d["flip"] = c.display.flip;
  d["acc_slide"] = c.display.acc_slide;
  d["acc_slide_sec"] = c.display.acc_slide_sec;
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

static void merge_provider(JsonVariantConst in, AccountCfg& p) {
  if (!in.is<JsonObjectConst>()) return;
  get_bool(in["enabled"], p.enabled);
  if (in["mode"].is<const char*>()) {
    const char* mode = in["mode"];
    if (!strcmp(mode, "device")) p.mode = MODE_DEVICE;
    else if (!strcmp(mode, "direct")) p.mode = MODE_DIRECT;
    else if (!strcmp(mode, "push")) p.mode = MODE_PUSH;
  }
  if (in["direct"].is<bool>() && !in["mode"].is<const char*>()) p.mode = in["direct"].as<bool>() ? MODE_DIRECT : MODE_PUSH;
  get_secret(in["token"], p.token, 8192);
  get_str(in["account_id"], p.account_id, 128);
  get_num(in["interval_min"], p.interval_min, 1, 1440);
}

static bool valid_id(const char* id) {
  if(!id || !*id || strlen(id)>=ACC_ID_LEN) return false;
  for(;*id;++id) if(!((*id>='a'&&*id<='z')||(*id>='0'&&*id<='9')||*id=='_'||*id=='-')) return false;
  return true;
}

bool config_merge_json(JsonVariantConst in, String* error) {
  auto reject = [&](const char* msg) { if(error) *error=msg; return false; };
  if (!in.is<JsonObjectConst>()) return reject("expected JSON object");
  StateGuard g;
  AppConfig& c = g_config;
  String old_ssid = c.wifi_ssid, old_pass = c.wifi_pass;
  if(!in["accounts"].isUnbound()) {
    if(!in["accounts"].is<JsonArrayConst>() || in["accounts"].size()>MAX_ACCOUNTS) return reject("too many accounts");
    AccountCfg desired[MAX_ACCOUNTS];
    int n=0;
    for(JsonVariantConst entry : in["accounts"].as<JsonArrayConst>()) {
      if(!entry.is<JsonObjectConst>()) return reject("invalid account");
      const char* id=entry["id"].as<const char*>();
      if(!entry["id"].isUnbound() && (!valid_id(id) || entry["id"].as<JsonString>().size()!=strlen(id))) return reject("invalid account id");
      int old=id?account_find(id):-1;
      AccountCfg& a=desired[n];
      if(old>=0) a=c.accounts[old];
      const char* prov=entry["provider"].as<const char*>();
      if(!entry["provider"].isUnbound() && !prov) return reject("invalid provider");
      if(prov && (entry["provider"].as<JsonString>().size()!=strlen(prov) || (strcmp(prov,"claude") && strcmp(prov,"codex")))) return reject("invalid provider");
      if(old<0 && !prov) return reject("provider required");
      if(prov) {
        Provider p=!strcmp(prov,"claude")?PROV_CLAUDE:PROV_CODEX;
        if(old>=0 && p!=a.provider) return reject("cannot change provider");
        a.provider=p;
      }
      if(id) strlcpy(a.id,id,sizeof(a.id));
      else {
        // Reserve every explicit id (including later entries) and all currently live ids.
        for(unsigned k=1;;++k) {
          snprintf(a.id,sizeof(a.id),"%c%u",a.provider==PROV_CLAUDE?'c':'x',k);
          bool used=account_find(a.id)>=0;
          for(int j=0;j<n;++j) used |= !strcmp(a.id,desired[j].id);
          for(JsonVariantConst e:in["accounts"].as<JsonArrayConst>()) {
            const char* eid=e["id"].as<const char*>(); if(eid) used |= !strcmp(eid,a.id);
          }
          if(!used) break;
        }
      }
      for(int j=0;j<n;++j) if(!strcmp(a.id,desired[j].id)) return reject("duplicate account id");
      if(!entry["label"].isUnbound()) {
        const char* label=entry["label"].as<const char*>();
        if(!label || strlen(label)>=ACC_LABEL_LEN || entry["label"].as<JsonString>().size()!=strlen(label)) return reject("invalid label");
        for(const char* t=label;*t;++t) if((uint8_t)*t<32 || (uint8_t)*t>126) return reject("label must be printable ASCII");
        strlcpy(a.label,label,sizeof(a.label));
      }
      merge_provider(entry,a);
      ++n;
    }
    bool list_changed=n!=c.account_n;
    for(int i=0;i<n;++i) {
      if(strcmp(desired[i].id,c.accounts[i].id)||strcmp(desired[i].label,c.accounts[i].label)) list_changed=true;
    }
    // Erase missing accounts first so replacing all six slots never needs a seventh.
    for(int i=c.account_n-1;i>=0;--i) {
      bool keep=false;
      for(int j=0;j<n;++j) keep |= !strcmp(c.accounts[i].id,desired[j].id);
      if(keep) continue;
      auth_logout(i);
      for(int j=i;j+1<c.account_n;++j) {
        std::swap(c.accounts[j],c.accounts[j+1]);
        std::swap(g_state.acc[j],g_state.acc[j+1]);
        auth_swap_slots(j,j+1);
      }
      --c.account_n;
      c.accounts[c.account_n]=AccountCfg();
    }
    // Move retained slots into the desired order, preserving quota/detail and credentials.
    for(int i=0;i<n;++i) {
      int old=account_find(desired[i].id);
      if(old<0) {
        old=c.account_n++;
        c.accounts[old]=AccountCfg();
        strlcpy(c.accounts[old].id,desired[i].id,ACC_ID_LEN);
        c.accounts[old].provider=desired[i].provider;
        g_state.acc[old]=AccountState();
        auth_new_slot(old);
      }
      if(old!=i) {
        std::swap(c.accounts[old],c.accounts[i]);
        std::swap(g_state.acc[old],g_state.acc[i]);
        auth_swap_slots(old,i);
      }
    }
    for(int i=n;i<c.account_n;++i) { auth_logout(i); c.accounts[i]=AccountCfg(); }
    c.account_n=n;
    for(int i=0;i<n;++i) c.accounts[i]=std::move(desired[i]);
    if(list_changed) ++g_state.rev_accounts;
  } else {
    for(int p=0;p<PROV_COUNT;++p) {
      int slot=account_first((Provider)p);
      if(slot>=0) merge_provider(in[provider_name((Provider)p)],c.accounts[slot]);
    }
  }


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
    if (d["lang"].is<const char*>()) c.display.vi = strcmp(d["lang"].as<const char*>(), "en") != 0;
    get_bool(d["flip"], c.display.flip);
    get_bool(d["acc_slide"], c.display.acc_slide);
    get_num(d["acc_slide_sec"], c.display.acc_slide_sec, 3, 60);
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
  if (len > 0 && len < 65536) {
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
  // A config saved by a build with more slots keeps its first accounts instead of being rejected.
  JsonArray stored = doc["accounts"].as<JsonArray>();
  while (stored.size() > MAX_ACCOUNTS) stored.remove(stored.size() - 1);
  config_merge_json(doc.as<JsonVariantConst>());
}

bool config_save() {
  StateGuard guard; // serialize/persist the same config revision as an atomic local operation
  String s;
  {
    JsonDocument doc;
    config_to_json(doc, false);
    if(doc.overflowed()) return false;
    size_t expected=measureJson(doc);
    if(serializeJson(doc, s)!=expected || s.length()!=expected) return false;
  }
  Preferences p;
  if (!p.begin(NVS_NS, false)) return false;
  size_t n = p.putBytes(NVS_KEY, s.c_str(), s.length());
  p.end();
  if (n != s.length()) log_e("config save failed");
  return n == s.length();
}

void config_factory_reset() {
  StateGuard guard;
  auth_factory_reset();
  Preferences p;
  if (p.begin(NVS_NS, false)) {
    p.clear();
    p.end();
  }
  StateGuard g;
  g_config = AppConfig();
  g_state.rev_config++;
  g_state.rev_accounts++;
}

void config_device_mode(int slot) {
  g_config.accounts[slot].mode=MODE_DEVICE;
  ++g_state.rev_config;
}
