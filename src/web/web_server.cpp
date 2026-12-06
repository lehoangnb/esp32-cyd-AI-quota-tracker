// HTTP server (W1). ESPAsyncWebServer callbacks run on the AsyncTCP task (core 0): they only touch
// AppState/config under state_lock() and never block; long work is delegated via request flags.
#include "web_server.h"
#include "ota.h"
#include "web_auth.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include "app_state.h"
#include "config.h"
#include "net/net.h"
#include "net/wifi_mgr.h"
#include "net/auth.h"

#if __has_include("web_assets.h")
#include "web_assets.h"
#define HAVE_WEB_ASSETS 1
#else
#define HAVE_WEB_ASSETS 0
#endif

static AsyncWebServer s_server(80);
static const size_t MAX_BODY = 57344;

// ---------------- helpers ----------------

static void send_json(AsyncWebServerRequest* req, int code, const JsonDocument& doc) {
  if(doc.overflowed() || ESP.getMaxAllocHeap() < measureJson(doc) + 4096) { req->send(503,"application/json","{\"error\":\"out of memory\"}"); return; }
  AsyncResponseStream* res = req->beginResponseStream("application/json", measureJson(doc));
  res->setCode(code);
  res->addHeader("Cache-Control", "no-store");
  serializeJson(doc, *res);
  req->send(res);
}

static void send_ok(AsyncWebServerRequest* req) {
  req->send(200, "application/json", "{\"ok\":true}");
}

static void send_err(AsyncWebServerRequest* req, int code, const char* msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  send_json(req, code, d);
}

// X-API-Key check for the bridge push (only when config api_key is set). Sends 401 and returns false on mismatch.
static bool check_key(AsyncWebServerRequest* req) {
  String key;
  {
    StateGuard g;
    key = config_get().api_key;
  }
  if (key.isEmpty()) return true;
  if (req->hasHeader("X-API-Key") && req->header("X-API-Key") == key) return true;
  send_err(req, 401, "invalid api key");
  return false;
}

// Accumulate a (possibly chunked) request body into request->_tempObject (freed by the library).
static void on_body(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
  if (total == 0 || total > MAX_BODY) return;
  if (index == 0) {
    if (req->_tempObject) free(req->_tempObject);
    req->_tempObject = calloc(1, total + 1);
  }
  if (req->_tempObject && index + len <= total) memcpy((uint8_t*)req->_tempObject + index, data, len);
}

// Parse accumulated body. Sends 400/413 and returns false on failure.
static bool parse_body(AsyncWebServerRequest* req, JsonDocument& doc) {
  if (!req->_tempObject) {
    send_err(req, req->contentLength() > MAX_BODY ? 413 : 400, "missing or too large body");
    return false;
  }
  DeserializationError e = deserializeJson(doc, (char*)req->_tempObject);
  if (e || !doc.is<JsonObject>()) {
    send_err(req, 400, e ? e.c_str() : "expected JSON object");
    return false;
  }
  return true;
}

static float r1(float v) { return roundf(v * 10.f) / 10.f; }

static void put_num1(JsonObject o, const char* k, float v) {   // NaN -> null, else 1 decimal
  if (isnan(v)) o[k] = nullptr;
  else o[k] = r1(v);
}

static void quota_to_json(JsonObject o, const QuotaData& q, const AccountCfg& c, int slot) {
  o["id"] = c.id;
  o["provider"] = provider_name(c.provider);
  o["label"] = c.label;
  o["enabled"] = c.enabled;
  o["mode"] = prov_mode_name(c.mode);
  o["interval_min"] = c.interval_min;
  AuthState as = g_state.acc[slot].auth.state;
  o["auth"] = as == AUTH_S_REFRESHING ? "ok" : auth_state_name(as);
  o["ok"] = q.ok;
  o["updated"] = q.updated;
  o["error"] = q.error;
  o["plan"] = q.plan;
  JsonObject f = o["five_hour"].to<JsonObject>();
  f["pct"] = q.five_hour.pct < 0 ? -1.f : r1(q.five_hour.pct);
  f["reset"] = q.five_hour.reset;
  JsonObject s = o["seven_day"].to<JsonObject>();
  s["pct"] = q.seven_day.pct < 0 ? -1.f : r1(q.seven_day.pct);
  s["reset"] = q.seven_day.reset;
  JsonArray ex = o["extra"].to<JsonArray>();
  for (uint8_t i = 0; i < q.extra_n && i < QUOTA_EXTRA_N; i++) {
    const QuotaExtra& e = q.extra[i];
    JsonObject x = ex.add<JsonObject>();
    x["label"] = e.label;
    x["pct"] = e.pct < 0 ? -1.f : r1(e.pct);
    x["reset"] = e.reset;
    if (e.text[0]) x["text"] = e.text;
  }
}

// ---------------- handlers ----------------

static void h_status(AsyncWebServerRequest* req) {
  StateGuard guard; // serialize borrowed state strings before releasing the snapshot lock
  JsonDocument d;
  {
    StateGuard g;
    const AppConfig& c = config_get();
    const SysInfo& si = g_state.sys;
    JsonObject dev = d["device"].to<JsonObject>();
    dev["name"] = c.device_name;
    dev["fw"] = FW_VERSION;
    dev["ip"] = si.ip;
    dev["rssi"] = si.rssi;
    dev["uptime"] = (uint32_t)(millis() / 1000);
    dev["heap"] = ESP.getFreeHeap();
    dev["time"] = net_now();
    dev["ap_mode"] = si.ap_mode;
    dev["ssid"] = si.wifi_connected ? si.ssid : si.ap_ssid;

    const WeatherData& w = g_state.weather;
    JsonObject wo = d["weather"].to<JsonObject>();
    wo["ok"] = w.ok;
    wo["updated"] = w.updated;
    wo["error"] = w.error;
    wo["city"] = c.city;
    wo["units"] = c.imperial ? "imperial" : "metric";
    put_num1(wo, "temp", w.temp);
    put_num1(wo, "feels", w.feels);
    wo["hum"] = w.hum;
    wo["code"] = w.code;
    wo["is_day"] = w.is_day;
    put_num1(wo, "wind", w.wind);
    wo["wind_dir"] = w.wind_dir;
    if (isnan(w.pressure)) wo["pressure"] = nullptr; else wo["pressure"] = lroundf(w.pressure);
    put_num1(wo, "uv", w.uv);
    JsonArray ha = wo["hourly"].to<JsonArray>();
    for (uint8_t i = 0; i < w.hourly_n && i < WX_HOURLY_N; i++) {
      JsonObject h = ha.add<JsonObject>();
      h["t"] = w.hourly[i].t;
      put_num1(h, "temp", w.hourly[i].temp);
      h["pop"] = w.hourly[i].pop;
      h["code"] = w.hourly[i].code;
    }
    JsonArray da = wo["daily"].to<JsonArray>();
    for (uint8_t i = 0; i < w.daily_n && i < WX_DAILY_N; i++) {
      const WxDaily& dd = w.daily[i];
      JsonObject o = da.add<JsonObject>();
      o["t"] = dd.t;
      o["code"] = dd.code;
      put_num1(o, "tmax", dd.tmax);
      put_num1(o, "tmin", dd.tmin);
      o["pop"] = dd.pop;
      o["sunrise"] = dd.sunrise;
      o["sunset"] = dd.sunset;
    }
    JsonObject al = d["alerts"].to<JsonObject>();
    al["warn_pct"] = c.warn_pct;
    al["crit_pct"] = c.crit_pct;
    // ArduinoJson 7 grows its document on demand; all arrays are bounded (six accounts).
    JsonArray accounts=d["accounts"].to<JsonArray>();
    for(int i=0;i<c.account_n;++i) {
      JsonObject o=accounts.add<JsonObject>();
      quota_to_json(o,g_state.acc[i].quota,c.accounts[i],i);
      if(account_first(c.accounts[i].provider)==i) d[provider_name(c.accounts[i].provider)].set(o);
    }
  }
  send_json(req, 200, d);
}

static void h_detail(AsyncWebServerRequest* req) {
  JsonDocument d;
  {
    StateGuard g;
    int slot;
    if(req->hasParam("account")) slot=account_find(req->getParam("account")->value().c_str());
    else {
      String prov=req->hasParam("provider")?req->getParam("provider")->value():"claude";
      if(prov!="claude" && prov!="codex") { send_err(req,400,"provider must be claude|codex"); return; }
      slot=account_first(prov=="claude"?PROV_CLAUDE:PROV_CODEX);
    }
    if(slot<0) { send_err(req,404,"unknown account"); return; }
    const TokenStats& t=g_state.acc[slot].tokens;
    if(!t.updated) d["tokens"]=nullptr;
    else {
      JsonObject o=d["tokens"].to<JsonObject>();
      o["updated"]=t.updated; o["end"]=t.end; o["lifetime"]=t.lifetime; o["peak"]=t.peak; o["streak"]=t.streak;
      JsonArray days=o["daily"].to<JsonArray>();
      for(uint32_t v:t.daily) days.add(v);
    }
    const PlanInfo& p=g_state.acc[slot].plan;
    if(!p.updated) d["plan"]=nullptr;
    else {
      JsonObject o=d["plan"].to<JsonObject>();
      o["updated"]=p.updated; o["since"]=p.since; o["tier"]=p.tier; o["status"]=p.status; o["billing"]=p.billing;
      if(p.extra_usage<0) o["extra_usage"]=nullptr; else o["extra_usage"]=p.extra_usage==1;
      JsonArray src=o["sources"].to<JsonArray>();
      for(uint8_t i=0;i<p.src_n && i<PLAN_SRC_N;++i) {
        JsonObject s=src.add<JsonObject>(); s["name"]=p.src[i].name; s["share"]=r1(p.src[i].share);
      }
    }
  }
  send_json(req, 200, d);
}

static void h_config_get(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  StateGuard guard;
  JsonDocument d;
  config_to_json(d, true);
  send_json(req, 200, d);
}

static void h_config_post(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  JsonDocument in;
  if (!parse_body(req, in)) return;
  StateGuard guard;
  String error;
  bool reboot = config_merge_json(in.as<JsonVariantConst>(), &error);
  if(error.length()) { send_err(req,400,error.c_str()); return; }
  bool saved = config_save();
  JsonDocument d;
  d["ok"] = saved;
  d["reboot"] = reboot;
  if (!saved) d["error"] = "nvs save failed";
  send_json(req, saved ? 200 : 500, d);
}

static void h_push(AsyncWebServerRequest* req) {
  if (!check_key(req)) return;
  JsonDocument in;
  if (!parse_body(req, in)) return;
  char err[64];
  if (!net_apply_push(in.as<JsonVariantConst>(), err, sizeof(err))) { send_err(req, !strcmp(err,"unknown account")?404:400, err); return; }
  send_ok(req);
}

static void h_refresh(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  { StateGuard g; g_state.req_refresh = true; }
  send_ok(req);
}

static void h_reboot(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  { StateGuard g; g_state.req_reboot = true; }      // main loop restarts ~1 s later so this response gets out
  send_ok(req);
}

static void h_factory(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  config_factory_reset();
  web_auth_reset();
  { StateGuard g; g_state.req_reboot = true; }
  send_ok(req);
}

static void h_scan(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  JsonDocument d;
  wifi_scan_json(d);
  send_json(req, 200, d);
}

static void h_auth_status(AsyncWebServerRequest* req) {
  if (!web_auth_require(req)) return;
  StateGuard guard;
  JsonDocument d; auth_status_json(d); send_json(req, 200, d);
}

// Resolve aliases and execute all local mutations under one lock so a concurrent config POST
// cannot replace a resolved slot. These handlers never perform HTTP.
static void h_auth_action(AsyncWebServerRequest* req) {
  if(!web_auth_require(req)) return;
  String path=req->url(), action=path.substring(path.lastIndexOf('/')+1);
  if(action=="cancel") { auth_cancel(); send_ok(req); return; }
  StateGuard g;
  int slot=-1;
  if(path.startsWith("/api/auth/claude/")) slot=account_first(PROV_CLAUDE);
  else if(path.startsWith("/api/auth/codex/")) slot=account_first(PROV_CODEX);
  else {
    if(!req->hasParam("account")) { send_err(req,400,"account required"); return; }
    slot=account_find(req->getParam("account")->value().c_str());
  }
  if(slot<0) { send_err(req,404,"unknown account"); return; }
  Provider p=config_get().accounts[slot].provider;
  if(action=="logout") { auth_logout(slot); send_ok(req); return; }
  if(action=="start" || action=="token") {
    if(g_state.login.slot>=0 && (action=="start" || g_state.login.slot!=slot)) {
      send_err(req,409,"another login is in progress"); return;
    }
  }
  if(action=="start") {
    String url;
    bool ok=p==PROV_CLAUDE?auth_start_claude(slot,url):auth_start_codex(slot);
    if(!ok) { send_err(req,500,"login start failed"); return; }
    config_device_mode(slot);
    if(!config_save()) { auth_cancel(); send_err(req,500,"config save failed"); return; }
    JsonDocument d; d["ok"]=true;
    if(p==PROV_CLAUDE) d["authorize_url"]=url;
    send_json(req,200,d); return;
  }
  if(p!=PROV_CLAUDE) { send_err(req,400,"Claude account required"); return; }
  JsonDocument d; if(!parse_body(req,d)) return;
  if(action=="finish") {
    if(!d["code"].is<const char*>() || strlen(d["code"].as<const char*>())>2200) {
      send_err(req,400,"invalid code"); return;
    }
    String error;
    if(!auth_finish_claude(slot,d["code"].as<String>(),error)) { send_err(req,400,error.c_str()); return; }
  } else if(action=="token") {
    if(!d["token"].is<const char*>() || !auth_setup_claude(slot,d["token"].as<String>())) {
      send_err(req,400,"invalid setup token or auth save failed"); return;
    }
    config_device_mode(slot);
    if(!config_save()) { send_err(req,500,"config save failed"); return; }
  } else { send_err(req,404,"not found"); return; }
  send_ok(req);
}

// ---------------- static assets / captive portal ----------------

static bool serve_asset(AsyncWebServerRequest* req) {
  String url = req->url();
  if (url == "/" || url.isEmpty()) url = "/index.html";
#if HAVE_WEB_ASSETS
  for (size_t i = 0; i < WEB_ASSETS_COUNT; i++) {
    const WebAsset& a = WEB_ASSETS[i];
    if (url != a.path) continue;
    AsyncWebServerResponse* res = req->beginResponse(200, a.mime, a.data, a.len);
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-cache");   // assets change with every OTA update
    req->send(res);
    return true;
  }
  return false;
#else
  if (url != "/index.html") return false;
  req->send(200, "text/html",
            "<!doctype html><html><head><meta name=viewport content='width=device-width'>"
            "<title>AIQ-Dash</title></head><body style='font-family:sans-serif;background:#0B1020;color:#eee'>"
            "<h2>AIQ-Dash</h2><p>WebUI assets were not embedded in this build.</p>"
            "<p>API: <a style='color:#4FC3F7' href='/api/status'>/api/status</a> &middot; "
            "<a style='color:#4FC3F7' href='/api/config'>/api/config</a></p></body></html>");
  return true;
#endif
}

static void h_not_found(AsyncWebServerRequest* req) {
  if (req->method() == HTTP_OPTIONS) {           // CORS preflight (headers come from DefaultHeaders)
    AsyncWebServerResponse* res = req->beginResponse(204);
    res->addHeader("Access-Control-Max-Age", "600");
    req->send(res);
    return;
  }
  const String& url = req->url();
  if (url.startsWith("/api/")) { send_err(req, 404, "not found"); return; }
  if (req->method() == HTTP_GET && serve_asset(req)) return;
  if (wifi_ap_active()) {                         // captive portal: everything else -> setup page
    req->redirect("http://" WIFI_AP_IP_STR "/");
    return;
  }
  req->send(404, "text/plain", "Not found");
}

void web_init() {
  DefaultHeaders& dh = DefaultHeaders::Instance();
  dh.addHeader("Access-Control-Allow-Origin", "*");
  dh.addHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  dh.addHeader("Access-Control-Allow-Headers", "Content-Type, X-API-Key");

  s_server.on("/api/status", HTTP_GET, h_status);
  s_server.on("/api/auth/status", HTTP_GET, h_auth_status);
  for(const char* route : {"/api/auth/start", "/api/auth/finish", "/api/auth/token", "/api/auth/logout", "/api/auth/cancel",
      "/api/auth/codex/start", "/api/auth/claude/start", "/api/auth/claude/finish", "/api/auth/claude/token",
      "/api/auth/claude/logout", "/api/auth/codex/logout"})
    s_server.on(route,HTTP_POST,h_auth_action,nullptr,on_body);
  s_server.on("/api/detail", HTTP_GET, h_detail);
  s_server.on("/api/config", HTTP_GET, h_config_get);
  s_server.on("/api/config", HTTP_POST, h_config_post, nullptr, on_body);
  s_server.on("/api/push", HTTP_POST, h_push, nullptr, on_body);
  s_server.on("/api/refresh", HTTP_POST, h_refresh);
  s_server.on("/api/reboot", HTTP_POST, h_reboot);
  s_server.on("/api/factory-reset", HTTP_POST, h_factory);
  s_server.on("/api/wifi/scan", HTTP_GET, h_scan);
  web_auth_register(s_server);
  ota_register(s_server);
  s_server.onNotFound(h_not_found);
  s_server.begin();
  log_i("web server started");
}
