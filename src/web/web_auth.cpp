// Handlers run on the AsyncTCP task, so the session table needs no locking; web_auth_reset() may be
// called from the UI core and therefore only raises a flag for it.
#include "web_auth.h"
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <mbedtls/md.h>
#include "app_state.h"
#include "config.h"

// Credentials travel in custom headers that CORS does not allow, so other websites cannot use them.

#define PASS_NS "aiqweb"
static const size_t PASS_MIN = 6, PASS_MAX = 64;
static const uint8_t MAX_FAILS = 5;
static const uint32_t LOCK_MS = 30000;
static const uint8_t SESSIONS = 4;
static const uint32_t IDLE_MS = 12UL * 3600 * 1000;

struct PassRec { uint8_t salt[16]; uint8_t hash[32]; };
struct Session { char token[33]; uint32_t used; };

static Session s_sess[SESSIONS];
static volatile bool s_drop = false;

// ---------------- password ----------------

static bool pass_load(PassRec& r) {
  Preferences p;
  if (!p.begin(PASS_NS, true)) return false;
  bool ok = p.getBytes("pass", &r, sizeof(r)) == sizeof(r);
  p.end();
  return ok;
}

static void pass_hash(const uint8_t* salt, const String& pw, uint8_t* out) {
  uint8_t buf[16 + PASS_MAX];
  size_t n = min<size_t>(pw.length(), PASS_MAX);
  memcpy(buf, salt, 16);
  memcpy(buf + 16, pw.c_str(), n);
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), buf, 16 + n, out);
}

static bool pass_store(const String& pw) {
  PassRec r;
  esp_fill_random(r.salt, sizeof(r.salt));
  pass_hash(r.salt, pw, r.hash);
  Preferences p;
  if (!p.begin(PASS_NS, false)) return false;
  bool ok = p.putBytes("pass", &r, sizeof(r)) == sizeof(r);
  p.end();
  return ok;
}

static bool pass_valid(const String& pw) {    // printable ASCII without spaces: safe in a header
  if (pw.length() < PASS_MIN || pw.length() > PASS_MAX) return false;
  for (size_t i = 0; i < pw.length(); i++)
    if (pw[i] < 0x21 || pw[i] > 0x7E) return false;
  return true;
}

// 0 = correct, 401 = wrong, 429 = locked after repeated failures.
static int check_password(AsyncWebServerRequest* req, const PassRec& r) {
  static uint8_t fails = 0;
  static uint32_t locked_at = 0;
  if (fails >= MAX_FAILS) {
    if (millis() - locked_at < LOCK_MS) return 429;
    fails = 0;
  }
  if (!req->hasHeader("X-Password")) return 401;
  uint8_t h[32], diff = 0;
  pass_hash(r.salt, req->header("X-Password"), h);
  for (int i = 0; i < 32; i++) diff |= h[i] ^ r.hash[i];
  if (!diff) {
    fails = 0;
    return 0;
  }
  if (++fails >= MAX_FAILS) locked_at = millis();
  return 401;
}

// ---------------- sessions ----------------

static void sessions_clear() { memset(s_sess, 0, sizeof(s_sess)); }

static Session* session_find(AsyncWebServerRequest* req) {
  if (s_drop) {
    s_drop = false;
    sessions_clear();
  }
  if (!req->hasHeader("X-Session")) return nullptr;
  const String& t = req->header("X-Session");
  if (t.length() != 32) return nullptr;
  for (Session& s : s_sess) {
    if (!s.token[0]) continue;
    if (millis() - s.used > IDLE_MS) { s.token[0] = 0; continue; }
    if (t == s.token) { s.used = millis(); return &s; }
  }
  return nullptr;
}

static const char* session_new() {            // reuses a free slot, else the least recently used
  Session* v = &s_sess[0];
  for (Session& s : s_sess) {
    if (!s.token[0]) { v = &s; break; }
    if (millis() - s.used > millis() - v->used) v = &s;
  }
  uint8_t raw[16];
  esp_fill_random(raw, sizeof(raw));
  for (int i = 0; i < 16; i++) snprintf(v->token + i * 2, 3, "%02x", raw[i]);
  v->used = millis();
  return v->token;
}

bool web_auth_ok(AsyncWebServerRequest* req) { return session_find(req) != nullptr; }

static void reply_err(AsyncWebServerRequest* req, int code, const char* error) {
  char body[112];
  snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", error);
  req->send(code, "application/json", body);
}

bool web_auth_require(AsyncWebServerRequest* req) {
  if (web_auth_ok(req)) return true;
  reply_err(req, 401, "login required");
  return false;
}

void web_auth_reset() {
  Preferences p;
  if (p.begin(PASS_NS, false)) {
    p.clear();
    p.end();
  }
  s_drop = true;
}

// ---------------- endpoints ----------------

static void reply_token(AsyncWebServerRequest* req) {
  if (s_drop) { s_drop = false; sessions_clear(); }
  char body[64];
  snprintf(body, sizeof(body), "{\"ok\":true,\"token\":\"%s\"}", session_new());
  AsyncWebServerResponse* res = req->beginResponse(200, "application/json", body);
  res->addHeader("Cache-Control", "no-store");
  req->send(res);
}

static void reply_password(AsyncWebServerRequest* req, int code) {
  reply_err(req, code, code == 429 ? "too many attempts, wait 30 s" : "wrong password");
}

static void h_session(AsyncWebServerRequest* req) {
  PassRec r;
  char body[64];
  snprintf(body, sizeof(body), "{\"password_set\":%s,\"logged_in\":%s}", pass_load(r) ? "true" : "false",
           web_auth_ok(req) ? "true" : "false");
  AsyncWebServerResponse* res = req->beginResponse(200, "application/json", body);
  res->addHeader("Cache-Control", "no-store");
  req->send(res);
}

static void h_login(AsyncWebServerRequest* req) {
  PassRec r;
  if (!pass_load(r)) { reply_err(req, 403, "no password set"); return; }
  int code = check_password(req, r);
  if (code) reply_password(req, code);
  else reply_token(req);
}

static void h_logout(AsyncWebServerRequest* req) {
  Session* s = session_find(req);
  if (s) s->token[0] = 0;
  req->send(200, "application/json", "{\"ok\":true}");
}

// First-time set needs the API key (if one is configured); changing needs a session and the current
// password. Either way every other session is dropped and a fresh token is returned.
static void h_password(AsyncWebServerRequest* req) {
  PassRec r;
  if (pass_load(r)) {
    if (!web_auth_require(req)) return;
    int code = check_password(req, r);
    if (code) { reply_password(req, code); return; }
  } else {
    String key;
    {
      StateGuard g;
      key = config_get().api_key;
    }
    if (!key.isEmpty() && !(req->hasHeader("X-API-Key") && req->header("X-API-Key") == key)) {
      reply_err(req, 401, "invalid api key");
      return;
    }
  }
  String pw = req->hasHeader("X-New-Password") ? req->header("X-New-Password") : String();
  if (!pass_valid(pw)) reply_err(req, 400, "password must be 6-64 characters without spaces or accents");
  else if (!pass_store(pw)) reply_err(req, 500, "nvs save failed");
  else {
    sessions_clear();
    reply_token(req);
  }
}

void web_auth_register(AsyncWebServer& server) {
  server.on("/api/session", HTTP_GET, h_session);
  server.on("/api/login", HTTP_POST, h_login);
  server.on("/api/logout", HTTP_POST, h_logout);
  server.on("/api/password", HTTP_POST, h_password);
}
