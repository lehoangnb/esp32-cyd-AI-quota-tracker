// Shared declarations between the UI modules (W2-internal).
#pragma once
#include <lvgl.h>
#include <new>
#include <type_traits>
#include "../app_state.h"
#include "../config.h"

enum PageKind : uint8_t { PAGE_OVERVIEW, PAGE_ACCOUNT, PAGE_WEATHER, PAGE_SYSTEM };
struct UiPage { PageKind kind; int8_t slot; };
constexpr uint8_t UI_MAX_PAGES = MAX_ACCOUNTS + 3;
constexpr uint8_t UI_MAX_DOTS = 10;

// Dirty bits passed to page update functions
enum : uint32_t {
  DIRTY_WX    = 1u << 0,
  DIRTY_ACC   = 1u << 1,   // any account quota/auth (+history or pending login)
  DIRTY_ACCLIST = 1u << 2, // account order, identity, labels, enabled/mode
  DIRTY_SYS   = 1u << 3,
  DIRTY_CFG   = 1u << 4,
  DIRTY_TICK  = 1u << 5,   // 1 Hz: countdowns, "updated x ago", clock
  DIRTY_HIST  = 1u << 6,   // history resampled (sliding window)
  DIRTY_ALL   = 0xFFFFFFFFu,
};

#define CHART_PTS 96          // 24 h / 15 min buckets (max of the 5-min samples in each bucket)

struct UiHist {
  int8_t  p5[CHART_PTS];      // -1 = no data
  int8_t  p7[CHART_PTS];
  uint8_t n_valid;
};

struct UiCfg {
  uint8_t  warn = 75, crit = 90;
  bool     imperial = false;
  bool     rotate = true;
  uint16_t rotate_sec = 15;
  uint8_t  brightness = 80;
  bool     auto_dim = true;
  uint8_t  night_brightness = 15, night_start = 23, night_end = 6;
  bool     flip = false;
  bool     vi = true;
  bool     acc_slide = true;
  uint16_t acc_slide_sec = 6;
  char     city[32] = "";
  char     device_name[24] = "";
};

struct AccountView {
  QuotaData quota;
  AuthInfoLite auth;
  UiHist hist;
  char id[ACC_ID_LEN] = ""; // retain page identity across slot compaction/reorder
  char label[ACC_LABEL_LEN] = "";
  Provider provider = PROV_CLAUDE;
  ProvMode mode = MODE_PUSH;
  bool enabled = false;
};

// Snapshot of g_state taken under state_lock() — only touched on the LVGL core.
struct UiSnapshot {
  WeatherData wx;
  AccountView acc[MAX_ACCOUNTS];
  uint8_t account_n = 0;
  PendingLogin login;
  SysInfo     sys;
  UiCfg       cfg;
  bool ota_active = false;
  uint8_t ota_pct = 0;
};
extern UiSnapshot g_ui;

// TFT language (display.lang). UTF-8 literals; glyphs come from fonts/font_vi_*.c.
inline const char* tr(const char* en, const char* vi) { return g_ui.cfg.vi ? vi : en; }

// Navigation / misc (ui.cpp)
void        ui_goto(uint8_t index, int dir, bool force = false);
void        ui_request_calibration();            // deferred to ui_loop (outside LVGL)
const char* ui_provider_name(Provider p);

// Pages
void page_overview_build(lv_obj_t* scr);
void page_overview_update(uint32_t dirty);
void page_overview_loop();
bool page_overview_swipe(lv_dir_t dir);
void page_quota_build(lv_obj_t* scr, uint8_t slot);
void page_quota_update(uint32_t dirty);
void page_weather_build(lv_obj_t* scr);
void page_weather_update(uint32_t dirty);
void page_system_build(lv_obj_t* scr);
void page_system_update(uint32_t dirty);

// Only the current page needs C++ widget handles. The outgoing LVGL screen owns its objects
// until auto-delete; its draw/animation callbacks use LVGL objects, never these handles.
// Share this small arena across pages to stay within ESP32's static DRAM segment.
constexpr size_t UI_WIDGET_BYTES = 64 * sizeof(void*); // 256 B on ESP32
alignas(8) extern uint8_t g_ui_widgets[UI_WIDGET_BYTES];
template<class T> T& ui_widgets() {
  static_assert(sizeof(T) <= sizeof(g_ui_widgets), "page widget handles exceed arena");
  static_assert(alignof(T) <= 8 && std::is_trivially_destructible<T>::value, "invalid page handles");
  return *reinterpret_cast<T*>(g_ui_widgets);
}
