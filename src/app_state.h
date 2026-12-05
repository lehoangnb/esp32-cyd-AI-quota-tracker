// Shared application state — OWNED BY COORDINATOR. Workers: read-only (ask to change).
// See docs/CONTRACT.md. All access from multiple tasks must hold state_lock().
#pragma once
#include <Arduino.h>

#define FW_VERSION "1.1.0"

// ---------- Weather ----------
#define WX_HOURLY_N 24
#define WX_DAILY_N  5

struct WxHourly { uint32_t t; float temp; uint8_t pop; uint8_t code; };
struct WxDaily  { uint32_t t; uint8_t code; float tmax; float tmin; uint8_t pop;
                  uint32_t sunrise; uint32_t sunset; };

struct WeatherData {
  bool     ok = false;
  uint32_t updated = 0;          // epoch s of last successful fetch
  char     error[48] = "";
  float    temp = NAN, feels = NAN, wind = NAN, pressure = NAN, uv = NAN;
  uint8_t  hum = 0;
  uint16_t wind_dir = 0;
  uint8_t  code = 0;             // WMO weather code
  bool     is_day = true;
  WxHourly hourly[WX_HOURLY_N] = {};
  uint8_t  hourly_n = 0;
  WxDaily  daily[WX_DAILY_N] = {};
  uint8_t  daily_n = 0;
};

// ---------- AI quota ----------
#define QUOTA_EXTRA_N 4

struct QuotaWindow {
  float    pct = -1;             // 0..100, -1 = unknown
  uint32_t reset = 0;            // epoch s, 0 = unknown
};

struct QuotaExtra {
  char     label[16] = "";
  float    pct = -1;
  uint32_t reset = 0;
  char     text[16] = "";        // optional free text (e.g. credit balance)
};

struct QuotaData {
  bool        ok = false;
  uint32_t    updated = 0;       // epoch s of last data (push or direct)
  char        error[48] = "";
  char        plan[16] = "";
  QuotaWindow five_hour;
  QuotaWindow seven_day;
  QuotaExtra  extra[QUOTA_EXTRA_N];
  uint8_t     extra_n = 0;
};

// ---------- History (24 h, 5-min samples) ----------
#define HIST_N 288
#define HIST_INTERVAL_S 300

struct HistPoint { uint32_t t; int8_t p5; int8_t p7; };   // pct rounded, -1 = unknown

struct HistoryRing {
  HistPoint pts[HIST_N] = {};
  uint16_t  head = 0;            // next write index
  uint16_t  count = 0;
  // Helpers implemented in app_state.cpp
  void      push(uint32_t t, float p5, float p7);   // coalesces samples within the same 5-min slot
  const HistPoint& at(uint16_t i) const;           // i = 0 oldest .. count-1 newest
};

// ---------- System ----------
struct SysInfo {
  bool     wifi_connected = false;
  bool     ap_mode = false;
  char     ip[16] = "";
  char     ssid[33] = "";
  char     ap_ssid[33] = "";
  int8_t   rssi = 0;
  bool     time_synced = false;
};

enum Provider : uint8_t { PROV_CLAUDE = 0, PROV_CODEX = 1, PROV_COUNT = 2 };

enum AuthState : uint8_t { AUTH_S_NONE, AUTH_S_PENDING, AUTH_S_OK, AUTH_S_REFRESHING, AUTH_S_ERROR };
enum AuthMethod : uint8_t { AUTH_METHOD_NONE, AUTH_OAUTH, AUTH_SETUP_TOKEN, AUTH_DEVICE_CODE };
// Public login information only. Secrets and pending requests live in net/auth.cpp.
struct AuthInfo {
  AuthState state = AUTH_S_NONE;
  AuthMethod method = AUTH_METHOD_NONE;
  uint32_t expires = 0;
  uint32_t code_expires = 0;
  char error[48] = "";
  char authorize_url[768] = "";
  char user_code[32] = "";
  char verification_uri[96] = "";
};

struct AppState {
  WeatherData weather;
  QuotaData   quota[PROV_COUNT];
  HistoryRing history[PROV_COUNT];
  SysInfo     sys;
  AuthInfo    auth[PROV_COUNT];

  // Revision counters: bump after modifying a section (under lock). UI redraws on change.
  uint32_t rev_weather = 0;
  uint32_t rev_quota[PROV_COUNT] = {0, 0};
  uint32_t rev_sys = 0;
  uint32_t rev_config = 0;       // bumped when config changes (UI re-reads brightness, theme, ...)

  // Requests from web/UI to net task
  volatile bool req_refresh = false;
  volatile bool req_reboot = false;

  // OTA upload in progress (set by web/ota.cpp): net task pauses, UI shows progress
  volatile bool ota_active = false;
  volatile uint8_t ota_pct = 0;
};

extern AppState g_state;

void state_init();     // creates the mutex — call first in setup()
void state_lock();
void state_unlock();

// RAII helper
struct StateGuard { StateGuard() { state_lock(); } ~StateGuard() { state_unlock(); } };
