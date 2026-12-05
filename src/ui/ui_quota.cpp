// Pages 2/3 — Claude / Codex detail: two big gauges, extra limits, 24 h history chart. W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_auth.h"
#include <math.h>
#include <ctype.h>

namespace {
// Exactly two sets: incoming and outgoing screens, independent of provider/account count.
// Navigation is locked until the outgoing screen is deleted, so toggling is safe.
lv_coord_t s_y5[2][CHART_PTS];
lv_coord_t s_y7[2][CHART_PTS];
uint8_t s_buffer = 0;

struct QuotaWidgets {
  uint8_t slot;
  uint8_t buffer;
  lv_obj_t* arc[2];
  lv_obj_t* val[2];
  lv_obj_t* reset[2];
  lv_obj_t* plan;
  lv_obj_t* ex_label[QUOTA_EXTRA_N];
  lv_obj_t* ex_val[QUOTA_EXTRA_N];
  lv_obj_t* ex_bar[QUOTA_EXTRA_N];
  lv_obj_t* ex_none;
  lv_obj_t* chart;
  lv_chart_series_t* s5;
  lv_chart_series_t* s7;
  lv_obj_t* chart_empty;
  lv_obj_t* status;
  UiAuthPanel auth;
};
QuotaWidgets& W = ui_widgets<QuotaWidgets>();

lv_color_t accent(Provider p) { return p == PROV_CLAUDE ? C_CLAUDE : C_CODEX; }
lv_color_t accent7(Provider p) { return lv_color_mix(lv_color_white(), accent(p), 115); }

void legend(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_color_t c, const char* txt) {
  lv_obj_t* sw = lv_obj_create(parent);
  lv_obj_remove_style_all(sw);
  lv_obj_set_size(sw, 14, 3);
  lv_obj_set_style_radius(sw, 2, 0);
  lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(sw, c, 0);
  lv_obj_clear_flag(sw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(sw, x, y + 7);
  lv_obj_t* l = ui_label(parent, FONT_12, C_DIM, txt);
  lv_obj_set_pos(l, x + 18, y);
}
}  // namespace

void page_quota_build(lv_obj_t* scr, uint8_t slot) {
  new (&W) QuotaWidgets{};
  W.slot = slot;
  W.buffer = s_buffer ^= 1;
  const Provider p = g_ui.acc[slot].provider;
  const lv_color_t ac = accent(p);

  // ---- gauges card ----
  lv_obj_t* ga = ui_card(scr, 8, 38, 300, 124);
  const char* const CAP[2] = {tr("5-HOUR", "5 giờ"), tr("7-DAY", "7 ngày")};
  for (int i = 0; i < 2; i++) {
    W.arc[i] = ui_arc(ga, 96, 10);
    lv_obj_set_pos(W.arc[i], 27 + i * 150, 4);
    W.val[i] = ui_label(ga, FONT_28, C_TEXT, "--");
    lv_obj_set_width(W.val[i], 74);
    lv_obj_set_style_text_align(W.val[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align_to(W.val[i], W.arc[i], LV_ALIGN_CENTER, 0, -4);
    lv_obj_t* cap = ui_label(ga, FONT_12, C_DIM, CAP[i]);
    lv_obj_set_width(cap, 74);
    lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align_to(cap, W.arc[i], LV_ALIGN_CENTER, 0, 22);
    W.reset[i] = ui_label(ga, FONT_12, C_DIM, "");
    lv_obj_set_width(W.reset[i], 146);
    lv_obj_set_style_text_align(W.reset[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(W.reset[i], 2 + i * 150, 102);
  }
  ui_auth_build(W.auth,ga,0,0,300,124,false);

  // ---- limits card ----
  lv_obj_t* lc = ui_card(scr, 316, 38, 156, 124);
  lv_obj_t* t = ui_label(lc, FONT_14, C_TEXT, tr("Limits", "Hạn mức"));
  lv_obj_set_pos(t, 10, 7);
  W.plan = ui_badge(lc, ac);
  lv_obj_align(W.plan, LV_ALIGN_TOP_RIGHT, -10, 8);
  for (int i = 0; i < QUOTA_EXTRA_N; i++) {
    const lv_coord_t y = 30 + i * 23;
    W.ex_label[i] = ui_label(lc, FONT_12, C_DIM, "");
    lv_obj_set_pos(W.ex_label[i], 10, y);
    lv_obj_set_width(W.ex_label[i], 92);
    lv_label_set_long_mode(W.ex_label[i], LV_LABEL_LONG_DOT);
    W.ex_val[i] = ui_label(lc, FONT_12, C_TEXT, "");
    lv_obj_align(W.ex_val[i], LV_ALIGN_TOP_RIGHT, -10, y);
    W.ex_bar[i] = ui_bar(lc, 136, 5);
    lv_obj_set_pos(W.ex_bar[i], 10, y + 16);
  }
  W.ex_none = ui_label(lc, FONT_12, C_MUTED, tr("No extra limits", "Không có mục khác"));
  lv_obj_set_pos(W.ex_none, 10, 34);

  // ---- history chart card ----
  lv_obj_t* cc = ui_card(scr, 8, 168, 464, 132);
  lv_obj_t* h = ui_label(cc, FONT_14, C_TEXT, tr("Last 24 h", "24 giờ qua"));
  lv_obj_set_pos(h, 12, 6);
  legend(cc, 96, 8, ac, "5h");
  legend(cc, 146, 8, accent7(p), "7d");
  W.status = ui_label(cc, FONT_12, C_DIM, "");
  lv_obj_set_width(W.status, 240);
  lv_obj_set_style_text_align(W.status, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(W.status, LV_LABEL_LONG_DOT);
  lv_obj_align(W.status, LV_ALIGN_TOP_RIGHT, -12, 8);

  static const char* const YL[3] = {"100", "50", "0"};
  for (int i = 0; i < 3; i++) {
    lv_obj_t* l = ui_label(cc, FONT_12, C_MUTED, YL[i]);
    lv_obj_set_width(l, 26);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, 6, 22 + i * 39);
  }
  W.chart = lv_chart_create(cc);
  ui_chart_style_line(W.chart);
  lv_obj_set_pos(W.chart, 40, 29);
  lv_obj_set_size(W.chart, 412, 79);
  lv_chart_set_type(W.chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(W.chart, CHART_PTS);
  lv_chart_set_range(W.chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
  lv_chart_set_div_line_count(W.chart, 3, 0);
  lv_chart_set_update_mode(W.chart, LV_CHART_UPDATE_MODE_SHIFT);
  ui_chart_enable_thresholds(W.chart);
  ui_chart_enable_area(W.chart);
  W.s7 = lv_chart_add_series(W.chart, accent7(p), LV_CHART_AXIS_PRIMARY_Y);
  W.s5 = lv_chart_add_series(W.chart, ac, LV_CHART_AXIS_PRIMARY_Y);
  for (int i = 0; i < CHART_PTS; i++) s_y5[W.buffer][i] = s_y7[W.buffer][i] = LV_CHART_POINT_NONE;
  lv_chart_set_ext_y_array(W.chart, W.s7, s_y7[W.buffer]);
  lv_chart_set_ext_y_array(W.chart, W.s5, s_y5[W.buffer]);

  W.chart_empty = ui_label(cc, FONT_12, C_MUTED, tr("History builds up as data arrives (5-min samples)", "Lịch sử hiện dần khi có dữ liệu (mẫu 5 phút)"));
  lv_obj_align(W.chart_empty, LV_ALIGN_TOP_MID, 20, 60);

  const char* const XL[3] = {"-24h", "-12h", tr("now", "nay")};
  for (int i = 0; i < 3; i++) {
    lv_obj_t* l = ui_label(cc, FONT_12, C_MUTED, XL[i]);
    if (i == 0) lv_obj_set_pos(l, 40, 112);
    else if (i == 1) lv_obj_align(l, LV_ALIGN_TOP_MID, 20, 112);
    else lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -12, 112);
  }
}

void page_quota_update(uint32_t dirty) {
  const AccountView& a = g_ui.acc[W.slot];
  const Provider p = a.provider;
  const QuotaData& q = a.quota;
  const bool en = a.enabled;
  const lv_color_t ac = accent(p);
  char b[64];
  const QuotaWindow* w[2] = {&q.five_hour, &q.seven_day};
  ui_auth_update(W.auth,W.slot,dirty);

  if (dirty & (DIRTY_ACC | DIRTY_ACCLIST | DIRTY_CFG)) {
    for (int i = 0; i < 2; i++) {
      float pct = en ? w[i]->pct : -1;
      ui_arc_set(W.arc[i], pct, ui_level_color(pct, ac), true);
      fmt_pct(b, sizeof(b), pct);
      ui_set_text(W.val[i], b);
      ui_set_color(W.val[i], pct >= 0 ? ui_level_color(pct, C_TEXT) : C_MUTED);
    }
    if (q.plan[0]) {
      char up[16];
      size_t i = 0;
      for (; q.plan[i] && i < sizeof(up) - 1; i++) up[i] = (char)toupper((unsigned char)q.plan[i]);
      up[i] = 0;
      ui_set_text(W.plan, up);
      lv_obj_clear_flag(W.plan, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(W.plan, LV_OBJ_FLAG_HIDDEN);
    }
    const int n = en ? q.extra_n : 0;
    for (int i = 0; i < QUOTA_EXTRA_N; i++) {
      const bool vis = i < n;
      if (!vis) {
        lv_obj_add_flag(W.ex_label[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(W.ex_val[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(W.ex_bar[i], LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      const QuotaExtra& e = q.extra[i];
      lv_obj_clear_flag(W.ex_label[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(W.ex_val[i], LV_OBJ_FLAG_HIDDEN);
      ui_set_text(W.ex_label[i], e.label[0] ? e.label : tr("Limit", "Hạn mức"));
      if (e.pct >= 0) {
        fmt_pct(b, sizeof(b), e.pct);
        ui_set_text(W.ex_val[i], b);
        lv_obj_clear_flag(W.ex_bar[i], LV_OBJ_FLAG_HIDDEN);
        ui_bar_set(W.ex_bar[i], e.pct, ui_level_color(e.pct, ac));
      } else {
        ui_set_text(W.ex_val[i], e.text[0] ? e.text : "--");
        lv_obj_add_flag(W.ex_bar[i], LV_OBJ_FLAG_HIDDEN);
      }
    }
    if (n == 0) lv_obj_clear_flag(W.ex_none, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(W.ex_none, LV_OBJ_FLAG_HIDDEN);
    ui_set_text(W.ex_none, en ? tr("No extra limits", "Không có mục khác") : tr("Disabled in settings", "Đã tắt trong cài đặt"));
  }

  if (dirty & (DIRTY_ACC | DIRTY_ACCLIST | DIRTY_HIST | DIRTY_CFG)) {
    const UiHist& h = a.hist;
    for (int i = 0; i < CHART_PTS; i++) {
      s_y5[W.buffer][i] = h.p5[i] < 0 ? LV_CHART_POINT_NONE : h.p5[i];
      s_y7[W.buffer][i] = h.p7[i] < 0 ? LV_CHART_POINT_NONE : h.p7[i];
    }
    lv_chart_refresh(W.chart);   // also re-draws warn/crit guides after a config change
    if (h.n_valid >= 2) lv_obj_add_flag(W.chart_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(W.chart_empty, LV_OBJ_FLAG_HIDDEN);
  }

  // every tick: countdowns + status
  for (int i = 0; i < 2; i++) {
    char d[24];
    if (en && w[i]->pct >= 0 && w[i]->reset) {
      fmt_reset(d, sizeof(d), w[i]->reset);
      snprintf(b, sizeof(b), tr("resets in %s", "đặt lại sau %s"), d);
    } else {
      snprintf(b, sizeof(b), tr("reset time unknown", "chưa rõ giờ đặt lại"));
    }
    ui_set_text(W.reset[i], b);
  }
  bool err = false;
  if (!en) snprintf(b, sizeof(b), tr("Disabled", "Đã tắt"));
  else if (!q.updated && !q.error[0]) snprintf(b, sizeof(b), a.mode != MODE_PUSH ? tr("Waiting for first fetch", "Đang chờ lần tải đầu") : tr("Waiting for bridge push", "Đang chờ bridge gửi"));
  else if (!q.ok && q.error[0]) { snprintf(b, sizeof(b), LV_SYMBOL_WARNING " %s", q.error); err = true; }
  else {
    char ago[24];
    fmt_ago(ago, sizeof(ago), q.updated);
    snprintf(b, sizeof(b), tr("Updated %s", "Cập nhật %s"), ago);
  }
  ui_set_text(W.status, b);
  ui_set_color(W.status, err ? ui_dim_color(C_CRIT, 210) : C_DIM);
}
