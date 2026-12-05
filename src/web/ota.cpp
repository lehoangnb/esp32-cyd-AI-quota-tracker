// OTA over HTTP. All handlers run on the AsyncTCP task, so the single session needs no locking.
#include "ota.h"
#include "web_auth.h"
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include "app_state.h"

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
  if (!s_req && index == 0 && !g_state.req_reboot && web_auth_ok(req)) {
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

// Called after the whole body has been received.
static void on_request(AsyncWebServerRequest* req) {
  if (req != s_req) {
    if (!web_auth_require(req)) return;
    if (s_req || g_state.req_reboot) reply(req, 409, "update already in progress");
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

void ota_register(AsyncWebServer& server) {
  server.on("/api/ota", HTTP_POST, on_request, on_upload);
}
