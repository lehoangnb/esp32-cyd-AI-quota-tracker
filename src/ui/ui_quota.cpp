// Pages 2/3 — Claude / Codex detail: two big gauges, extra limits, then a detail card:
// Codex = tokens per day (last 30), Claude = subscription and 7-day usage by surface. W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_auth.h"
#include <math.h>
#include <ctype.h>

namespace {
// Exactly two sets: incoming and outgoing screens, independent of provider/account count.
// Navigation is locked until the outgoing screen is deleted, so toggling is safe.
lv_coord_t s_bars[2][USAGE_DAYS];
uint8_t s_buffer = 0;

constexpr int PLAN_ROWS = 5;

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
  union {
    struct { lv_obj_t* chart; lv_chart_series_t* series; lv_obj_t *sum, *ymax, *xfrom, *xto; } tk;
    struct {
      lv_obj_t* val[PLAN_ROWS];
      lv_obj_t *src_name[PLAN_SRC_N], *src_val[PLAN_SRC_N], *src_bar[PLAN_SRC_N];
    } pl;
  };
  lv_obj_t* empty;
  lv_obj_t* status;
  UiAuthPanel auth;
};
QuotaWidgets& W = ui_widgets<QuotaWidgets>();

lv_color_t accent(Provider p) { return p == PROV_CLAUDE ? C_CLAUDE : C_CODEX; }

// 2554760129 -> "2.55B", 13017922 -> "13.0M", 285612 -> "286K"
void fmt_tokens(char* b, size_t n, uint64_t v) {
  if (v >= 1000000000ULL) snprintf(b, n, "%.2fB", v / 1e9);
  else if (v >= 1000000ULL) snprintf(b, n, "%.1fM", v / 1e6);
  else if (v >= 1000ULL) snprintf(b, n, "%.0fK", v / 1e3);
  else snprintf(b, n, "%u", (unsigned)v);
}

void fmt_day(char* b, size_t n, uint32_t utc_midnight) {   // dd/mm of a UTC day bucket
  time_t t = utc_midnight;
  struct tm tm;
  gmtime_r(&t, &tm);
  snprintf(b, n, "%02d/%02d", tm.tm_mday, tm.tm_mon + 1);
}

void tokens_build(lv_obj_t* cc, lv_color_t ac) {
  lv_obj_t* h = ui_label(cc, FONT_14, C_TEXT, tr("Tokens, 30 days", "Token 30 ngày"));
  lv_obj_set_pos(h, 12, 6);
  W.tk.sum = ui_label(cc, FONT_12, C_DIM, "");
  lv_obj_set_pos(W.tk.sum, 12, 27);
  W.tk.ymax = ui_label(cc, FONT_12, C_MUTED, "");
  lv_obj_set_width(W.tk.ymax, 44);
  lv_obj_set_style_text_align(W.tk.ymax, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(W.tk.ymax, 2, 43);
  lv_obj_t* zero = ui_label(cc, FONT_12, C_MUTED, "0");
  lv_obj_set_width(zero, 44);
  lv_obj_set_style_text_align(zero, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(zero, 2, 99);

  W.tk.chart = lv_chart_create(cc);
  ui_chart_style_line(W.tk.chart);
  lv_obj_set_pos(W.tk.chart, 52, 49);
  lv_obj_set_size(W.tk.chart, 400, 60);
  lv_chart_set_type(W.tk.chart, LV_CHART_TYPE_BAR);
  lv_obj_set_style_pad_column(W.tk.chart, 3, LV_PART_MAIN);   // gap between days
  lv_obj_set_style_radius(W.tk.chart, 2, LV_PART_ITEMS);
  lv_chart_set_point_count(W.tk.chart, USAGE_DAYS);
  lv_chart_set_range(W.tk.chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
  lv_chart_set_div_line_count(W.tk.chart, 3, 0);
  W.tk.series = lv_chart_add_series(W.tk.chart, ac, LV_CHART_AXIS_PRIMARY_Y);
  for (int i = 0; i < USAGE_DAYS; i++) s_bars[W.buffer][i] = LV_CHART_POINT_NONE;
  lv_chart_set_ext_y_array(W.tk.chart, W.tk.series, s_bars[W.buffer]);

  W.tk.xfrom = ui_label(cc, FONT_12, C_MUTED, "");
  lv_obj_set_pos(W.tk.xfrom, 52, 113);
  W.tk.xto = ui_label(cc, FONT_12, C_MUTED, "");
  lv_obj_set_width(W.tk.xto, 60);
  lv_obj_set_style_text_align(W.tk.xto, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(W.tk.xto, 392, 113);

  W.empty = ui_label(cc, FONT_12, C_MUTED, tr("No token data yet", "Chưa có dữ liệu token"));
  lv_obj_align(W.empty, LV_ALIGN_TOP_MID, 20, 70);
}

void tokens_update(const TokenStats& t, bool en) {
  const bool has = en && t.updated;
  uint32_t top = 0;
  uint64_t total = 0;
  for (int i = 0; i < USAGE_DAYS; i++) {
    total += t.daily[i];
    if (t.daily[i] > top) top = t.daily[i];
  }
  for (int i = 0; i < USAGE_DAYS; i++) {
    lv_coord_t y = LV_CHART_POINT_NONE;
    if (has && t.daily[i]) {
      y = (lv_coord_t)((uint64_t)t.daily[i] * 1000 / top);
      if (y < 25) y = 25;   // keep small days visible
    }
    s_bars[W.buffer][i] = y;
  }
  lv_chart_refresh(W.tk.chart);

  char sum[112] = "", ymax[12] = "", from[8] = "", to[8] = "";
  if (has) {
    char last[12], month[12], life[12], day[8] = "--";
    // The server's "as of" date may not have a bucket yet: report the newest day that has tokens.
    int newest = USAGE_DAYS - 1;
    while (newest > 0 && !t.daily[newest]) --newest;
    fmt_tokens(last, sizeof(last), t.daily[newest]);
    fmt_tokens(month, sizeof(month), total);
    fmt_tokens(life, sizeof(life), t.lifetime);
    if (t.end) {
      fmt_day(day, sizeof(day), t.end - (USAGE_DAYS - 1 - newest) * 86400UL);
      fmt_day(from, sizeof(from), t.end - (USAGE_DAYS - 1) * 86400UL);
      fmt_day(to, sizeof(to), t.end);
    }
    if (top) fmt_tokens(ymax, sizeof(ymax), top);
    snprintf(sum, sizeof(sum), tr("%s: %s   30d: %s   All: %s   Streak: %ud", "%s: %s   30 ngày: %s   Tổng: %s   Chuỗi: %u ngày"),
             day, last, month, life, (unsigned)t.streak);
  }
  ui_set_text(W.tk.sum, sum);
  ui_set_text(W.tk.ymax, ymax);
  ui_set_text(W.tk.xfrom, from);
  ui_set_text(W.tk.xto, to);
  if (has) lv_obj_add_flag(W.empty, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_clear_flag(W.empty, LV_OBJ_FLAG_HIDDEN);
}

void plan_build(lv_obj_t* cc, lv_color_t ac) {
  lv_obj_t* h = ui_label(cc, FONT_14, C_TEXT, tr("Subscription", "Gói cước"));
  lv_obj_set_pos(h, 12, 6);
  const char* const CAP[PLAN_ROWS] = {tr("Plan", "Gói"), tr("Status", "Trạng thái"), tr("Since", "Đăng ký từ"),
                                      tr("Billing", "Thanh toán"), tr("Extra usage", "Dùng thêm")};
  for (int i = 0; i < PLAN_ROWS; i++) {
    const lv_coord_t y = 31 + i * 19;
    lv_obj_t* c = ui_label(cc, FONT_12, C_DIM, CAP[i]);
    lv_obj_set_pos(c, 12, y);
    W.pl.val[i] = ui_label(cc, FONT_12, C_TEXT, "--");
    lv_obj_set_width(W.pl.val[i], 124);
    lv_label_set_long_mode(W.pl.val[i], LV_LABEL_LONG_DOT);
    lv_obj_set_pos(W.pl.val[i], 94, y);
  }
  lv_obj_t* s = ui_label(cc, FONT_12, C_DIM, tr("7-day usage by source", "7 ngày theo nguồn"));
  lv_obj_set_pos(s, 236, 27);
  for (int i = 0; i < PLAN_SRC_N; i++) {
    const lv_coord_t y = 45 + i * 21;
    W.pl.src_name[i] = ui_label(cc, FONT_12, C_TEXT, "");
    lv_obj_set_pos(W.pl.src_name[i], 236, y);
    W.pl.src_val[i] = ui_label(cc, FONT_12, C_TEXT, "");
    lv_obj_set_width(W.pl.src_val[i], 48);
    lv_obj_set_style_text_align(W.pl.src_val[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(W.pl.src_val[i], 404, y);
    W.pl.src_bar[i] = ui_bar(cc, 216, 4);
    lv_obj_set_style_bg_color(W.pl.src_bar[i], ac, LV_PART_INDICATOR);
    lv_obj_set_pos(W.pl.src_bar[i], 236, y + 15);
  }
  W.empty = ui_label(cc, FONT_12, C_MUTED, "");
  lv_obj_set_pos(W.empty, 236, 45);
}

void plan_update(const PlanInfo& p, bool en, lv_color_t ac) {
  const bool has = en && p.updated;
  char since[16] = "--";
  if (has && p.since) {
    time_t t = p.since;
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(since, sizeof(since), "%02d/%02d/%04d", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900);
  }
  const char* status = p.status;
  if (!strcmp(status, "active")) status = tr("Active", "Đang hoạt động");
  const char* billing = p.billing;
  if (!strcmp(billing, "stripe_subscription")) billing = "Stripe";
  else if (!strcmp(billing, "apple_subscription")) billing = "App Store";
  else if (!strcmp(billing, "google_play_subscription")) billing = "Google Play";
  const char* extra = p.extra_usage < 0 ? "--" : p.extra_usage ? tr("On", "Bật") : tr("Off", "Tắt");
  const char* const v[PLAN_ROWS] = {p.tier, status, since, billing, extra};
  for (int i = 0; i < PLAN_ROWS; i++) ui_set_text(W.pl.val[i], has && v[i][0] ? v[i] : "--");

  const int n = has ? p.src_n : 0;
  for (int i = 0; i < PLAN_SRC_N; i++) {
    lv_obj_t* const o[3] = {W.pl.src_name[i], W.pl.src_val[i], W.pl.src_bar[i]};
    for (lv_obj_t* x : o) {
      if (i < n) lv_obj_clear_flag(x, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(x, LV_OBJ_FLAG_HIDDEN);
    }
    if (i >= n) continue;
    char b[12];
    fmt_pct(b, sizeof(b), p.src[i].share);
    ui_set_text(W.pl.src_name[i], p.src[i].name);
    ui_set_text(W.pl.src_val[i], b);
    ui_bar_set(W.pl.src_bar[i], p.src[i].share, ac);
  }
  ui_set_text(W.empty, n ? "" : tr("No data yet", "Chưa có dữ liệu"));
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

  // ---- detail card ----
  lv_obj_t* cc = ui_card(scr, 8, 168, 464, 132);
  if (p == PROV_CLAUDE) plan_build(cc, ac);
  else tokens_build(cc, ac);
  W.status = ui_label(cc, FONT_12, C_DIM, "");
  lv_obj_set_width(W.status, 240);
  lv_obj_set_style_text_align(W.status, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(W.status, LV_LABEL_LONG_DOT);
  lv_obj_align(W.status, LV_ALIGN_TOP_RIGHT, -12, 8);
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

  if (dirty & (DIRTY_ACC | DIRTY_ACCLIST | DIRTY_CFG)) {
    if (p == PROV_CLAUDE) plan_update(a.plan, en, ac);
    else tokens_update(a.tokens, en);
  }

  // every tick: countdowns + status
  for (int i = 0; i < 2; i++) {
    char d[40];
    if (en && w[i]->pct >= 0 && w[i]->reset) {
      fmt_reset(d, sizeof(d), w[i]->reset, true);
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
    char ago[40];
    fmt_ago(ago, sizeof(ago), q.updated);
    snprintf(b, sizeof(b), tr("Updated %s", "Cập nhật %s"), ago);
  }
  ui_set_text(W.status, b);
  ui_set_color(W.status, err ? ui_dim_color(C_CRIT, 210) : C_DIM);
}
