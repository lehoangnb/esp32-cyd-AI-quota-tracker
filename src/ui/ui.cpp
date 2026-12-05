// UI core: state snapshot, top bar + page dots (lv_layer_top), page navigation, auto-rotate. W2.
//
// Memory strategy: only the visible page exists. Navigating builds the new page on a fresh
// screen and slides it in with lv_scr_load_anim(..., auto_del=true), which deletes the old one.
// The top bar and the page dots live on lv_layer_top() and persist.
//
// Threading: everything here runs on the Arduino loop core. g_state is only read inside
// state_lock()/state_unlock() and copied into g_ui; widgets are updated after unlocking.
#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "../display/display.h"
#include "../display/display_port.h"

#include <Arduino.h>
#include <time.h>
#include <string.h>

UiSnapshot g_ui;

namespace {
PageId   s_page = PAGE_OVERVIEW;
bool     s_have_page = false;
uint32_t s_nav_lock_until = 0;
uint32_t s_last_nav_ms = 0;
uint32_t s_last_poll_ms = 0;
uint32_t s_last_tick_ms = 0;
uint32_t s_last_hist_ms = 0;
bool     s_ap_shown = false;
bool     s_req_calibrate = false;

uint32_t r_wx = ~0u, r_q[PROV_COUNT] = {~0u, ~0u}, r_sys = ~0u, r_cfg = ~0u;

lv_obj_t* s_bar;
lv_obj_t* s_time;
lv_obj_t* s_date;
lv_obj_t* s_title;
lv_obj_t* s_city;
lv_obj_t* s_wifi;
lv_obj_t* s_alert;
lv_obj_t* s_dots_box;
lv_obj_t* s_dots[PAGE_COUNT];

const char* const PAGE_TITLE[PAGE_COUNT] = {"Overview", "Claude Code", "Codex", "Weather", "System"};

lv_color_t page_color(PageId p) {
  switch (p) {
    case PAGE_CLAUDE:  return C_CLAUDE;
    case PAGE_CODEX:   return C_CODEX;
    case PAGE_WEATHER: return C_WEATHER;
    default:           return C_DIM;
  }
}

// ---------------------------------------------------------------------------------------------
// State snapshot
void resample_hist(Provider p) {
  int slot=account_first(p);
  UiHist& empty=g_ui.hist[p];
  if(slot<0) { memset(empty.p5,-1,sizeof(empty.p5)); memset(empty.p7,-1,sizeof(empty.p7)); empty.n_valid=0; return; }
  const HistoryRing& r = g_state.acc[slot].history;
  UiHist& h = g_ui.hist[p];
  memset(h.p5, -1, sizeof(h.p5));
  memset(h.p7, -1, sizeof(h.p7));
  h.n_valid = 0;
  const uint16_t cnt = r.count > HIST_N ? HIST_N : r.count;
  if (!cnt) return;
  const uint32_t newest = r.at(cnt - 1).t;
  uint32_t ref = ui_now();
  if (ref < newest) ref = newest;
  const uint32_t span = 24u * 3600u, bucket = span / CHART_PTS;
  if (ref <= span) return;
  const uint32_t start = ref - span;
  for (uint16_t i = 0; i < cnt; i++) {
    const HistPoint& pt = r.at(i);
    if (pt.t <= start || pt.t > ref) continue;
    uint32_t idx = (pt.t - start - 1) / bucket;
    if (idx >= CHART_PTS) idx = CHART_PTS - 1;
    if (pt.p5 >= 0 && pt.p5 > h.p5[idx]) h.p5[idx] = pt.p5 > 100 ? 100 : pt.p5;
    if (pt.p7 >= 0 && pt.p7 > h.p7[idx]) h.p7[idx] = pt.p7 > 100 ? 100 : pt.p7;
  }
  for (int i = 0; i < CHART_PTS; i++)
    if (h.p5[i] >= 0 || h.p7[i] >= 0) h.n_valid++;
}

void copy_cfg() {
  const AppConfig& c = config_get();
  UiCfg& u = g_ui.cfg;
  u.warn = c.warn_pct;
  u.crit = c.crit_pct;
  u.imperial = c.imperial;
  u.rotate = c.display.rotate_screens;
  u.rotate_sec = c.display.rotate_sec;
  u.brightness = c.display.brightness;
  u.auto_dim = c.display.auto_dim;
  u.night_brightness = c.display.night_brightness;
  u.night_start = c.display.night_start;
  u.night_end = c.display.night_end;
  u.flip = c.display.flip;
  for(int p=0;p<PROV_COUNT;++p) {
    int slot=account_first((Provider)p);
    u.enabled[p]=slot>=0 && c.accounts[slot].enabled;
    u.mode[p]=slot>=0?c.accounts[slot].mode:MODE_PUSH;
    u.direct[p]=u.mode[p]!=MODE_PUSH;
  }
  strlcpy(u.city, c.city.c_str(), sizeof(u.city));
  strlcpy(u.device_name, c.device_name.c_str(), sizeof(u.device_name));
}

uint32_t poll_state(bool resample) {
  uint32_t d = 0;
  state_lock();
  bool cfg_changed=g_state.rev_config != r_cfg;
  if (cfg_changed) {
    r_cfg = g_state.rev_config;
    copy_cfg();
    d |= DIRTY_CFG;
  }
  if (g_state.rev_weather != r_wx) {
    r_wx = g_state.rev_weather;
    g_ui.wx = g_state.weather;
    d |= DIRTY_WX;
  }
  for (int p = 0; p < PROV_COUNT; p++) {
    int slot=account_first((Provider)p);
    uint32_t rev=slot>=0?g_state.acc[slot].rev:0;
    const bool changed = cfg_changed || rev != r_q[p];
    if (changed) {
      r_q[p] = rev;
      g_ui.quota[p] = slot>=0?g_state.acc[slot].quota:QuotaData();
      g_ui.auth[p] = slot>=0?g_state.acc[slot].auth:AuthInfoLite();
      d |= DIRTY_Q((Provider)p);
    }
    if (changed || resample) {
      resample_hist((Provider)p);
      d |= DIRTY_HIST;
    }
  }
  g_ui.login.slot=g_state.login.slot;
  strlcpy(g_ui.login.user_code,g_state.login.user_code,sizeof(g_ui.login.user_code));
  strlcpy(g_ui.login.verification_uri,g_state.login.verification_uri,sizeof(g_ui.login.verification_uri));
  if(g_ui.login.slot>=0) {
    int slot=g_ui.login.slot;
    Provider p=config_get().accounts[slot].provider;
    g_ui.login.slot=account_first(p)==slot?(int8_t)p:-1;
  }
  if (g_state.rev_sys != r_sys) {
    r_sys = g_state.rev_sys;
    g_ui.sys = g_state.sys;
    d |= DIRTY_SYS;
  }
  state_unlock();
  return d;
}

// ---------------------------------------------------------------------------------------------
// Pages
bool page_enabled(PageId p, bool for_rotation) {
  switch (p) {
    case PAGE_CLAUDE: return g_ui.cfg.enabled[PROV_CLAUDE];
    case PAGE_CODEX:  return g_ui.cfg.enabled[PROV_CODEX];
    case PAGE_SYSTEM: return !for_rotation;
    default:          return true;
  }
}

PageId next_page(PageId cur, int dir, bool for_rotation) {
  int p = cur;
  for (int i = 0; i < PAGE_COUNT; i++) {
    p = (p + dir + PAGE_COUNT) % PAGE_COUNT;
    if (page_enabled((PageId)p, for_rotation)) return (PageId)p;
  }
  return cur;
}

void page_build(PageId id, lv_obj_t* scr) {
  switch (id) {
    case PAGE_OVERVIEW: page_overview_build(scr); break;
    case PAGE_CLAUDE:   page_quota_build(scr, PROV_CLAUDE); break;
    case PAGE_CODEX:    page_quota_build(scr, PROV_CODEX); break;
    case PAGE_WEATHER:  page_weather_build(scr); break;
    case PAGE_SYSTEM:   page_system_build(scr); break;
    default: break;
  }
}

void page_update(uint32_t dirty) {
  if (!s_have_page) return;
  switch (s_page) {
    case PAGE_OVERVIEW: page_overview_update(dirty); break;
    case PAGE_CLAUDE:
    case PAGE_CODEX:    page_quota_update(dirty); break;
    case PAGE_WEATHER:  page_weather_update(dirty); break;
    case PAGE_SYSTEM:   page_system_update(dirty); break;
    default: break;
  }
}

void gesture_cb(lv_event_t*) {
  lv_indev_t* in = lv_indev_get_act();
  if (!in) return;
  lv_dir_t d = lv_indev_get_gesture_dir(in);
  if (d == LV_DIR_LEFT) ui_goto(next_page(s_page, +1, false), +1);
  else if (d == LV_DIR_RIGHT) ui_goto(next_page(s_page, -1, false), -1);
  else return;
  lv_indev_wait_release(in);
}

// ---------------------------------------------------------------------------------------------
// Top bar + dots
void dot_click_cb(lv_event_t* e) {
  PageId p = (PageId)(uintptr_t)lv_event_get_user_data(e);
  ui_goto(p, p > s_page ? +1 : -1);
}

void bar_long_press_cb(lv_event_t*) {
  ui_goto(PAGE_SYSTEM, +1);
}

void build_overlay() {
  lv_obj_t* top = lv_layer_top();

  s_bar = lv_obj_create(top);
  lv_obj_remove_style_all(s_bar);
  lv_obj_set_size(s_bar, 480, 34);
  lv_obj_set_pos(s_bar, 0, 0);
  lv_obj_clear_flag(s_bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_bar, bar_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
  lv_obj_add_event_cb(s_bar, gesture_cb, LV_EVENT_GESTURE, NULL);

  s_time = ui_label(s_bar, FONT_20, C_TEXT, "--:--");
  lv_obj_set_pos(s_time, 12, 7);
  s_date = ui_label(s_bar, FONT_12, C_DIM, "");
  lv_obj_set_pos(s_date, 76, 13);
  s_title = ui_label(s_bar, FONT_14, C_DIM, "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 10);

  s_wifi = ui_label(s_bar, FONT_16, C_MUTED, LV_SYMBOL_WIFI);
  lv_obj_align(s_wifi, LV_ALIGN_TOP_RIGHT, -12, 8);
  s_city = ui_label(s_bar, FONT_12, C_DIM, "");
  lv_obj_set_width(s_city, 104);
  lv_obj_set_style_text_align(s_city, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(s_city, LV_LABEL_LONG_DOT);
  lv_obj_align(s_city, LV_ALIGN_TOP_RIGHT, -38, 12);
  s_alert = ui_label(s_bar, FONT_14, C_WARN, LV_SYMBOL_WARNING);
  lv_obj_align(s_alert, LV_ALIGN_TOP_RIGHT, -146, 9);
  lv_obj_add_flag(s_alert, LV_OBJ_FLAG_HIDDEN);

  s_dots_box = lv_obj_create(top);
  lv_obj_remove_style_all(s_dots_box);
  lv_obj_set_size(s_dots_box, 160, 14);
  lv_obj_align(s_dots_box, LV_ALIGN_BOTTOM_MID, 0, -3);
  lv_obj_clear_flag(s_dots_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(s_dots_box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(s_dots_box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_dots_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_dots_box, 8, 0);
  for (int i = 0; i < PAGE_COUNT; i++) {
    lv_obj_t* d = lv_obj_create(s_dots_box);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 6, 6);
    lv_obj_set_style_radius(d, 3, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, C_MUTED, 0);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(d, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(d, 8);
    lv_obj_add_event_cb(d, dot_click_cb, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    s_dots[i] = d;
  }
}

void update_dots() {
  for (int i = 0; i < PAGE_COUNT; i++) {
    lv_obj_t* d = s_dots[i];
    if (!page_enabled((PageId)i, false)) { lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN); continue; }
    lv_obj_clear_flag(d, LV_OBJ_FLAG_HIDDEN);
    const bool act = i == s_page;
    lv_obj_set_width(d, act ? 20 : 6);
    lv_obj_set_style_bg_color(d, act ? page_color((PageId)i) : C_MUTED, 0);
    if (act && i == PAGE_OVERVIEW) lv_obj_set_style_bg_color(d, C_TEXT, 0);
  }
  ui_set_text(s_title, (s_page == PAGE_SYSTEM && g_ui.sys.ap_mode) ? "Setup" : PAGE_TITLE[s_page]);
  ui_set_color(s_title, s_page == PAGE_OVERVIEW || s_page == PAGE_SYSTEM ? C_DIM : page_color(s_page));
}

void update_topbar() {
  char b[32];
  const uint32_t now = ui_now();
  if (now) {
    time_t t = now;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, sizeof(b), "%H:%M", &tm);
    ui_set_text(s_time, b);
    strftime(b, sizeof(b), "%a, %d %b", &tm);
    ui_set_text(s_date, b);
  } else {
    ui_set_text(s_time, "--:--");
    ui_set_text(s_date, g_ui.sys.wifi_connected ? "syncing time" : "");
  }
  lv_obj_align_to(s_date, s_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -3);

  const SysInfo& s = g_ui.sys;
  if (s.ap_mode) {
    ui_set_text(s_wifi, LV_SYMBOL_WIFI);
    ui_set_color(s_wifi, C_WEATHER);
    ui_set_text(s_city, "Setup mode");
  } else {
    ui_set_text(s_wifi, LV_SYMBOL_WIFI);
    lv_color_t c = !s.wifi_connected ? C_MUTED : s.rssi > -60 ? C_TEXT : s.rssi > -75 ? C_WARN : C_CRIT;
    ui_set_color(s_wifi, c);
    ui_set_text(s_city, s.wifi_connected ? g_ui.cfg.city : "offline");
  }
  // alert: any provider error/critical usage or weather error
  bool alert = g_ui.wx.error[0] != 0;
  bool crit = false;
  for (int p = 0; p < PROV_COUNT; p++) {
    if (!g_ui.cfg.enabled[p]) continue;
    const QuotaData& q = g_ui.quota[p];
    if (!q.ok && q.error[0]) alert = true;
    if (q.five_hour.pct >= g_ui.cfg.crit || q.seven_day.pct >= g_ui.cfg.crit) crit = true;
  }
  if (alert || crit) {
    lv_obj_clear_flag(s_alert, LV_OBJ_FLAG_HIDDEN);
    ui_set_color(s_alert, crit ? C_CRIT : C_WARN);
  } else {
    lv_obj_add_flag(s_alert, LV_OBJ_FLAG_HIDDEN);
  }
}
// Full-screen progress overlay while a firmware upload is running (also swallows touches).
void update_ota() {
  static lv_obj_t* box = nullptr;
  static lv_obj_t* bar;
  static lv_obj_t* pct;
  if (!g_state.ota_active) {
    if (box) { lv_obj_del(box); box = nullptr; }
    return;
  }
  if (!box) {
    box = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 480, 320);
    lv_obj_set_style_bg_color(box, C_BG, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(ui_label(box, FONT_20, C_TEXT, "Updating firmware"), LV_ALIGN_CENTER, 0, -44);
    bar = ui_bar(box, 320, 10);
    lv_obj_align(bar, LV_ALIGN_CENTER, 0, 0);
    pct = ui_label(box, FONT_14, C_DIM, "");
    lv_obj_align(ui_label(box, FONT_12, C_MUTED, "Do not power off"), LV_ALIGN_CENTER, 0, 66);
  }
  const uint8_t p = g_state.ota_pct;
  char b[8];
  snprintf(b, sizeof(b), "%u%%", p);
  ui_set_text(pct, b);
  lv_obj_align(pct, LV_ALIGN_CENTER, 0, 30);
  ui_bar_set(bar, p, C_WEATHER);
}
}  // namespace

// ---------------------------------------------------------------------------------------------
const char* ui_provider_name(Provider p) { return p == PROV_CLAUDE ? "Claude Code" : "Codex"; }

void ui_request_calibration() { s_req_calibrate = true; }

void ui_goto(PageId id, int dir, bool force) {
  if (id >= PAGE_COUNT) return;
  if (s_have_page && id == s_page && !force) return;
  const uint32_t now = millis();
  if (s_have_page && (int32_t)(now - s_nav_lock_until) < 0) return;   // slide still running

  lv_obj_t* scr = ui_screen_create();
  lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);
  s_page = id;
  page_build(id, scr);
  const bool first = !s_have_page;
  s_have_page = true;
  page_update(DIRTY_ALL);

  if (first || force) {
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);   // instant, deletes old screen
  } else {
    lv_scr_load_anim(scr, dir >= 0 ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT, 260, 0, true);
    s_nav_lock_until = now + 300;
  }
  s_last_nav_ms = now;
  update_dots();
}

void ui_init() {
  theme_init();
  poll_state(true);
  build_overlay();
  update_topbar();
  s_ap_shown = g_ui.sys.ap_mode;
  ui_goto(g_ui.sys.ap_mode ? PAGE_SYSTEM : PAGE_OVERVIEW, +1);
  s_last_poll_ms = s_last_tick_ms = s_last_hist_ms = millis();
}

void ui_loop() {
  const uint32_t now = millis();
  uint32_t dirty = 0;

  if (s_req_calibrate) {
    s_req_calibrate = false;
    display_touch_calibrate();
    lv_obj_invalidate(lv_scr_act());
    lv_obj_invalidate(lv_layer_top());
  }

  if (now - s_last_poll_ms >= 250) {
    s_last_poll_ms = now;
    const bool resample = now - s_last_hist_ms >= 60000;   // slide the 24 h window
    if (resample) s_last_hist_ms = now;
    dirty |= poll_state(resample);
  }
  if (now - s_last_tick_ms >= 1000) {
    s_last_tick_ms = now;
    dirty |= DIRTY_TICK;
  }

  if (dirty & DIRTY_CFG) {
    display_set_flip(g_ui.cfg.flip);
    update_dots();
  }
  if (dirty & (DIRTY_SYS | DIRTY_CFG)) {
    // AP / setup mode forces the System page (setup variant); leaving AP mode returns to overview.
    if (g_ui.sys.ap_mode != s_ap_shown) {
      s_ap_shown = g_ui.sys.ap_mode;
      s_nav_lock_until = 0;
      ui_goto(s_ap_shown ? PAGE_SYSTEM : PAGE_OVERVIEW, +1, true);
      dirty = 0;
    }
    if ((s_page == PAGE_CLAUDE || s_page == PAGE_CODEX) && !page_enabled(s_page, false))
      ui_goto(PAGE_OVERVIEW, -1);
  }
  if (dirty) {
    if (dirty & (DIRTY_TICK | DIRTY_SYS | DIRTY_CFG | DIRTY_WX | DIRTY_Q0 | DIRTY_Q1)) update_topbar();
    page_update(dirty);
  }

  // Auto-rotate (paused for 60 s after any touch, never in setup mode)
  const UiCfg& c = g_ui.cfg;
  if (c.rotate && c.rotate_sec >= 3 && !g_ui.sys.ap_mode && lv_disp_get_inactive_time(NULL) > 60000 &&
      now - s_last_nav_ms >= (uint32_t)c.rotate_sec * 1000u) {
    PageId n = s_page == PAGE_SYSTEM ? PAGE_OVERVIEW : next_page(s_page, +1, true);
    if (n != s_page) ui_goto(n, +1);
    else s_last_nav_ms = now;
  }

  update_ota();
  lv_timer_handler();
}
