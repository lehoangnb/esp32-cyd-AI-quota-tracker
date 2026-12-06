// Page 5 — System (device info, WebUI QR, brightness, actions) or, in AP mode, the WiFi setup guide. W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_auth.h"
#include "../display/display.h"
#include "../display/display_port.h"
#include "../web/web_auth.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <string.h>

namespace {
enum { R_WIFI, R_IP, R_SIGNAL, R_UPTIME, R_HEAP, R_UIMEM, R_CLOCK, R_FW, R_N };

struct SystemWidgets {
  bool      ap;              // which variant was built
  lv_obj_t* row[R_N];
  lv_obj_t* qr;
  lv_obj_t* url;
  lv_obj_t* slider;
  lv_obj_t* bri_val;
  lv_obj_t* ap_ssid;
  char      qr_text[80];
  lv_obj_t* pw_lbl;
  lv_obj_t* theme_lbl;
  uint32_t  pw_armed;       // millis() of the first tap, 0 = idle
};
SystemWidgets& W = ui_widgets<SystemWidgets>();

void set_qr(const char* txt) {
  if (!W.qr || strcmp(W.qr_text, txt) == 0) return;
  strlcpy(W.qr_text, txt, sizeof(W.qr_text));
  lv_qrcode_update(W.qr, txt, strlen(txt));
}

lv_obj_t* make_qr(lv_obj_t* parent, lv_coord_t size) {
  return ui_login_qr(parent, size);
}

void slider_cb(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target(e);
  const int v = lv_slider_get_value(s);
  char b[8];
  snprintf(b, sizeof(b), "%d%%", v);
  ui_set_text(W.bri_val, b);
  if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
    display_set_brightness((uint8_t)v);
  } else {  // released: persist into the active slot (night inside the auto-dim window, else day);
            // main.cpp owns the auto-dim policy and re-reads the config
    JsonDocument doc;
    state_lock();
    doc["display"][config_is_night() ? "night_brightness" : "brightness"] = v;
    config_merge_json(doc.as<JsonVariantConst>());
    config_save();
    state_unlock();
  }
}

const char* theme_name(uint8_t t) {
  return t == 1 ? tr("Theme: Light", "Nền: Sáng") : t == 2 ? tr("Theme: Auto", "Nền: Tự động") : tr("Theme: Dark", "Nền: Tối");
}

// Cycles dark -> light -> auto and persists display.theme; ui_loop swaps the palette and
// rebuilds this page on the next config poll (never inside this callback).
void theme_cb(lv_event_t*) {
  static const char* const VAL[3] = {"dark", "light", "auto"};
  const uint8_t next = (uint8_t)((g_ui.cfg.theme + 1) % 3);
  ui_set_text(W.theme_lbl, theme_name(next));
  JsonDocument doc;
  doc["display"]["theme"] = VAL[next];
  state_lock();
  config_merge_json(doc.as<JsonVariantConst>());
  config_save();
  state_unlock();
}

void refresh_cb(lv_event_t*) {
  state_lock();
  g_state.req_refresh = true;
  state_unlock();
}

void calib_cb(lv_event_t*) { ui_request_calibration(); }

// Recovery for a forgotten WebUI password: physical access, two taps to confirm.
void pw_reset_cb(lv_event_t*) {
  if (!W.pw_armed) {
    W.pw_armed = millis() | 1;
    ui_set_text(W.pw_lbl, tr("Confirm?", "Chắc chưa?"));
    return;
  }
  W.pw_armed = 0;
  web_auth_reset();
  ui_set_text(W.pw_lbl, tr("Cleared", "Đã xoá"));
}

lv_obj_t* make_btn(lv_obj_t* parent, const char* txt, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_event_cb_t cb) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, 32);
  lv_obj_set_style_bg_color(b, C_TRACK, 0);
  lv_obj_set_style_bg_color(b, C_BORDER, LV_STATE_PRESSED);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t* l = ui_label(b, FONT_14, C_TEXT, txt);
  lv_obj_center(l);
  return b;
}

void build_setup(lv_obj_t* scr) {
  lv_obj_t* a = ui_card(scr, 8, 38, 300, 262);
  lv_obj_t* t = ui_label(a, FONT_28, C_WEATHER, tr("WiFi setup", "Cài đặt WiFi"));
  lv_obj_set_pos(t, 16, 10);
  lv_obj_t* l = ui_label(a, FONT_14, C_DIM, tr("1  Join this WiFi network:", "1  Kết nối mạng WiFi này:"));
  lv_obj_set_pos(l, 16, 54);
  W.ap_ssid = ui_label(a, FONT_20, C_TEXT, "AIQ-Setup");
  lv_obj_set_pos(W.ap_ssid, 36, 74);
  l = ui_label(a, FONT_12, C_MUTED, tr("Open network - no password", "Mạng mở - không mật khẩu"));
  lv_obj_set_pos(l, 36, 98);
  l = ui_label(a, FONT_14, C_DIM, tr("2  Open in your browser:", "2  Mở trên trình duyệt:"));
  lv_obj_set_pos(l, 16, 124);
  l = ui_label(a, FONT_20, C_WEATHER, "http://192.168.4.1");
  lv_obj_set_pos(l, 36, 144);
  l = ui_label(a, FONT_12, C_MUTED, tr("(most phones open it automatically)", "(đa số điện thoại tự mở trang)"));
  lv_obj_set_pos(l, 36, 168);
  l = ui_label(a, FONT_14, C_DIM, tr("3  Enter your WiFi + settings and press Save. The device restarts.", "3  Nhập WiFi + cài đặt rồi nhấn Lưu. Thiết bị sẽ khởi động lại."));
  lv_obj_set_width(l, 268);
  lv_obj_set_pos(l, 16, 192);

  lv_obj_t* b = ui_card(scr, 316, 38, 156, 262);
  W.qr = make_qr(b, 118);
  lv_obj_align(W.qr, LV_ALIGN_TOP_MID, 0, 16);
  l = ui_label(b, FONT_14, C_TEXT, tr("Scan to join", "Quét để kết nối"));
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 158);
  l = ui_label(b, FONT_12, C_DIM, tr("then open\n192.168.4.1", "rồi mở\n192.168.4.1"));
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 182);
}

void build_normal(lv_obj_t* scr) {
  lv_obj_t* a = ui_card(scr, 8, 38, 300, 168);
  const char* const CAP[R_N] = {"WiFi", tr("IP address", "Địa chỉ IP"), tr("Signal", "Tín hiệu"), tr("Uptime", "Đã chạy"),
                                tr("Free heap", "RAM trống"), tr("UI memory", "Bộ nhớ UI"), tr("Clock", "Đồng hồ"), "Firmware"};
  for (int i = 0; i < R_N; i++) {
    const lv_coord_t y = 8 + i * 19;
    lv_obj_t* c = ui_label(a, FONT_12, C_MUTED, CAP[i]);
    lv_obj_set_pos(c, 12, y + 2);
    W.row[i] = ui_label(a, FONT_14, C_TEXT, "--");
    lv_obj_set_pos(W.row[i], 92, y);
    lv_obj_set_width(W.row[i], 200);
    lv_label_set_long_mode(W.row[i], LV_LABEL_LONG_DOT);
  }

  lv_obj_t* b = ui_card(scr, 316, 38, 156, 168);
  W.qr = make_qr(b, 100);
  lv_obj_align(W.qr, LV_ALIGN_TOP_MID, 0, 10);
  lv_obj_t* l = ui_label(b, FONT_12, C_DIM, tr("Open WebUI", "Mở WebUI"));
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 122);
  W.url = ui_label(b, FONT_12, C_WEATHER, "");
  lv_obj_set_width(W.url, 146);
  lv_obj_set_style_text_align(W.url, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(W.url, LV_LABEL_LONG_DOT);
  lv_obj_align(W.url, LV_ALIGN_TOP_MID, 0, 140);

  lv_obj_t* c = ui_card(scr, 8, 212, 464, 88);
  l = ui_label(c, FONT_14, C_TEXT, tr(LV_SYMBOL_IMAGE "  Brightness", LV_SYMBOL_IMAGE "  Độ sáng"));
  lv_obj_set_pos(l, 12, 10);
  W.slider = lv_slider_create(c);
  lv_obj_set_pos(W.slider, 124, 15);
  lv_obj_set_size(W.slider, 136, 8);
  lv_slider_set_range(W.slider, 5, 100);
  lv_obj_set_style_bg_color(W.slider, C_TRACK, LV_PART_MAIN);
  lv_obj_set_style_bg_color(W.slider, C_WEATHER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(W.slider, C_TEXT, LV_PART_KNOB);
  lv_obj_set_style_pad_all(W.slider, 5, LV_PART_KNOB);
  lv_obj_set_ext_click_area(W.slider, 12);
  lv_obj_clear_flag(W.slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(W.slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_add_event_cb(W.slider, slider_cb, LV_EVENT_RELEASED, NULL);
  W.bri_val = ui_label(c, FONT_14, C_DIM, "");
  lv_obj_set_pos(W.bri_val, 272, 10);
  W.theme_lbl = lv_obj_get_child(make_btn(c, theme_name(g_ui.cfg.theme), 322, 4, 130, theme_cb), 0);

  make_btn(c, tr(LV_SYMBOL_REFRESH "  Refresh now", LV_SYMBOL_REFRESH "  Làm mới"), 12, 46, 150, refresh_cb);
  if (display_touch_is_resistive()) make_btn(c, tr(LV_SYMBOL_EDIT "  Calibrate touch", LV_SYMBOL_EDIT "  Chỉnh cảm ứng"), 172, 46, 170, calib_cb);
  lv_obj_t* pw = make_btn(c, tr("Reset pwd", "Xoá mã"), 352, 46, 100, pw_reset_cb);
  W.pw_lbl = lv_obj_get_child(pw, 0);
}
}  // namespace

void page_system_build(lv_obj_t* scr) {
  new (&W) SystemWidgets{};
  W.ap = g_ui.sys.ap_mode;
  if (W.ap) build_setup(scr);
  else build_normal(scr);
}

void page_system_update(uint32_t dirty) {
  const SysInfo& s = g_ui.sys;
  char b[64];

  if (W.ap) {
    if (dirty & DIRTY_SYS) {
      ui_set_text(W.ap_ssid, s.ap_ssid[0] ? s.ap_ssid : "AIQ-Setup");
      // WiFi join QR (escape \ ; , : " per the WIFI: URI scheme)
      char esc[48];
      size_t j = 0;
      for (const char* p = s.ap_ssid[0] ? s.ap_ssid : "AIQ-Setup"; *p && j < sizeof(esc) - 2; p++) {
        if (strchr("\\;,:\"", *p)) esc[j++] = '\\';
        esc[j++] = *p;
      }
      esc[j] = 0;
      char wq[80];
      snprintf(wq, sizeof(wq), "WIFI:T:nopass;S:%s;;", esc);
      set_qr(wq);
    }
    return;
  }

  if (dirty & (DIRTY_SYS | DIRTY_CFG)) {
    if (s.wifi_connected) ui_set_text(W.row[R_WIFI], s.ssid);
    else ui_set_text(W.row[R_WIFI], tr("not connected", "chưa kết nối"));
    ui_set_text(W.row[R_IP], s.ip[0] ? s.ip : "--");
    if (s.wifi_connected) {
      const char* q = s.rssi > -60 ? tr("excellent", "rất tốt") : s.rssi > -70 ? tr("good", "tốt") : s.rssi > -80 ? tr("fair", "khá") : tr("weak", "yếu");
      snprintf(b, sizeof(b), "%d dBm  (%s)", s.rssi, q);
    } else {
      snprintf(b, sizeof(b), "--");
    }
    ui_set_text(W.row[R_SIGNAL], b);
    ui_set_color(W.row[R_SIGNAL], !s.wifi_connected ? C_MUTED : s.rssi > -70 ? C_TEXT : s.rssi > -80 ? C_WARN : C_CRIT);
    snprintf(b, sizeof(b), "%s  (%s)", FW_VERSION, g_ui.cfg.device_name);
    ui_set_text(W.row[R_FW], b);
    if (s.ip[0]) {
      snprintf(b, sizeof(b), "http://%s", s.ip);
      ui_set_text(W.url, b);
      set_qr(b);
    } else {
      ui_set_text(W.url, tr("no network", "không có mạng"));
    }
    if (!lv_obj_has_state(W.slider, LV_STATE_PRESSED)) {
      const uint8_t v = display_get_brightness();
      lv_slider_set_value(W.slider, v < 5 ? 5 : v, LV_ANIM_OFF);
      snprintf(b, sizeof(b), "%u%%", v);
      ui_set_text(W.bri_val, b);
    }
    ui_set_text(W.theme_lbl, theme_name(g_ui.cfg.theme));
  }

  if (dirty & DIRTY_TICK) {
    if (W.pw_armed && millis() - W.pw_armed > 4000) {
      W.pw_armed = 0;
      ui_set_text(W.pw_lbl, tr("Reset pwd", "Xoá mã"));
    }
    const uint32_t up = millis() / 1000;
    char d[24];
    fmt_dur(d, sizeof(d), (int32_t)up);
    ui_set_text(W.row[R_UPTIME], up < 60 ? "<1m" : d);
    snprintf(b, sizeof(b), tr("%u KB  (min %u KB)", "%u KB  (thấp nhất %u KB)"), (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMinFreeHeap() / 1024));
    ui_set_text(W.row[R_HEAP], b);
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    snprintf(b, sizeof(b), tr("LVGL %u%% used, frag %u%%", "LVGL %u%%, phân mảnh %u%%"), m.used_pct, m.frag_pct);
    ui_set_text(W.row[R_UIMEM], b);
    if (s.time_synced) {
      char hm[8];
      fmt_hhmm(hm, sizeof(hm), ui_now());
      snprintf(b, sizeof(b), tr("NTP synced  %s", "Đã đồng bộ NTP  %s"), hm);
      ui_set_text(W.row[R_CLOCK], b);
    } else {
      ui_set_text(W.row[R_CLOCK], tr("not synced", "chưa đồng bộ"));
    }
  }
}
