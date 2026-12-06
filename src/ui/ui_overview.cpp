// Page 1 — Overview: weather card (left) + Claude / Codex quota cards (right). W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_icons.h"
#include "ui_auth.h"
#include "../display/display_port.h"
#include <math.h>
#include <ctype.h>

namespace {
struct QuotaCard {
  lv_obj_t* card;
  lv_obj_t* name;
  lv_obj_t* initials;
  lv_obj_t* plan;
  lv_obj_t* arc[2];
  lv_obj_t* val[2];
  lv_obj_t* reset[2];
  lv_obj_t* status_dot;
  lv_obj_t* status;
  lv_obj_t* mode;
  UiAuthPanel auth;
};

struct OverviewWidgets {
  lv_obj_t* icon;
  lv_obj_t* temp;
  lv_obj_t* deg;
  lv_obj_t* unit;
  lv_obj_t* cond;
  lv_obj_t* hilo;
  lv_obj_t* extra;
  lv_obj_t* fc_day[3];
  lv_obj_t* fc_icon[3];
  lv_obj_t* fc_temp[3];
  QuotaCard q[2];
  lv_obj_t* indicator;
  lv_obj_t* login_banner;
  uint8_t slots[MAX_ACCOUNTS];
  uint8_t count, pair;
  uint32_t last_slide, anim_until;
};
OverviewWidgets& W = ui_widgets<OverviewWidgets>();

lv_color_t accent(Provider p) { return p == PROV_CLAUDE ? C_CLAUDE : C_CODEX; }

void build_quota_card(QuotaCard& c, lv_obj_t* scr, lv_coord_t y) {
  c.card = ui_card(scr, 192, y, 280, 122);
  c.initials = ui_badge(c.card, C_MUTED);
  lv_obj_set_pos(c.initials, 10, 9);
  lv_obj_set_style_pad_hor(c.initials, 3, 0);
  c.name = ui_label(c.card, FONT_12, C_TEXT, "");
  lv_obj_set_pos(c.name, 48, 11);
  lv_obj_set_width(c.name, 220);
  lv_label_set_long_mode(c.name, LV_LABEL_LONG_CLIP);
  c.plan = ui_badge(c.card, C_MUTED);
  lv_obj_align(c.plan, LV_ALIGN_TOP_RIGHT, -12, 9);

  const char* const CAP[2] = {tr("5-HOUR", "5 giờ"), tr("7-DAY", "7 ngày")};
  for (int i = 0; i < 2; i++) {
    const lv_coord_t x0 = 8 + i * 136;
    c.arc[i] = ui_arc(c.card, 68, 8);
    lv_obj_set_pos(c.arc[i], x0, 32);
    c.val[i] = ui_label(c.card, FONT_16, C_TEXT, "--");
    lv_obj_set_width(c.val[i], 52);
    lv_obj_set_style_text_align(c.val[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align_to(c.val[i], c.arc[i], LV_ALIGN_CENTER, 0, 2);
    lv_obj_t* cap = ui_label(c.card, FONT_12, C_DIM, CAP[i]);
    lv_obj_set_pos(cap, x0 + 72, 38);
    c.reset[i] = ui_label(c.card, FONT_14, C_TEXT, "--");
    lv_obj_set_pos(c.reset[i], x0 + 72, 55);
    lv_obj_set_size(c.reset[i], 62, 16);       // right column ends at the card border
    lv_label_set_long_mode(c.reset[i], LV_LABEL_LONG_CLIP);
    lv_obj_t* r = ui_label(c.card, FONT_12, C_MUTED, tr("to reset", "còn lại"));
    lv_obj_set_pos(r, x0 + 72, 74);
  }
  c.status_dot = ui_dot(c.card, 6, C_MUTED);
  lv_obj_set_pos(c.status_dot, 14, 110);
  c.status = ui_label(c.card, FONT_12, C_DIM, "");
  lv_obj_set_pos(c.status, 26, 104);
  lv_obj_set_width(c.status, 190);
  lv_label_set_long_mode(c.status, LV_LABEL_LONG_DOT);
  c.mode = ui_label(c.card, FONT_12, C_MUTED, "");
  lv_obj_align(c.mode, LV_ALIGN_TOP_RIGHT, -12, 104);
  ui_auth_build(c.auth,c.card,6,30,268,72,true);
}

// First letters of two words; a single word uses its first two non-space characters.
void initials(char out[3], const char* name) {
  out[0] = out[1] = '-'; out[2] = 0;
  while (*name == ' ') ++name;
  if (!*name) return;
  out[0] = toupper((unsigned char)*name++);
  const char* second = name;
  while (*name && *name != ' ' && *name != '-' && *name != '_') ++name;
  while (*name == ' ' || *name == '-' || *name == '_') ++name;
  if (!*name) name = second;
  if (*name) out[1] = toupper((unsigned char)*name);
}

int card_slot(int card) {
  const int index = W.pair * 2 + card;
  return index < W.count ? W.slots[index] : -1;
}

void update_quota_card(QuotaCard& c, int slot, uint32_t dirty) {
  const AccountView* a = slot >= 0 ? &g_ui.acc[slot] : nullptr;
  const QuotaData* q = a ? &a->quota : nullptr;
  const lv_color_t ac = a ? accent(a->provider) : C_MUTED;
  char b[64];
  ui_auth_update(c.auth,slot,dirty);

  if (dirty & (DIRTY_ACC | DIRTY_ACCLIST | DIRTY_CFG)) {
    const char* name = a ? (a->label[0] ? a->label : ui_provider_name(a->provider)) : tr("No account", "Không có tài khoản");
    lv_point_t size;
    lv_txt_get_size(&size, name, FONT_12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int spacing = size.x > 220 ? -1 : 0; // fit even 16 wide ASCII glyphs
    lv_obj_set_style_text_letter_space(c.name, spacing, 0);
    lv_obj_set_width(c.name, 220);
    ui_set_text(c.name, name);
    ui_set_color(c.name, ac);
    char badge[3]; initials(badge, a ? name : "");
    ui_set_text(c.initials, badge);
    ui_set_color(c.initials, ac);
    lv_obj_set_style_bg_color(c.initials, ui_dim_color(ac, 90), 0);
    for (int i = 0; i < 2; i++) {
      const float pct = q ? (i ? q->seven_day.pct : q->five_hour.pct) : -1;
      ui_arc_set(c.arc[i], pct, ui_level_color(pct, ac), true);
      fmt_pct(b, sizeof(b), pct);
      ui_set_text(c.val[i], b);
      ui_set_color(c.val[i], pct >= 0 ? C_TEXT : C_MUTED);
    }
    lv_obj_set_width(c.name, 220);
    lv_obj_add_flag(c.plan, LV_OBJ_FLAG_HIDDEN);
    if (q && q->plan[0]) {
      char up[16];
      size_t i = 0;
      for (; q->plan[i] && i < sizeof(up) - 1; i++) up[i] = toupper((unsigned char)q->plan[i]);
      up[i] = 0;
      ui_set_text(c.plan, up);
      ui_set_color(c.plan, ac);
      lv_obj_set_style_bg_color(c.plan, ui_dim_color(ac, 90), 0);
      lv_obj_update_layout(c.plan);
      lv_txt_get_size(&size, name, FONT_12, spacing, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      const int available = 220 - lv_obj_get_width(c.plan) - 8;
      if (size.x <= available) {
        lv_obj_set_width(c.name, available);
        lv_obj_clear_flag(c.plan, LV_OBJ_FLAG_HIDDEN);
      }
    }
    ui_set_text(c.mode, a ? prov_mode_name(a->mode) : "");
  }

  for (int i = 0; i < 2; i++) {
    const QuotaWindow* w = q ? (i ? &q->seven_day : &q->five_hour) : nullptr;
    if (w && w->pct >= 0) fmt_reset(b, sizeof(b), w->reset, true);
    else strlcpy(b, "--", sizeof(b));
    ui_set_text(c.reset[i], b);
  }
  lv_color_t sc = C_MUTED;
  bool err = false;
  if (!q) strlcpy(b, W.count ? tr("No more accounts", "Hết tài khoản") : tr("Enable accounts in WebUI", "Bật tài khoản trên WebUI"), sizeof(b));
  else if (!q->updated && !q->error[0])
    strlcpy(b, a->mode != MODE_PUSH ? tr("Waiting for first fetch...", "Đang chờ lần tải đầu...") : tr("Waiting for bridge push...", "Đang chờ bridge gửi..."), sizeof(b));
  else if (!q->ok && q->error[0]) {
    strlcpy(b, q->error, sizeof(b)); sc = C_CRIT; err = true;
  } else {
    char ago[40]; fmt_ago(ago, sizeof(ago), q->updated);
    snprintf(b, sizeof(b), tr("Updated %s", "Cập nhật %s"), ago);
    const uint32_t now = ui_now();
    sc = (now && q->updated && now - q->updated > 1800) ? C_WARN : C_OK;
  }
  if (a && a->mode == MODE_DEVICE) {
    if (a->auth.state == AUTH_S_NONE || a->auth.state == AUTH_S_ERROR) {
      strlcpy(b, tr("Login in WebUI", "Đăng nhập trên WebUI"), sizeof(b));
      sc = a->auth.state == AUTH_S_ERROR ? C_CRIT : C_MUTED;
    } else if (g_ui.login.slot == slot) strlcpy(b, tr("Finish login in browser", "Hoàn tất trên trình duyệt"), sizeof(b));
  }
  ui_set_text(c.status, b);
  ui_set_color(c.status, err ? ui_dim_color(C_CRIT, 200) : C_DIM);
  lv_obj_set_style_bg_color(c.status_dot, sc, 0);
}

void update_pair(uint32_t dirty) {
  for (int i = 0; i < 2; ++i) update_quota_card(W.q[i], card_slot(i), dirty);
  char b[12];
  snprintf(b, sizeof(b), "%u/%u", W.pair + 1, (W.count + 1) / 2);
  ui_set_text(W.indicator, b);
  if (W.count > 2) lv_obj_clear_flag(W.indicator, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(W.indicator, LV_OBJ_FLAG_HIDDEN);
}

void slide_y(void* obj, int32_t y) { lv_obj_set_y((lv_obj_t*)obj, y); }

bool slide_pair(int dir) {
  const uint32_t now = millis();
  if (W.count <= 2 || (int32_t)(now - W.anim_until) < 0) return false;
  const uint8_t pairs = (W.count + 1) / 2;
  W.pair = (W.pair + pairs + dir) % pairs;
  W.last_slide = now;
  W.anim_until = now + 240;
  update_pair(DIRTY_ALL); // reuse every card/widget; no screen or card rebuild
  for (int i = 0; i < 2; ++i) {
    const int y = i ? 166 : 38;
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, W.q[i].card);
    lv_anim_set_exec_cb(&anim, slide_y);
    lv_anim_set_values(&anim, y + dir * 10, y);
    lv_anim_set_time(&anim, 220);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_start(&anim);
  }
  return true;
}

void rebuild_pairs() {
  W.count = W.pair = 0;
  for (uint8_t slot = 0; slot < g_ui.account_n; ++slot)
    if (g_ui.acc[slot].enabled) W.slots[W.count++] = slot;
  W.last_slide = millis(); W.anim_until = 0;
  for (int i = 0; i < 2; ++i) {
    lv_anim_del(W.q[i].card, slide_y);
    lv_obj_set_y(W.q[i].card, i ? 166 : 38);
  }
}
}  // namespace

void page_overview_build(lv_obj_t* scr) {
  new (&W) OverviewWidgets{};
  // ---- weather card ----
  lv_obj_t* wc = ui_card(scr, 8, 38, 176, 262);
  W.icon = wx_icon_create(wc, 78);
  lv_obj_align(W.icon, LV_ALIGN_TOP_MID, 0, 6);

  W.temp = ui_label(wc, FONT_48, C_TEXT, "--");
  lv_obj_align(W.temp, LV_ALIGN_TOP_MID, -10, 84);
  W.deg = ui_deg(wc, 10, 3, C_TEXT);
  W.unit = ui_label(wc, FONT_20, C_DIM, "C");

  W.cond = ui_label(wc, FONT_16, C_TEXT, "");
  lv_obj_set_width(W.cond, 164);
  lv_obj_set_style_text_align(W.cond, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(W.cond, LV_LABEL_LONG_DOT);
  lv_obj_align(W.cond, LV_ALIGN_TOP_MID, 0, 138);

  W.hilo = ui_label(wc, FONT_14, C_DIM, "");
  lv_obj_align(W.hilo, LV_ALIGN_TOP_MID, 0, 160);
  W.extra = ui_label(wc, FONT_12, C_MUTED, "");
  lv_obj_align(W.extra, LV_ALIGN_TOP_MID, 0, 180);

  ui_hline(wc, 12, 199, 152);
  for (int i = 0; i < 3; i++) {
    const lv_coord_t cx = 8 + i * 54;
    W.fc_day[i] = ui_label(wc, FONT_12, C_DIM, "---");
    lv_obj_set_width(W.fc_day[i], 52);
    lv_obj_set_style_text_align(W.fc_day[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(W.fc_day[i], cx, 204);
    W.fc_icon[i] = wx_icon_create(wc, 28);
    lv_obj_set_pos(W.fc_icon[i], cx + 12, 219);
    W.fc_temp[i] = ui_label(wc, FONT_12, C_TEXT, "");
    lv_obj_set_width(W.fc_temp[i], 52);
    lv_obj_set_style_text_align(W.fc_temp[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(W.fc_temp[i], cx, 244);
  }

  // ---- quota cards ----
  build_quota_card(W.q[0], scr, 38);
  build_quota_card(W.q[1], scr, 166);
  W.indicator = ui_label(scr, FONT_12, C_DIM, "");
  lv_obj_set_pos(W.indicator, 192, 289);
  lv_obj_set_width(W.indicator, 280);
  lv_obj_set_style_text_align(W.indicator, LV_TEXT_ALIGN_CENTER, 0);
  W.login_banner = ui_label(scr, FONT_12, C_WARN, tr("Login pending: WebUI", "Chờ đăng nhập: WebUI"));
  lv_obj_set_pos(W.login_banner, 8, 302);
  lv_obj_set_width(W.login_banner, 152);
  lv_label_set_long_mode(W.login_banner, LV_LABEL_LONG_DOT);
  rebuild_pairs();
}

void page_overview_update(uint32_t dirty) {
  const WeatherData& wx = g_ui.wx;
  char b[48];
  if (dirty & (DIRTY_WX | DIRTY_CFG)) {
    const bool have = wx.updated != 0 && !isnan(wx.temp);
    wx_icon_set(W.icon, wx.code, wx.is_day, have);
    fmt_temp(b, sizeof(b), wx.temp);
    ui_set_text(W.temp, b);
    ui_set_color(W.temp, wx.ok ? C_TEXT : C_DIM);
    ui_set_text(W.unit, g_ui.cfg.imperial ? "F" : "C");
    if (have) {
      lv_obj_clear_flag(W.deg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(W.unit, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(W.deg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(W.unit, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_update_layout(W.temp);
    lv_obj_align_to(W.deg, W.temp, LV_ALIGN_OUT_RIGHT_TOP, 3, 8);
    lv_obj_align_to(W.unit, W.temp, LV_ALIGN_OUT_RIGHT_TOP, 15, 6);

    if (!have) ui_set_text(W.cond, wx.error[0] ? wx.error : tr("No weather yet", "Chưa có thời tiết"));
    else ui_set_text(W.cond, wx_text(wx.code));
    ui_set_color(W.cond, have ? C_TEXT : C_MUTED);

    if (wx.daily_n > 0) {
      char hi[8], lo[8];
      fmt_temp(hi, sizeof(hi), wx.daily[0].tmax);
      fmt_temp(lo, sizeof(lo), wx.daily[0].tmin);
      snprintf(b, sizeof(b), tr("H %s   L %s   " LV_SYMBOL_TINT " %u%%", "Cao %s  Thấp %s  " LV_SYMBOL_TINT " %u%%"), hi, lo, wx.daily[0].pop);
    } else {
      b[0] = 0;
    }
    ui_set_text(W.hilo, b);
    if (have) {
      char fl[8];
      fmt_temp(fl, sizeof(fl), wx.feels);
      snprintf(b, sizeof(b), tr("Feels %s  -  Humidity %u%%", "Cảm giác %s  -  Ẩm %u%%"), fl, wx.hum);
    } else {
      b[0] = 0;
    }
    ui_set_text(W.extra, b);

    for (int i = 0; i < 3; i++) {
      const int d = i + 1;   // tomorrow onwards
      if (d < wx.daily_n) {
        ui_set_text(W.fc_day[i], fmt_wday(wx.daily[d].t));
        wx_icon_set(W.fc_icon[i], wx.daily[d].code, true, true);
        char hi[8], lo[8];
        fmt_temp(hi, sizeof(hi), wx.daily[d].tmax);
        fmt_temp(lo, sizeof(lo), wx.daily[d].tmin);
        snprintf(b, sizeof(b), "%s / %s", hi, lo);
        ui_set_text(W.fc_temp[i], b);
      } else {
        ui_set_text(W.fc_day[i], "---");
        wx_icon_set(W.fc_icon[i], 0, true, false);
        ui_set_text(W.fc_temp[i], "");
      }
    }
  }
  if (dirty & DIRTY_ACCLIST) rebuild_pairs();
  if (dirty & (DIRTY_ACC | DIRTY_ACCLIST | DIRTY_CFG | DIRTY_TICK)) update_pair(dirty);
  if (g_ui.login.slot >= 0) lv_obj_clear_flag(W.login_banner, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(W.login_banner, LV_OBJ_FLAG_HIDDEN);

  // One diagnostic per boot when the six-account Overview is first populated.
  static bool logged_six = false;
  if (!logged_six && W.count == MAX_ACCOUNTS) {
    logged_six = true;
    lv_mem_monitor_t mem;
    lv_mem_monitor(&mem);
    Serial.printf("overview accounts=%u lvgl used=%u free=%u maxblk=%u frag=%u%%\n",
                  W.count, (unsigned)(mem.total_size - mem.free_size), (unsigned)mem.free_size,
                  (unsigned)mem.free_biggest_size, mem.frag_pct);
  }
}

void page_overview_loop() {
  if (g_ui.cfg.acc_slide && W.count > 2 && !ui_page_locked() && !display_touch_recent(30000) &&
      millis() - W.last_slide >= (uint32_t)g_ui.cfg.acc_slide_sec * 1000u)
    slide_pair(+1);
}

bool page_overview_swipe(lv_dir_t dir) {
  if (dir != LV_DIR_TOP && dir != LV_DIR_BOTTOM) return false;
  slide_pair(dir == LV_DIR_TOP ? +1 : -1);
  return true;
}
