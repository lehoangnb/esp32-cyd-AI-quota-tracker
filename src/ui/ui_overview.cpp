// Page 1 — Overview: weather card (left) + Claude / Codex quota cards (right). W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_icons.h"
#include "ui_auth.h"
#include <math.h>
#include <ctype.h>

namespace {
struct QuotaCard {
  lv_obj_t* card;
  lv_obj_t* plan;
  lv_obj_t* arc[2];
  lv_obj_t* val[2];
  lv_obj_t* reset[2];
  lv_obj_t* status_dot;
  lv_obj_t* status;
  lv_obj_t* mode;
  UiAuthPanel auth;
};

struct {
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
  QuotaCard q[PROV_COUNT];
  bool first;
} W;

const lv_color_t& accent(Provider p) {
  static const lv_color_t c[2] = {C_CLAUDE, C_CODEX};
  return c[p];
}

void build_quota_card(QuotaCard& c, lv_obj_t* scr, Provider p, lv_coord_t y) {
  c.card = ui_card(scr, 192, y, 280, 127);
  lv_obj_t* dot = ui_dot(c.card, 10, accent(p));
  lv_obj_set_pos(dot, 14, 13);
  lv_obj_t* name = ui_label(c.card, FONT_16, C_TEXT, ui_provider_name(p));
  lv_obj_set_pos(name, 30, 8);
  c.plan = ui_badge(c.card, accent(p));
  lv_obj_align(c.plan, LV_ALIGN_TOP_RIGHT, -12, 9);

  static const char* const CAP[2] = {"5-HOUR", "7-DAY"};
  for (int i = 0; i < 2; i++) {
    const lv_coord_t x0 = 8 + i * 136;
    c.arc[i] = ui_arc(c.card, 68, 8);
    lv_obj_set_pos(c.arc[i], x0, 32);
    c.val[i] = ui_label(c.card, FONT_16, C_TEXT, "--");
    lv_obj_set_width(c.val[i], 52);
    lv_obj_set_style_text_align(c.val[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align_to(c.val[i], c.arc[i], LV_ALIGN_CENTER, 0, 2);
    lv_obj_t* cap = ui_label(c.card, FONT_12, C_DIM, CAP[i]);
    lv_obj_set_pos(cap, x0 + 74, 38);
    c.reset[i] = ui_label(c.card, FONT_16, C_TEXT, "--");
    lv_obj_set_pos(c.reset[i], x0 + 74, 54);
    lv_obj_t* r = ui_label(c.card, FONT_12, C_MUTED, "to reset");
    lv_obj_set_pos(r, x0 + 74, 74);
  }
  c.status_dot = ui_dot(c.card, 6, C_MUTED);
  lv_obj_set_pos(c.status_dot, 14, 110);
  c.status = ui_label(c.card, FONT_12, C_DIM, "");
  lv_obj_set_pos(c.status, 26, 104);
  lv_obj_set_width(c.status, 190);
  lv_label_set_long_mode(c.status, LV_LABEL_LONG_DOT);
  c.mode = ui_label(c.card, FONT_12, C_MUTED, "");
  lv_obj_align(c.mode, LV_ALIGN_BOTTOM_RIGHT, -12, -8);
  ui_auth_build(c.auth,c.card,6,30,268,76,true);
}

void update_quota_card(QuotaCard& c, Provider p, uint32_t dirty) {
  const QuotaData& q = g_ui.quota[p];
  const bool en = g_ui.cfg.enabled[p];
  char b[64];
  ui_auth_update(c.auth,p);

  if (dirty & (DIRTY_Q(p) | DIRTY_CFG)) {
    const QuotaWindow* w[2] = {&q.five_hour, &q.seven_day};
    for (int i = 0; i < 2; i++) {
      float pct = en ? w[i]->pct : -1;
      ui_arc_set(c.arc[i], pct, ui_level_color(pct, accent(p)), true);
      fmt_pct(b, sizeof(b), pct);
      ui_set_text(c.val[i], b);
      ui_set_color(c.val[i], pct >= 0 ? C_TEXT : C_MUTED);
    }
    if (q.plan[0] && en) {
      char up[16];
      size_t i = 0;
      for (; q.plan[i] && i < sizeof(up) - 1; i++) up[i] = (char)toupper((unsigned char)q.plan[i]);
      up[i] = 0;
      ui_set_text(c.plan, up);
      lv_obj_clear_flag(c.plan, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(c.plan, LV_OBJ_FLAG_HIDDEN);
    }
    ui_set_text(c.mode, !en ? "" : prov_mode_name(g_ui.cfg.mode[p]));
  }

  // countdowns + status refresh every tick
  const QuotaWindow* w[2] = {&q.five_hour, &q.seven_day};
  for (int i = 0; i < 2; i++) {
    if (en && w[i]->pct >= 0) fmt_reset(b, sizeof(b), w[i]->reset);
    else snprintf(b, sizeof(b), "--");
    ui_set_text(c.reset[i], b);
  }
  lv_color_t sc;
  bool err = false;
  if (!en) {
    snprintf(b, sizeof(b), "Disabled in settings");
    sc = C_MUTED;
  } else if (!q.updated && !q.error[0]) {
    snprintf(b, sizeof(b), g_ui.cfg.direct[p] ? "Waiting for first fetch..." : "Waiting for bridge push...");
    sc = C_MUTED;
  } else if (!q.ok && q.error[0]) {
    snprintf(b, sizeof(b), "%s", q.error);
    sc = C_CRIT;
    err = true;
  } else {
    char ago[24];
    fmt_ago(ago, sizeof(ago), q.updated);
    snprintf(b, sizeof(b), "Updated %s", ago);
    // stale (> 30 min) -> amber
    uint32_t now = ui_now();
    sc = (now && q.updated && now - q.updated > 1800) ? C_WARN : C_OK;
  }
  ui_set_text(c.status, b);
  ui_set_color(c.status, err ? ui_dim_color(C_CRIT, 200) : C_DIM);
  lv_obj_set_style_bg_color(c.status_dot, sc, 0);
  if (en && g_ui.cfg.mode[p]==MODE_DEVICE) {
    const AuthInfoLite& a=g_ui.auth[p];
    if (a.state==AUTH_S_NONE || a.state==AUTH_S_ERROR) ui_set_text(c.status,"Login in WebUI");
    else if (a.state==AUTH_S_PENDING) ui_set_text(c.status,"Finish login in browser");
  }
}
}  // namespace

void page_overview_build(lv_obj_t* scr) {
  W.first = true;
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
  build_quota_card(W.q[PROV_CLAUDE], scr, PROV_CLAUDE, 38);
  build_quota_card(W.q[PROV_CODEX], scr, PROV_CODEX, 173);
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

    if (!have) ui_set_text(W.cond, wx.error[0] ? wx.error : "No weather yet");
    else ui_set_text(W.cond, wx_text(wx.code));
    ui_set_color(W.cond, have ? C_TEXT : C_MUTED);

    if (wx.daily_n > 0) {
      char hi[8], lo[8];
      fmt_temp(hi, sizeof(hi), wx.daily[0].tmax);
      fmt_temp(lo, sizeof(lo), wx.daily[0].tmin);
      snprintf(b, sizeof(b), "H %s   L %s   " LV_SYMBOL_TINT " %u%%", hi, lo, wx.daily[0].pop);
    } else {
      b[0] = 0;
    }
    ui_set_text(W.hilo, b);
    if (have) {
      char fl[8];
      fmt_temp(fl, sizeof(fl), wx.feels);
      snprintf(b, sizeof(b), "Feels %s  -  Humidity %u%%", fl, wx.hum);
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
  for (int p = 0; p < PROV_COUNT; p++)
    if (dirty & (DIRTY_Q((Provider)p) | DIRTY_CFG | DIRTY_TICK))
      update_quota_card(W.q[p], (Provider)p, dirty);
  W.first = false;
}
