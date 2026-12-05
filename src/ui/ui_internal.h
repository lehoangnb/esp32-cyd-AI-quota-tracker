// Shared declarations between the UI modules (W2-internal).
#pragma once
#include <lvgl.h>
#include "../app_state.h"
#include "../config.h"

enum PageId : uint8_t { PAGE_OVERVIEW = 0, PAGE_CLAUDE, PAGE_CODEX, PAGE_WEATHER, PAGE_SYSTEM, PAGE_COUNT };

// Dirty bits passed to page update functions
enum : uint32_t {
  DIRTY_WX    = 1u << 0,
  DIRTY_Q0    = 1u << 1,   // claude quota (+history)
  DIRTY_Q1    = 1u << 2,   // codex quota (+history)
  DIRTY_SYS   = 1u << 3,
  DIRTY_CFG   = 1u << 4,
  DIRTY_TICK  = 1u << 5,   // 1 Hz: countdowns, "updated x ago", clock
  DIRTY_HIST  = 1u << 6,   // history resampled (sliding window)
  DIRTY_ALL   = 0xFFFFFFFFu,
};
#define DIRTY_Q(p) ((p) == PROV_CLAUDE ? DIRTY_Q0 : DIRTY_Q1)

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
  bool     enabled[PROV_COUNT] = {true, true};
  bool     direct[PROV_COUNT]  = {false, false};
  ProvMode mode[PROV_COUNT] = {MODE_PUSH, MODE_PUSH};
  char     city[32] = "";
  char     device_name[24] = "";
};

// Snapshot of g_state taken under state_lock() — only touched on the LVGL core.
struct UiSnapshot {
  WeatherData wx;
  QuotaData   quota[PROV_COUNT];
  AuthInfoLite auth[PROV_COUNT];
  struct { int8_t slot=-1; char user_code[32]=""; char verification_uri[96]=""; } login; // slot maps to Provider
  UiHist      hist[PROV_COUNT];
  SysInfo     sys;
  UiCfg       cfg;
};
extern UiSnapshot g_ui;

// Navigation / misc (ui.cpp)
void        ui_goto(PageId id, int dir, bool force = false);
void        ui_request_calibration();            // deferred to ui_loop (outside LVGL)
const char* ui_provider_name(Provider p);

// Pages
void page_overview_build(lv_obj_t* scr);
void page_overview_update(uint32_t dirty);
void page_quota_build(lv_obj_t* scr, Provider p);
void page_quota_update(uint32_t dirty);
void page_weather_build(lv_obj_t* scr);
void page_weather_update(uint32_t dirty);
void page_system_build(lv_obj_t* scr);
void page_system_update(uint32_t dirty);
