#include "wifi_mgr.h"
#include "app_state.h"
#include "config.h"
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>

enum WState : uint8_t { W_IDLE, W_CONNECTING, W_CONNECTED, W_LOST, W_AP };

static const uint32_t STA_TIMEOUT_MS   = 20000;   // contract: 20 s -> AP
static const uint32_t LOST_TO_AP_MS    = 300000;  // connection lost 5 min -> also open setup AP
static const uint32_t AP_RETRY_MS      = 60000;   // in AP mode, retry STA every 60 s (if no AP clients)
static const uint32_t AP_RETRY_WIN_MS  = 15000;

static WState    s_state = W_IDLE;
static uint32_t  s_t0 = 0;              // state entry time
static uint32_t  s_retry_t = 0;         // AP mode: last STA retry start
static bool      s_retrying = false;
static bool      s_ap_on = false;
static bool      s_mdns_on = false;
static DNSServer s_dns;
static String    s_ssid, s_pass;
static uint32_t  s_rssi_t = 0;
static volatile uint32_t s_scan_t = 0;   // millis() when an async scan was started, 0 = none

static bool scan_busy() { return s_scan_t && millis() - s_scan_t < 15000; }

static void publish_sys() {
  StateGuard g;
  SysInfo& s = g_state.sys;
  s.wifi_connected = WiFi.status() == WL_CONNECTED;
  s.ap_mode = s_ap_on;
  if (s.wifi_connected) {
    strlcpy(s.ip, WiFi.localIP().toString().c_str(), sizeof(s.ip));
    strlcpy(s.ssid, WiFi.SSID().c_str(), sizeof(s.ssid));
    s.rssi = (int8_t)WiFi.RSSI();
  } else if (s_ap_on) {
    strlcpy(s.ip, WIFI_AP_IP_STR, sizeof(s.ip));
    s.ssid[0] = 0;
    s.rssi = 0;
  } else {
    s.ip[0] = 0;
    s.rssi = 0;
  }
  g_state.rev_sys++;
}

static void start_sta() {
  WiFi.begin(s_ssid.c_str(), s_pass.c_str());
}

static void start_ap() {
  if (s_ap_on) return;
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char name[33];
  snprintf(name, sizeof(name), "AIQ-Setup-%02X%02X", mac[4], mac[5]);
  WiFi.setAutoReconnect(false);         // driver auto-retry would channel-hop and break the AP
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP_STA);              // STA half stays idle; needed for scans and STA retries
  IPAddress ip(192, 168, 4, 1), mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, ip, mask);
  const char* pass = strlen(WIFI_AP_PASS) >= 8 ? WIFI_AP_PASS : nullptr;
  WiFi.softAP(name, pass);
  s_dns.setErrorReplyCode(DNSReplyCode::NoError);
  s_dns.start(53, "*", ip);
  s_ap_on = true;
  s_state = W_AP;
  s_t0 = s_retry_t = millis();
  s_retrying = false;
  {
    StateGuard g;
    strlcpy(g_state.sys.ap_ssid, name, sizeof(g_state.sys.ap_ssid));
  }
  log_w("setup AP started: %s", name);
  publish_sys();
}

static void stop_ap() {
  if (!s_ap_on) return;
  s_dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  s_ap_on = false;
  {
    StateGuard g;
    g_state.sys.ap_ssid[0] = 0;
  }
}

static void on_connected() {
  stop_ap();
  WiFi.setAutoReconnect(true);
  s_state = W_CONNECTED;
  s_retrying = false;
  if (s_mdns_on) MDNS.end();
  s_mdns_on = MDNS.begin(WIFI_MDNS_HOST);
  if (s_mdns_on) MDNS.addService("http", "tcp", 80);
  log_i("WiFi connected %s ip=%s rssi=%d", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
  publish_sys();
}

void wifi_begin() {
  {
    StateGuard g;
    s_ssid = config_get().wifi_ssid;
    s_pass = config_get().wifi_pass;
  }
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(WIFI_MDNS_HOST);
  WiFi.setSleep(false);                // lower latency for the web server; CYD is USB powered
  if (s_ssid.isEmpty()) {
    WiFi.mode(WIFI_AP_STA);
    start_ap();
    return;
  }
  WiFi.mode(WIFI_STA);
  start_sta();
  s_state = W_CONNECTING;
  s_t0 = millis();
}

void wifi_loop() {
  uint32_t now = millis();
  bool up = WiFi.status() == WL_CONNECTED;
  if (s_ap_on) s_dns.processNextRequest();

  switch (s_state) {
    case W_CONNECTING:
      if (up) on_connected();
      else if (now - s_t0 > STA_TIMEOUT_MS) start_ap();
      break;

    case W_CONNECTED:
      if (!up) {
        log_w("WiFi lost");
        s_state = W_LOST;
        s_t0 = s_retry_t = now;
        publish_sys();
      } else if (now - s_rssi_t > 10000) {
        s_rssi_t = now;
        int8_t r = (int8_t)WiFi.RSSI();
        StateGuard g;
        if (abs(r - g_state.sys.rssi) >= 2) { g_state.sys.rssi = r; g_state.rev_sys++; }
      }
      break;

    case W_LOST:
      if (up) on_connected();
      else if (now - s_t0 > LOST_TO_AP_MS) start_ap();
      else if (now - s_retry_t > 30000) {   // nudge every 30 s in case auto-reconnect gave up
        s_retry_t = now;
        WiFi.disconnect(false, false);
        start_sta();
      }
      break;

    case W_AP:
      if (up) { on_connected(); break; }
      if (s_ssid.isEmpty() || scan_busy()) break;
      if (s_retrying) {
        if (now - s_retry_t > AP_RETRY_WIN_MS) {
          WiFi.disconnect(false, false);   // stop hopping so AP clients stay usable
          s_retrying = false;
          s_retry_t = now;
        }
      } else if (now - s_retry_t > AP_RETRY_MS && WiFi.softAPgetStationNum() == 0) {
        log_i("AP mode: retrying STA %s", s_ssid.c_str());
        start_sta();
        s_retrying = true;
        s_retry_t = now;
      }
      break;

    default:
      break;
  }
}

bool wifi_sta_ok() { return s_state == W_CONNECTED && WiFi.status() == WL_CONNECTED; }
bool wifi_ap_active() { return s_ap_on; }

void wifi_scan_json(JsonDocument& out) {
  out.clear();
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) { out["scanning"] = true; return; }
  if (n < 0) {                          // WIFI_SCAN_FAILED / never started
    if (s_retrying) { WiFi.disconnect(false, false); s_retrying = false; }
    s_scan_t = millis() | 1;
    WiFi.scanNetworks(true, false);
    out["scanning"] = true;
    return;
  }
  JsonArray arr = out["networks"].to<JsonArray>();
  // results are sorted strongest first by the driver; dedupe by SSID
  for (int i = 0; i < n && arr.size() < 25; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    bool dup = false;
    for (JsonObject o : arr) if (ssid == o["ssid"].as<const char*>()) { dup = true; break; }
    if (dup) continue;
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = ssid;
    o["rssi"] = WiFi.RSSI(i);
    o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();                    // next call starts a fresh scan
  s_scan_t = 0;
}
