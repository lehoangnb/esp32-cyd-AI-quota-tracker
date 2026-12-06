// Page 4 — Weather detail: current conditions, details grid, 24 h temp line + rain bars, 5-day list. W2.
#include "ui_internal.h"
#include "ui_theme.h"
#include "ui_icons.h"
#include <math.h>

namespace {
lv_coord_t s_temp[WX_HOURLY_N];
lv_coord_t s_pop[WX_HOURLY_N];

enum { D_FEELS, D_HUM, D_WIND, D_UV, D_PRESS, D_SUN, D_N };

struct WeatherWidgets {
  lv_obj_t* icon;
  lv_obj_t* temp;
  lv_obj_t* deg;
  lv_obj_t* unit;
  lv_obj_t* cond;
  lv_obj_t* hilo;
  lv_obj_t* upd;
  lv_obj_t* det[D_N];
  lv_obj_t* bars;
  lv_obj_t* line;
  lv_chart_series_t* s_pop;
  lv_chart_series_t* s_temp;
  lv_obj_t* range;
  lv_obj_t* hours[5];
  lv_obj_t* empty;
  lv_obj_t* fc_day[WX_DAILY_N];
  lv_obj_t* fc_icon[WX_DAILY_N];
  lv_obj_t* fc_temp[WX_DAILY_N];
  lv_obj_t* fc_pop[WX_DAILY_N];
};
WeatherWidgets& W = ui_widgets<WeatherWidgets>();

const char* compass(uint16_t deg) {
  static const char* const EN[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  static const char* const VI[8] = {"B", "ĐB", "Đ", "ĐN", "N", "TN", "T", "TB"};
  return (g_ui.cfg.vi ? VI : EN)[((deg % 360) * 2 + 45) / 90 % 8];
}

void bar_color_cb(lv_event_t* e) {
  lv_obj_draw_part_dsc_t* dsc = lv_event_get_draw_part_dsc(e);
  if (dsc->part != LV_PART_ITEMS || dsc->type != LV_CHART_DRAW_PART_BAR || !dsc->rect_dsc) return;
  int v = dsc->value < 0 ? 0 : (dsc->value > 100 ? 100 : dsc->value);
  dsc->rect_dsc->bg_color = lv_color_mix(C_RAIN, C_CARD, (uint8_t)(70 + v * 160 / 100));
}

void legend(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_color_t c, const char* txt, bool box) {
  lv_obj_t* sw = lv_obj_create(parent);
  lv_obj_remove_style_all(sw);
  lv_obj_set_size(sw, box ? 8 : 14, box ? 8 : 3);
  lv_obj_set_style_radius(sw, 2, 0);
  lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(sw, c, 0);
  lv_obj_clear_flag(sw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(sw, x, y + (box ? 4 : 7));
  lv_obj_t* l = ui_label(parent, FONT_12, C_DIM, txt);
  lv_obj_set_pos(l, x + (box ? 12 : 18), y);
}
}  // namespace

void page_weather_build(lv_obj_t* scr) {
  new (&W) WeatherWidgets{};
  // ---- current ----
  lv_obj_t* ca = ui_card(scr, 8, 38, 196, 124);
  W.icon = wx_icon_create(ca, 66);
  lv_obj_set_pos(W.icon, 6, 6);
  W.temp = ui_label(ca, FONT_40, C_TEXT, "--");
  lv_obj_set_pos(W.temp, 82, 14);
  W.deg = ui_deg(ca, 9, 3, C_TEXT);
  W.unit = ui_label(ca, FONT_16, C_DIM, "C");
  W.cond = ui_label(ca, FONT_16, C_TEXT, "");
  lv_obj_set_pos(W.cond, 12, 78);
  lv_obj_set_width(W.cond, 176);
  lv_label_set_long_mode(W.cond, LV_LABEL_LONG_DOT);
  W.hilo = ui_label(ca, FONT_12, C_DIM, "");
  lv_obj_set_pos(W.hilo, 12, 100);
  W.upd = ui_label(ca, FONT_12, C_MUTED, "");
  lv_obj_set_pos(W.upd, 84, 58);
  lv_obj_set_width(W.upd, 106);
  lv_label_set_long_mode(W.upd, LV_LABEL_LONG_DOT);

  // ---- details grid ----
  lv_obj_t* cb = ui_card(scr, 212, 38, 260, 124);
  const char* const CAP[D_N] = {tr("FEELS LIKE", "Cảm giác"), tr("HUMIDITY", "Độ ẩm"), tr("WIND", "Gió"),
                                tr("UV INDEX", "Chỉ số UV"), tr("PRESSURE", "Áp suất"), tr("SUNRISE / SET", "Mọc / lặn")};
  for (int i = 0; i < D_N; i++) {
    const lv_coord_t x = 12 + (i % 2) * 124, y = 8 + (i / 2) * 38;
    lv_obj_t* c = ui_label(cb, FONT_12, C_MUTED, CAP[i]);
    lv_obj_set_pos(c, x, y);
    W.det[i] = ui_label(cb, FONT_16, C_TEXT, "--");
    lv_obj_set_pos(W.det[i], x, y + 14);
  }

  // ---- 24 h chart ----
  lv_obj_t* cc = ui_card(scr, 8, 168, 290, 132);
  lv_obj_t* h = ui_label(cc, FONT_14, C_TEXT, tr("Next 24 h", "24 giờ tới"));
  lv_obj_set_pos(h, 12, 6);
  legend(cc, 96, 8, C_TEMP, tr("Temp", "Nhiệt"), false);
  legend(cc, 162, 8, C_RAIN, tr("Rain", "Mưa"), true);
  W.range = ui_label(cc, FONT_12, C_DIM, "");
  lv_obj_align(W.range, LV_ALIGN_TOP_RIGHT, -12, 8);

  W.bars = lv_chart_create(cc);
  ui_chart_style_line(W.bars);
  lv_obj_set_pos(W.bars, 12, 30);
  lv_obj_set_size(W.bars, 266, 76);
  lv_chart_set_type(W.bars, LV_CHART_TYPE_BAR);
  lv_chart_set_point_count(W.bars, WX_HOURLY_N);
  lv_chart_set_range(W.bars, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
  lv_chart_set_div_line_count(W.bars, 3, 0);
  lv_obj_set_style_pad_column(W.bars, 3, 0);
  lv_obj_set_style_radius(W.bars, 2, LV_PART_ITEMS);
  lv_obj_add_event_cb(W.bars, bar_color_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
  W.s_pop = lv_chart_add_series(W.bars, C_RAIN, LV_CHART_AXIS_PRIMARY_Y);

  W.line = lv_chart_create(cc);
  ui_chart_style_line(W.line);
  lv_obj_set_pos(W.line, 12, 30);
  lv_obj_set_size(W.line, 266, 76);
  lv_chart_set_type(W.line, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(W.line, WX_HOURLY_N);
  lv_chart_set_div_line_count(W.line, 0, 0);
  lv_obj_set_style_line_width(W.line, 3, LV_PART_ITEMS);
  ui_chart_enable_area(W.line);
  W.s_temp = lv_chart_add_series(W.line, C_TEMP, LV_CHART_AXIS_PRIMARY_Y);

  for (int i = 0; i < WX_HOURLY_N; i++) s_temp[i] = s_pop[i] = LV_CHART_POINT_NONE;
  lv_chart_set_ext_y_array(W.bars, W.s_pop, s_pop);
  lv_chart_set_ext_y_array(W.line, W.s_temp, s_temp);

  for (int i = 0; i < 5; i++) {
    W.hours[i] = ui_label(cc, FONT_12, C_MUTED, "");
    lv_obj_set_width(W.hours[i], 40);
    lv_obj_set_style_text_align(W.hours[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(W.hours[i], 12 + (266 * i * 23 / 4) / 24 - 12, 110);
  }
  lv_obj_set_style_text_align(W.hours[0], LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_x(W.hours[0], 12);
  lv_obj_set_width(W.hours[0], 52);   // "Hiện tại" ~48 px; next hour label's text starts ~x68
  W.empty = ui_label(cc, FONT_12, C_MUTED, tr("No forecast yet", "Chưa có dự báo"));
  lv_obj_align(W.empty, LV_ALIGN_CENTER, 0, 4);

  // ---- 5-day list ----
  lv_obj_t* cd = ui_card(scr, 306, 168, 166, 132);
  for (int i = 0; i < WX_DAILY_N; i++) {
    const lv_coord_t y = 6 + i * 24;
    W.fc_day[i] = ui_label(cd, FONT_12, i == 0 ? C_TEXT : C_DIM, "---");
    lv_obj_set_pos(W.fc_day[i], 10, y + 3);
    W.fc_icon[i] = wx_icon_create(cd, 21);
    lv_obj_set_pos(W.fc_icon[i], 54, y);
    W.fc_temp[i] = ui_label(cd, FONT_14, C_TEXT, "");
    lv_obj_set_pos(W.fc_temp[i], 80, y + 2);
    W.fc_pop[i] = ui_label(cd, FONT_12, C_RAIN, "");
    lv_obj_align(W.fc_pop[i], LV_ALIGN_TOP_RIGHT, -8, y + 3);
  }
}

void page_weather_update(uint32_t dirty) {
  const WeatherData& wx = g_ui.wx;
  char b[48];
  if (dirty & (DIRTY_WX | DIRTY_CFG)) {
    const bool have = wx.updated != 0 && !isnan(wx.temp);
    const bool imp = g_ui.cfg.imperial;
    wx_icon_set(W.icon, wx.code, wx.is_day, have);
    fmt_temp(b, sizeof(b), wx.temp);
    ui_set_text(W.temp, b);
    ui_set_color(W.temp, wx.ok ? C_TEXT : C_DIM);
    ui_set_text(W.unit, imp ? "F" : "C");
    if (have) {
      lv_obj_clear_flag(W.deg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(W.unit, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(W.deg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(W.unit, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_update_layout(W.temp);
    lv_obj_align_to(W.deg, W.temp, LV_ALIGN_OUT_RIGHT_TOP, 3, 6);
    lv_obj_align_to(W.unit, W.temp, LV_ALIGN_OUT_RIGHT_TOP, 14, 4);

    if (!have) ui_set_text(W.cond, wx.error[0] ? wx.error : tr("Waiting for weather", "Đang chờ thời tiết"));
    else ui_set_text(W.cond, wx_text(wx.code));
    ui_set_color(W.cond, have ? C_TEXT : C_MUTED);
    if (wx.daily_n > 0) {
      char hi[8], lo[8];
      fmt_temp(hi, sizeof(hi), wx.daily[0].tmax);
      fmt_temp(lo, sizeof(lo), wx.daily[0].tmin);
      snprintf(b, sizeof(b), tr("High %s  Low %s  Rain %u%%", "Cao %s  Thấp %s  Mưa %u%%"), hi, lo, wx.daily[0].pop);
    } else {
      b[0] = 0;
    }
    ui_set_text(W.hilo, b);

    // details
    char t[16];
    fmt_temp(t, sizeof(t), wx.feels);
    snprintf(b, sizeof(b), "%s %s", t, imp ? "F" : "C");
    ui_set_text(W.det[D_FEELS], have ? b : "--");
    snprintf(b, sizeof(b), "%u%%", wx.hum);
    ui_set_text(W.det[D_HUM], have ? b : "--");
    if (have && !isnan(wx.wind)) snprintf(b, sizeof(b), "%d %s %s", (int)lroundf(wx.wind), imp ? "mph" : "km/h", compass(wx.wind_dir));
    else snprintf(b, sizeof(b), "--");
    ui_set_text(W.det[D_WIND], b);
    if (have && !isnan(wx.uv)) {
      const float u = wx.uv;
      snprintf(b, sizeof(b), "%.1f %s", u, u < 3 ? tr("Low", "Thấp") : u < 6 ? tr("Mod", "Vừa") : u < 8 ? tr("High", "Cao") : u < 11 ? tr("V.High", "Rất cao") : tr("Extr", "Cực cao"));
    } else {
      snprintf(b, sizeof(b), "--");
    }
    ui_set_text(W.det[D_UV], b);
    if (have && !isnan(wx.pressure)) {
      if (imp) snprintf(b, sizeof(b), "%.2f inHg", wx.pressure * 0.02953f);
      else snprintf(b, sizeof(b), "%d hPa", (int)lroundf(wx.pressure));
    } else {
      snprintf(b, sizeof(b), "--");
    }
    ui_set_text(W.det[D_PRESS], b);
    if (wx.daily_n > 0 && wx.daily[0].sunrise) {
      char r[8], s[8];
      fmt_hhmm(r, sizeof(r), wx.daily[0].sunrise);
      fmt_hhmm(s, sizeof(s), wx.daily[0].sunset);
      snprintf(b, sizeof(b), "%s / %s", r, s);
    } else {
      snprintf(b, sizeof(b), "--");
    }
    ui_set_text(W.det[D_SUN], b);

    // chart
    const int n = wx.hourly_n > WX_HOURLY_N ? WX_HOURLY_N : wx.hourly_n;
    float tmin = 1e9f, tmax = -1e9f;
    for (int i = 0; i < n; i++) {
      if (isnan(wx.hourly[i].temp)) continue;
      tmin = fminf(tmin, wx.hourly[i].temp);
      tmax = fmaxf(tmax, wx.hourly[i].temp);
    }
    for (int i = 0; i < WX_HOURLY_N; i++) {
      const bool ok = i < n && !isnan(wx.hourly[i].temp);
      s_temp[i] = ok ? (lv_coord_t)lroundf(wx.hourly[i].temp * 10) : LV_CHART_POINT_NONE;
      s_pop[i] = i < n ? wx.hourly[i].pop : LV_CHART_POINT_NONE;
    }
    if (tmax >= tmin) {
      // headroom: 20 % of the span (min 1 degree) above and below so the line never touches edges
      float pad = fmaxf((tmax - tmin) * 0.2f, 1.0f);
      lv_chart_set_range(W.line, LV_CHART_AXIS_PRIMARY_Y, (lv_coord_t)floorf((tmin - pad) * 10),
                         (lv_coord_t)ceilf((tmax + pad) * 10));
      char lo[8], hi[8];
      fmt_temp(lo, sizeof(lo), tmin);
      fmt_temp(hi, sizeof(hi), tmax);
      snprintf(b, sizeof(b), "%s .. %s %s", lo, hi, imp ? "F" : "C");
      ui_set_text(W.range, b);
      lv_obj_add_flag(W.empty, LV_OBJ_FLAG_HIDDEN);
    } else {
      ui_set_text(W.range, "");
      lv_obj_clear_flag(W.empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_chart_refresh(W.bars);
    lv_chart_refresh(W.line);
    for (int i = 0; i < 5; i++) {
      const int idx = i * 23 / 4;   // 0, 5, 11, 17, 23
      if (idx < n && wx.hourly[idx].t) {
        if (i == 0) strlcpy(b, tr("now", "Hiện tại"), sizeof(b));
        else {
          char hm[8];
          fmt_hhmm(hm, sizeof(hm), wx.hourly[idx].t);
          hm[2] = 0;   // "14:00" -> "14"
          snprintf(b, sizeof(b), "%sh", hm);
        }
      } else {
        b[0] = 0;
      }
      ui_set_text(W.hours[i], b);
    }

    // 5-day
    for (int i = 0; i < WX_DAILY_N; i++) {
      if (i < wx.daily_n) {
        ui_set_text(W.fc_day[i], i == 0 ? tr("Today", "Nay") : fmt_wday(wx.daily[i].t));
        wx_icon_set(W.fc_icon[i], wx.daily[i].code, true, true);
        char hi[8], lo[8];
        fmt_temp(hi, sizeof(hi), wx.daily[i].tmax);
        fmt_temp(lo, sizeof(lo), wx.daily[i].tmin);
        snprintf(b, sizeof(b), "%s/%s", hi, lo);
        ui_set_text(W.fc_temp[i], b);
        snprintf(b, sizeof(b), "%u%%", wx.daily[i].pop);
        ui_set_text(W.fc_pop[i], b);
      } else {
        ui_set_text(W.fc_day[i], "---");
        wx_icon_set(W.fc_icon[i], 0, true, false);
        ui_set_text(W.fc_temp[i], "");
        ui_set_text(W.fc_pop[i], "");
      }
    }
  }
  if (dirty & (DIRTY_WX | DIRTY_TICK)) {
    if (wx.error[0]) {
      ui_set_text(W.upd, wx.error);
      ui_set_color(W.upd, ui_dim_color(C_CRIT, 210));
    } else {
      char ago[40];
      fmt_ago(ago, sizeof(ago), wx.updated, true);
      ui_set_text(W.upd, ago);
      ui_set_color(W.upd, C_MUTED);
    }
  }
}
