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
alignas(8) uint8_t g_ui_widgets[UI_WIDGET_BYTES];

namespace {
UiPage   s_pages[UI_MAX_PAGES];
uint8_t  s_page = 0, s_page_n = 0;
char     s_account_id[ACC_ID_LEN] = "";
bool     s_pages_pending = false;
bool     s_have_page = false;
uint32_t s_nav_lock_until = 0;
uint32_t s_last_nav_ms = 0;
uint32_t s_last_poll_ms = 0;
uint32_t s_last_tick_ms = 0;
bool     s_ap_shown = false;
bool     s_vi_shown = true;
bool     s_req_calibrate = false;

uint32_t r_wx = ~0u, r_acc[MAX_ACCOUNTS], r_accounts = ~0u, r_sys = ~0u, r_cfg = ~0u;

lv_obj_t* s_bar;
lv_obj_t* s_time;
lv_obj_t* s_date;
lv_obj_t* s_title;
lv_obj_t* s_city;
lv_obj_t* s_wifi;
lv_obj_t* s_alert;
lv_obj_t* s_dots_box;
lv_obj_t* s_dots[UI_MAX_DOTS];
lv_obj_t* s_page_number;
lv_obj_t* s_lock;        // top-bar toggle: two opposite arrows (auto-rotate); slashed = page held
lv_obj_t* s_lock_icon;
lv_obj_t* s_lock_slash;

lv_color_t page_color(const UiPage& p) {
  if (p.kind == PAGE_ACCOUNT)
    return g_ui.acc[p.slot].provider == PROV_CLAUDE ? C_CLAUDE : C_CODEX;
  return p.kind == PAGE_WEATHER ? C_WEATHER : C_DIM;
}

// display.theme "auto": light between today's sunrise and sunset (forecast data), else the
// current-conditions is_day flag; light until the first weather fetch.
bool want_light() {
  if (g_ui.cfg.theme == 1) return true;
  if (g_ui.cfg.theme != 2) return false;
  const WeatherData& w = g_ui.wx;
  const uint32_t now = ui_now();
  if (now) {
    for (int i = 0; i < w.daily_n; i++) {
      const WxDaily& d = w.daily[i];
      if (d.sunrise && d.sunset && now >= d.t && now < d.t + 86400u) return now >= d.sunrise && now < d.sunset;
    }
  }
  return w.ok ? w.is_day : true;
}

// ---------------------------------------------------------------------------------------------
// State snapshot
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
  u.vi = c.display.vi;
  u.theme = c.display.theme == "light" ? 1 : c.display.theme == "auto" ? 2 : 0;
  u.acc_slide = c.display.acc_slide;
  u.acc_slide_sec = c.display.acc_slide_sec;
  strlcpy(u.city, c.city.c_str(), sizeof(u.city));
  strlcpy(u.device_name, c.device_name.c_str(), sizeof(u.device_name));
}

uint32_t poll_state() {
  uint32_t d = 0;
  StateGuard guard;
  const bool first = r_cfg == ~0u;
  const bool cfg_changed = g_state.rev_config != r_cfg;
  const bool list_changed = first || g_state.rev_accounts != r_accounts;
  if (cfg_changed) {
    r_cfg = g_state.rev_config;
    copy_cfg();
    d |= DIRTY_CFG;
  }
  if (list_changed || cfg_changed) {
    r_accounts = g_state.rev_accounts;
    const AppConfig& c = config_get();
    g_ui.account_n = c.account_n;
    for (int slot = 0; slot < MAX_ACCOUNTS; ++slot) {
      AccountView& a = g_ui.acc[slot];
      if (slot < c.account_n) {
        const AccountCfg& ac = c.accounts[slot];
        strlcpy(a.id, ac.id, sizeof(a.id));
        strlcpy(a.label, ac.label, sizeof(a.label));
        a.provider = ac.provider;
        a.mode = ac.mode;
        a.enabled = ac.enabled;
      } else {
        a = AccountView();
      }
    }
    d |= DIRTY_ACCLIST;
  }
  if (g_state.rev_weather != r_wx) {
    r_wx = g_state.rev_weather;
    g_ui.wx = g_state.weather;
    d |= DIRTY_WX;
  }
  bool login_changed = list_changed || g_ui.login.slot != g_state.login.slot;
  for (int slot = 0; slot < g_ui.account_n; slot++) {
    const uint32_t rev = g_state.acc[slot].rev;
    const bool changed = list_changed || rev != r_acc[slot];
    if (changed) {
      r_acc[slot] = rev;
      g_ui.acc[slot].quota = g_state.acc[slot].quota;
      g_ui.acc[slot].auth = g_state.acc[slot].auth;
      g_ui.acc[slot].tokens = g_state.acc[slot].tokens;
      g_ui.acc[slot].plan = g_state.acc[slot].plan;
      login_changed = true; // pending fields bump their owner's account revision
      d |= DIRTY_ACC;
    }
  }
  if (login_changed) {
    g_ui.login = g_state.login;
    d |= DIRTY_ACC;
  }
  if (g_state.rev_sys != r_sys) {
    r_sys = g_state.rev_sys;
    g_ui.sys = g_state.sys;
    d |= DIRTY_SYS;
  }
  g_ui.ota_active = g_state.ota_active;
  g_ui.ota_pct = g_state.ota_pct;
  return d;
}

// ---------------------------------------------------------------------------------------------
// Pages: only descriptors are retained; LVGL screens still exist only during navigation.
uint8_t page_index(PageKind kind) {
  for (uint8_t i = 0; i < s_page_n; ++i) if (s_pages[i].kind == kind) return i;
  return 0;
}

// Preserve the visible account by stable id, never by its previous slot number.
bool rebuild_pages() {
  const UiPage old = s_have_page ? s_pages[s_page] : UiPage{PAGE_OVERVIEW, -1};
  s_page_n = 0;
  s_pages[s_page_n++] = {PAGE_OVERVIEW, -1};
  for (uint8_t slot = 0; slot < g_ui.account_n; ++slot)
    if (g_ui.acc[slot].enabled) s_pages[s_page_n++] = {PAGE_ACCOUNT, (int8_t)slot};
  s_pages[s_page_n++] = {PAGE_WEATHER, -1};
  s_pages[s_page_n++] = {PAGE_SYSTEM, -1};
  uint8_t target = 0;
  if (old.kind == PAGE_ACCOUNT) {
    for (uint8_t i = 1; i < s_page_n; ++i)
      if (s_pages[i].kind == PAGE_ACCOUNT && !strcmp(g_ui.acc[s_pages[i].slot].id, s_account_id))
        target = i;
  } else target = page_index(old.kind);
  const bool rebuild = s_have_page && (old.kind != s_pages[target].kind || old.slot != s_pages[target].slot);
  s_page = target;
  return rebuild;
}

uint8_t next_page(uint8_t cur, int dir, bool for_rotation) {
  int p = cur;
  for (int i = 0; i < s_page_n; i++) {
    p = (p + dir + s_page_n) % s_page_n;
    if (!for_rotation || s_pages[p].kind != PAGE_SYSTEM) return p;
  }
  return cur;
}

void page_build(uint8_t index, lv_obj_t* scr) {
  const UiPage& p = s_pages[index];
  switch (p.kind) {
    case PAGE_OVERVIEW: page_overview_build(scr); break;
    case PAGE_ACCOUNT:  page_quota_build(scr, p.slot); break;
    case PAGE_WEATHER:  page_weather_build(scr); break;
    case PAGE_SYSTEM:   page_system_build(scr); break;
  }
}

void page_update(uint32_t dirty) {
  if (!s_have_page) return;
  switch (s_pages[s_page].kind) {
    case PAGE_OVERVIEW: page_overview_update(dirty); break;
    case PAGE_ACCOUNT:  page_quota_update(dirty); break;
    case PAGE_WEATHER:  page_weather_update(dirty); break;
    case PAGE_SYSTEM:   page_system_update(dirty); break;
  }
}

void gesture_cb(lv_event_t*) {
  if (s_pages_pending) return;
  lv_indev_t* in = lv_indev_get_act();
  if (!in) return;
  const lv_dir_t d = lv_indev_get_gesture_dir(in);
  if (d == LV_DIR_LEFT) ui_goto(next_page(s_page, +1, false), +1);
  else if (d == LV_DIR_RIGHT) ui_goto(next_page(s_page, -1, false), -1);
  else if (s_pages[s_page].kind == PAGE_OVERVIEW) {
    // Cards/labels bubble gestures to the screen. Only the right column consumes vertical ones.
    lv_point_t point;
    lv_indev_get_point(in, &point);
    if (point.x < 192 || point.y < 38 || point.y > 300 || !page_overview_swipe(d)) return;
  } else return;
  lv_indev_wait_release(in);
}

// ---------------------------------------------------------------------------------------------
// Top bar + dots
void dot_click_cb(lv_event_t* e) {
  uint8_t p = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
  ui_goto(p, p > s_page ? +1 : -1);
}

void bar_long_press_cb(lv_event_t*) {
  ui_goto(page_index(PAGE_SYSTEM), +1);
}

// Auto-rotate toggle: loop symbol (two opposite arrows); locked adds a diagonal strike-through.
void update_lock() {
  const bool locked = !g_ui.cfg.rotate;   // mirrors display.rotate_screens (web UI "auto switch screens")
  const lv_color_t c = locked ? C_WARN : C_DIM;
  ui_set_color(s_lock_icon, c);
  lv_obj_set_style_line_color(s_lock_slash, c, 0);
  if (locked) lv_obj_clear_flag(s_lock_slash, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_lock_slash, LV_OBJ_FLAG_HIDDEN);
}

// Toggles display.rotate_screens and persists it, same as the web UI setting.
void lock_click_cb(lv_event_t*) {
  const bool rotate = !g_ui.cfg.rotate;
  g_ui.cfg.rotate = rotate;   // optimistic; ui_loop re-reads the config on the next poll
  s_last_nav_ms = millis();   // restart the rotation timer
  update_lock();
  JsonDocument doc;
  doc["display"]["rotate_screens"] = rotate;
  state_lock();
  config_merge_json(doc.as<JsonVariantConst>());
  config_save();
  state_unlock();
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
  lv_obj_set_pos(s_title, 160, 10);
  lv_obj_set_width(s_title, 244);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);

  s_lock = lv_obj_create(s_bar);
  lv_obj_remove_style_all(s_lock);
  lv_obj_set_size(s_lock, 22, 20);
  lv_obj_set_pos(s_lock, 300, 7);   // moved next to the page title by update_dots()
  lv_obj_clear_flag(s_lock, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_lock, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_lock, 12);
  lv_obj_add_event_cb(s_lock, lock_click_cb, LV_EVENT_CLICKED, NULL);
  s_lock_icon = ui_label(s_lock, FONT_16, C_DIM, LV_SYMBOL_LOOP);
  lv_obj_align(s_lock_icon, LV_ALIGN_CENTER, 0, 0);
  static const lv_point_t slash_pts[2] = {{3, 1}, {19, 19}};
  s_lock_slash = lv_line_create(s_lock);
  lv_line_set_points(s_lock_slash, slash_pts, 2);
  lv_obj_set_style_line_width(s_lock_slash, 2, 0);
  lv_obj_set_style_line_rounded(s_lock_slash, true, 0);
  lv_obj_clear_flag(s_lock_slash, LV_OBJ_FLAG_CLICKABLE);
  update_lock();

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
  for (int i = 0; i < UI_MAX_DOTS; i++) {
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
  s_page_number = ui_label(s_dots_box, FONT_12, C_DIM, "");
}

// Overlay labels keep their build-time colours; refresh them after a palette swap.
void restyle_overlay() {
  ui_set_color(s_time, C_TEXT);
  ui_set_color(s_date, C_DIM);
  ui_set_color(s_city, C_DIM);
  ui_set_color(s_alert, C_WARN);
  ui_set_color(s_page_number, C_DIM);
  update_lock();
}

void update_dots() {
  const bool numbered = s_page_n > UI_MAX_DOTS;
  for (int i = 0; i < UI_MAX_DOTS; i++) {
    lv_obj_t* d = s_dots[i];
    if (numbered || i >= s_page_n) { lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN); continue; }
    lv_obj_clear_flag(d, LV_OBJ_FLAG_HIDDEN);
    const bool act = i == s_page;
    lv_obj_set_width(d, act ? 20 : 6);
    lv_obj_set_style_bg_color(d, act ? page_color(s_pages[i]) : C_MUTED, 0);
    if (act && s_pages[i].kind == PAGE_OVERVIEW) lv_obj_set_style_bg_color(d, C_TEXT, 0);
  }
  if (numbered) {
    char b[16];
    snprintf(b, sizeof(b), "%u/%u", s_page + 1, s_page_n);
    ui_set_text(s_page_number, b);
    lv_obj_clear_flag(s_page_number, LV_OBJ_FLAG_HIDDEN);
  } else lv_obj_add_flag(s_page_number, LV_OBJ_FLAG_HIDDEN);
  const UiPage& p = s_pages[s_page];
  char title[40];
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_CLIP);
  if (p.kind == PAGE_ACCOUNT) {
    const AccountView& a = g_ui.acc[p.slot];
    snprintf(title, sizeof(title), "%s%s%s", ui_provider_name(a.provider), a.label[0] ? " - " : "", a.label);
    lv_obj_set_style_text_font(s_title, FONT_14, 0);
    lv_obj_set_pos(s_title, 84, 10);
    lv_obj_set_width(s_title, 336);
    lv_obj_add_flag(s_date, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_alert, LV_ALIGN_TOP_RIGHT, -40, 9);
    lv_obj_add_flag(s_city, LV_OBJ_FLAG_HIDDEN);
  } else {
    strlcpy(title, p.kind == PAGE_OVERVIEW ? tr("Overview", "Tổng quan") : p.kind == PAGE_WEATHER ? tr("Weather", "Thời tiết") :
            g_ui.sys.ap_mode ? tr("Setup", "Cài đặt") : tr("System", "Hệ thống"), sizeof(title));
    lv_obj_set_style_text_font(s_title, FONT_14, 0);
    lv_obj_clear_flag(s_date, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(s_title, 190, 10);
    lv_obj_set_width(s_title, 116);
    lv_obj_align(s_alert, LV_ALIGN_TOP_RIGHT, -146, 9);
    lv_obj_clear_flag(s_city, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_update_layout(s_title);
  ui_set_text(s_title, title);
  ui_set_color(s_title, page_color(p));
  // Padlock sits right after the title text.
  lv_point_t sz;
  lv_txt_get_size(&sz, title, FONT_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const int tx = p.kind == PAGE_ACCOUNT ? 84 : 190;
  lv_obj_set_pos(s_lock, LV_MIN(tx + sz.x + 12, p.kind == PAGE_ACCOUNT ? 390 : 300), 7);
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
    if (g_ui.cfg.vi) snprintf(b, sizeof(b), "%s, %02d/%02d", fmt_wday(now - 12 * 3600), tm.tm_mday, tm.tm_mon + 1);
    else strftime(b, sizeof(b), "%a, %d %b", &tm);
    ui_set_text(s_date, b);
  } else {
    ui_set_text(s_time, "--:--");
    ui_set_text(s_date, g_ui.sys.wifi_connected ? tr("syncing time", "đang đồng bộ") : "");
  }
  lv_obj_align_to(s_date, s_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -3);

  const SysInfo& s = g_ui.sys;
  if (s.ap_mode) {
    ui_set_text(s_wifi, LV_SYMBOL_WIFI);
    ui_set_color(s_wifi, C_WEATHER);
    ui_set_text(s_city, tr("Setup mode", "Chế độ cài đặt"));
  } else {
    ui_set_text(s_wifi, LV_SYMBOL_WIFI);
    lv_color_t c = !s.wifi_connected ? C_MUTED : s.rssi > -60 ? C_TEXT : s.rssi > -75 ? C_WARN : C_CRIT;
    ui_set_color(s_wifi, c);
    ui_set_text(s_city, s.wifi_connected ? g_ui.cfg.city : tr("offline", "mất mạng"));
  }
  // alert: any provider error/critical usage or weather error
  bool alert = g_ui.wx.error[0] != 0;
  bool crit = false;
  for (int slot = 0; slot < g_ui.account_n; slot++) {
    if (!g_ui.acc[slot].enabled) continue;
    const QuotaData& q = g_ui.acc[slot].quota;
    if (g_ui.acc[slot].auth.state == AUTH_S_ERROR) alert = true;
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
  if (!g_ui.ota_active) {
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
    lv_obj_align(ui_label(box, FONT_20, C_TEXT, tr("Updating firmware", "Đang cập nhật firmware")), LV_ALIGN_CENTER, 0, -44);
    bar = ui_bar(box, 320, 10);
    lv_obj_align(bar, LV_ALIGN_CENTER, 0, 0);
    pct = ui_label(box, FONT_14, C_DIM, "");
    lv_obj_align(ui_label(box, FONT_12, C_MUTED, tr("Do not power off", "Không được tắt nguồn")), LV_ALIGN_CENTER, 0, 66);
  }
  const uint8_t p = g_ui.ota_pct;
  char b[8];
  snprintf(b, sizeof(b), "%u%%", p);
  ui_set_text(pct, b);
  lv_obj_align(pct, LV_ALIGN_CENTER, 0, 30);
  ui_bar_set(bar, p, C_WEATHER);
}
#if defined(AIQ_PERF_DRAW) && AIQ_PERF_DRAW
// Per-widget-kind draw profiler (-DAIQ_PERF_DRAW=1; adds 2 event callbacks per object, so it
// needs a bigger LV_MEM_SIZE than the normal build): time from DRAW_MAIN_BEGIN to DRAW_MAIN_END of each object
// (its own background/border/arc/text, children excluded), summed per kind, printed once a second.
enum { PK_SCREEN, PK_GRAD, PK_OBJ, PK_LABEL, PK_ARC, PK_BAR, PK_CHART, PK_OTHER, PK_N };
const char* const PK_NAME[PK_N] = {"screen", "card", "obj", "label", "arc", "bar", "chart", "other"};
uint32_t s_pk_us[PK_N], s_pk_n[PK_N], s_pk_t0;

uint8_t perf_kind(lv_obj_t* o) {
  if (!lv_obj_get_parent(o)) return PK_SCREEN;
  if (lv_obj_check_type(o, &lv_label_class)) return PK_LABEL;
  if (lv_obj_check_type(o, &lv_arc_class)) return PK_ARC;
  if (lv_obj_check_type(o, &lv_bar_class)) return PK_BAR;
  if (lv_obj_check_type(o, &lv_chart_class)) return PK_CHART;
  if (lv_obj_check_type(o, &lv_obj_class))
    return lv_obj_get_style_radius(o, 0) == 12 ? PK_GRAD : PK_OBJ;
  return PK_OTHER;
}

void perf_draw_begin(lv_event_t*) { s_pk_t0 = micros(); }
void perf_draw_end(lv_event_t* e) {
  const uint8_t k = perf_kind(lv_event_get_target(e));
  s_pk_us[k] += micros() - s_pk_t0;
  s_pk_n[k]++;
}

void perf_attach(lv_obj_t* o) {
  lv_obj_add_event_cb(o, perf_draw_begin, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
  lv_obj_add_event_cb(o, perf_draw_end, LV_EVENT_DRAW_MAIN_END, NULL);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); i++) perf_attach(lv_obj_get_child(o, i));
}

void perf_report() {
  static uint32_t t0 = 0;
  const uint32_t now = millis();
  if (now - t0 < 1000) return;
  t0 = now;
  uint32_t total = 0;
  for (int k = 0; k < PK_N; k++) total += s_pk_us[k];
  if (total < 2000) { memset(s_pk_us, 0, sizeof(s_pk_us)); memset(s_pk_n, 0, sizeof(s_pk_n)); return; }
  char line[200];
  int n = snprintf(line, sizeof(line), "[draw] page=%u", s_page);
  for (int k = 0; k < PK_N; k++)
    if (s_pk_n[k]) n += snprintf(line + n, sizeof(line) - n, " %s=%ums/%u", PK_NAME[k], s_pk_us[k] / 1000, s_pk_n[k]);
  Serial.println(line);
  memset(s_pk_us, 0, sizeof(s_pk_us));
  memset(s_pk_n, 0, sizeof(s_pk_n));
}
#endif
}  // namespace

// ---------------------------------------------------------------------------------------------
const char* ui_provider_name(Provider p) { return p == PROV_CLAUDE ? "Claude" : "Codex"; }

void ui_request_calibration() { s_req_calibrate = true; }

bool ui_page_locked() { return !g_ui.cfg.rotate; }

void ui_goto(uint8_t id, int dir, bool force) {
  if (id >= s_page_n || (s_pages_pending && !force)) return;
  if (s_have_page && id == s_page && !force) return;
  const uint32_t now = millis();
  if (s_have_page && (int32_t)(now - s_nav_lock_until) < 0) return;   // slide still running

  lv_obj_t* scr = ui_screen_create();
  lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);
  s_page = id;
  const UiPage& page = s_pages[id];
  strlcpy(s_account_id, page.kind == PAGE_ACCOUNT ? g_ui.acc[page.slot].id : "", sizeof(s_account_id));
  page_build(id, scr);
  const bool first = !s_have_page;
  s_have_page = true;
  page_update(DIRTY_ALL);
#if defined(AIQ_PERF_DRAW) && AIQ_PERF_DRAW
  perf_attach(scr);
  if (first) perf_attach(lv_layer_top());
#endif

  bool hw_slide = false;
  if (first || force) {
    display_slide_abort();
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);   // instant, deletes old screen
  } else {
    // Hardware-scroll slide: load instantly (old screen deleted now), the panel scrolls the old
    // pixels out while LVGL renders only the incoming strips. Fallback: LVGL's full-redraw slide.
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
    hw_slide = true;
  }
  s_last_nav_ms = now;
  update_dots();
  if (hw_slide) {
    if (display_slide_begin(dir)) {
      s_nav_lock_until = now + display_slide_ms() + 40;
    } else {
      s_nav_lock_until = now;   // instant switch already happened
    }
  }
}

uint8_t ui_page_count() { return s_page_n; }
void ui_show_page(uint8_t index) { if (index < s_page_n) ui_goto(index, +1, true); }

void ui_init() {
  theme_init();
  poll_state();
  theme_apply(want_light());
  rebuild_pages();
  build_overlay();
  update_topbar();
  s_ap_shown = g_ui.sys.ap_mode;
  s_vi_shown = g_ui.cfg.vi;
  ui_goto(page_index(g_ui.sys.ap_mode ? PAGE_SYSTEM : PAGE_OVERVIEW), +1);
  s_last_poll_ms = s_last_tick_ms = millis();
}

uint32_t ui_loop() {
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
    dirty |= poll_state();
  }
  if (now - s_last_tick_ms >= 1000) {
    s_last_tick_ms = now;
    dirty |= DIRTY_TICK;
  }

  if (dirty & DIRTY_CFG) { display_set_flip(g_ui.cfg.flip); update_lock(); }
  if (dirty & DIRTY_ACCLIST) s_pages_pending = true;
  // Never interrupt lv_scr_load_anim: its outgoing screen owns objects until auto-delete.
  if (s_pages_pending && (int32_t)(now - s_nav_lock_until) >= 0) {
    s_pages_pending = false;
    if (rebuild_pages()) ui_goto(s_page, +1, true);
    dirty = DIRTY_ALL;
    update_dots();
  }
  if (!s_pages_pending && g_ui.sys.ap_mode != s_ap_shown &&
      (int32_t)(now - s_nav_lock_until) >= 0) {
    s_ap_shown = g_ui.sys.ap_mode;
    ui_goto(page_index(s_ap_shown ? PAGE_SYSTEM : PAGE_OVERVIEW), +1, true);
    dirty = DIRTY_ALL;
  }
  // Static captions are set at build time, so a language change rebuilds the visible page.
  if (!s_pages_pending && g_ui.cfg.vi != s_vi_shown && (int32_t)(now - s_nav_lock_until) >= 0) {
    s_vi_shown = g_ui.cfg.vi;
    ui_goto(s_page, +1, true);
    dirty = DIRTY_ALL;
  }
  // Theme swap: new palette, then rebuild the visible page (colours are set at build time).
  if (!s_pages_pending && (dirty & (DIRTY_CFG | DIRTY_WX | DIRTY_TICK)) && want_light() != theme_is_light() &&
      (int32_t)(now - s_nav_lock_until) >= 0) {
    theme_apply(!theme_is_light());
    restyle_overlay();
    ui_goto(s_page, +1, true);
    update_dots();
    dirty = DIRTY_ALL;
  }
  if (dirty && !s_pages_pending) {
    if (dirty & (DIRTY_TICK | DIRTY_SYS | DIRTY_CFG | DIRTY_WX | DIRTY_ACC | DIRTY_ACCLIST)) update_topbar();
    page_update(dirty);
  }
  if (!s_pages_pending && s_pages[s_page].kind == PAGE_OVERVIEW) page_overview_loop();

  // Auto-rotate (paused for 60 s after any touch, never in setup mode, never when turned off)
  const UiCfg& c = g_ui.cfg;
  if (!s_pages_pending && c.rotate && c.rotate_sec >= 3 && !g_ui.sys.ap_mode && lv_disp_get_inactive_time(NULL) > 60000 &&
      now - s_last_nav_ms >= (uint32_t)c.rotate_sec * 1000u) {
    uint8_t n = s_pages[s_page].kind == PAGE_SYSTEM ? 0 : next_page(s_page, +1, true);
    if (n != s_page) ui_goto(n, +1);
    else s_last_nav_ms = now;
  }

#if defined(AIQ_PERF_DRAW) && AIQ_PERF_DRAW
  perf_report();
#endif
#if defined(AIQ_PERF_BENCH) && AIQ_PERF_BENCH
  // Benchmark: slide to the next page every 2.5 s so full-screen redraws show up in the perf log.
  static uint32_t s_bench_ms = 0;
  if (!s_pages_pending && now - s_bench_ms >= 2500) {
    s_bench_ms = now;
    ui_goto(next_page(s_page, +1, false), +1);
  }
#endif

  update_ota();
  return lv_timer_handler();
}
