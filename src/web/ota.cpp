// OTA over HTTP. All handlers run on the AsyncTCP task, so the single session needs no locking.
#include "ota.h"
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <mbedtls/md.h>
#include "app_state.h"
#include "config.h"

// Stop initArduino() from confirming a freshly flashed image at boot: main loop does it once the
// firmware has stayed up. A crash/reset before that makes the bootloader return to the old slot.
extern "C" bool verifyRollbackLater() { return true; }

void ota_mark_valid() {
  static bool done = false;
  if (done) return;
  done = true;
  esp_ota_mark_app_valid_cancel_rollback();   // harmless error if the image is not pending
}

static AsyncWebServerRequest* s_req = nullptr;   // owner of the running upload
static bool s_done = false;                      // image written and set as boot partition
static char s_err[64] = "";                      // non-empty = failed

// ---------------- password ----------------
// Separate from the API key. Stored as salt + SHA-256 in its own NVS namespace, never returned.
// Sent in custom headers that CORS does not allow, so other websites cannot call these endpoints.

#define PASS_NS "aiqota"
static const size_t PASS_MIN = 6, PASS_MAX = 64;
static const uint8_t MAX_FAILS = 5;
static const uint32_t LOCK_MS = 30000;

struct PassRec { uint8_t salt[16]; uint8_t hash[32]; };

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

void ota_password_clear() {
  Preferences p;
  if (!p.begin(PASS_NS, false)) return;
  p.clear();
  p.end();
}

static bool pass_valid(const String& pw) {    // printable ASCII without spaces: safe in a header
  if (pw.length() < PASS_MIN || pw.length() > PASS_MAX) return false;
  for (size_t i = 0; i < pw.length(); i++)
    if (pw[i] < 0x21 || pw[i] > 0x7E) return false;
  return true;
}

// 0 = allowed, 403 = no password set yet, 401 = wrong, 429 = locked after repeated failures.
static int check_password(AsyncWebServerRequest* req) {
  static uint8_t fails = 0;
  static uint32_t locked_at = 0;
  PassRec r;
  if (!pass_load(r)) return 403;
  if (fails >= MAX_FAILS) {
    if (millis() - locked_at < LOCK_MS) return 429;
    fails = 0;
  }
  if (!req->hasHeader("X-OTA-Password")) return 401;
  uint8_t h[32], diff = 0;
  pass_hash(r.salt, req->header("X-OTA-Password"), h);
  for (int i = 0; i < 32; i++) diff |= h[i] ^ r.hash[i];
  if (!diff) {
    fails = 0;
    return 0;
  }
  if (++fails >= MAX_FAILS) locked_at = millis();
  return 401;
}

// check_password() once per request, so one wrong upload counts as one failure.
static int auth_code(AsyncWebServerRequest* req) {
  if (req->_tempObject) return *(int*)req->_tempObject;
  int code = check_password(req);
  int* cached = (int*)malloc(sizeof(int));   // freed by the library with the request
  if (cached) {
    *cached = code;
    req->_tempObject = cached;
  }
  return code;
}

static void fail(const char* msg) {
  strlcpy(s_err, msg, sizeof(s_err));         // copy first: abort() overwrites Update's error
  Update.abort();
  g_state.ota_active = false;
  log_e("ota failed: %s", s_err);
}

static void on_disconnect(AsyncWebServerRequest* req) {
  if (req != s_req) return;
  if (s_done) g_state.req_reboot = true;
  else if (!s_err[0]) fail("upload interrupted");
  s_req = nullptr;
}

static void on_upload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data,
                      size_t len, bool final) {
  if (!s_req && index == 0 && !g_state.req_reboot && auth_code(req) == 0) {
    s_req = req;
    s_done = false;
    s_err[0] = 0;
    req->onDisconnect([req]() { on_disconnect(req); });
    ota_mark_valid();                           // we are about to overwrite the other slot
    log_w("ota start: %s", filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      fail(Update.errorString());
      return;
    }
    g_state.ota_pct = 0;
    g_state.ota_active = true;
  }
  if (req != s_req || s_done || s_err[0]) return;
  if (len && Update.write(data, len) != len) {
    fail(Update.errorString());
    return;
  }
  if (req->contentLength()) g_state.ota_pct = min<size_t>(99, (index + len) * 100 / req->contentLength());
  if (final) {
    if (!Update.end(true)) {                    // verifies the image before switching slots
      fail(Update.errorString());
      return;
    }
    s_done = true;
    g_state.ota_pct = 100;
  }
}

static void reply(AsyncWebServerRequest* req, int code, const char* error) {
  char body[112];
  if (error) snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", error);
  else strlcpy(body, "{\"ok\":true,\"reboot\":true}", sizeof(body));
  req->send(code, "application/json", body);
}

static void reply_auth(AsyncWebServerRequest* req, int code) {
  reply(req, code, code == 403 ? "set an OTA password first"
                   : code == 429 ? "too many attempts, wait 30 s" : "wrong password");
}

// Called after the whole body has been received.
static void on_request(AsyncWebServerRequest* req) {
  if (req != s_req) {
    int code = auth_code(req);
    if (code) reply_auth(req, code);
    else if (s_req || g_state.req_reboot) reply(req, 409, "update already in progress");
    else reply(req, 400, "no firmware file");
    return;
  }
  if (!s_done && !s_err[0]) fail("incomplete upload");
  if (s_err[0]) {
    reply(req, 400, s_err);
    return;
  }
  reply(req, 200, nullptr);
  g_state.req_reboot = true;                    // main loop restarts ~1 s later
}

static void h_info(AsyncWebServerRequest* req) {
  PassRec r;
  req->send(200, "application/json", pass_load(r) ? "{\"password_set\":true}" : "{\"password_set\":false}");
}

static void h_check(AsyncWebServerRequest* req) {
  int code = auth_code(req);
  if (code) reply_auth(req, code);
  else req->send(200, "application/json", "{\"ok\":true}");
}

// First-time set needs the API key (if one is configured); changing needs the current password.
static void h_password(AsyncWebServerRequest* req) {
  int code = auth_code(req);
  if (code == 403) {
    String key;
    {
      StateGuard g;
      key = config_get().api_key;
    }
    if (!key.isEmpty() && !(req->hasHeader("X-API-Key") && req->header("X-API-Key") == key)) {
      reply(req, 401, "invalid api key");
      return;
    }
  } else if (code) {
    reply_auth(req, code);
    return;
  }
  String pw = req->hasHeader("X-OTA-New-Password") ? req->header("X-OTA-New-Password") : String();
  if (!pass_valid(pw)) reply(req, 400, "password must be 6-64 characters without spaces or accents");
  else if (!pass_store(pw)) reply(req, 500, "nvs save failed");
  else req->send(200, "application/json", "{\"ok\":true}");
}

void ota_register(AsyncWebServer& server) {
  // longer paths first: on("/api/ota") also matches "/api/ota/..."
  server.on("/api/ota/check", HTTP_POST, h_check);
  server.on("/api/ota/password", HTTP_POST, h_password);
  server.on("/api/ota", HTTP_GET, h_info);
  server.on("/api/ota", HTTP_POST, on_request, on_upload);
}
