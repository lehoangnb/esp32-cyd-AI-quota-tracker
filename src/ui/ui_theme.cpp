// Shared styles, widget helpers and formatters (W2).
#include "ui_theme.h"
#include "ui_internal.h"

#include <Arduino.h>
#include <time.h>
#include <math.h>
#include <string.h>

static lv_style_t st_screen;
static lv_style_t st_card;
static lv_style_t st_arc_main;
static lv_style_t st_arc_ind;
static lv_style_t st_bar_main;
static lv_style_t st_bar_ind;
static lv_style_t st_badge;
static bool s_styles_ready = false;
static bool s_light = false;

// Same field order as UiPalette.
struct PalHex {
  uint32_t bg, bg2, card, card2, border, text, dim, muted, track, grid;
  uint32_t claude, codex, weather, ok, warn, crit, sun, temp, rain;
  uint32_t cloud, cloud_rain, cloud_dark, cloud_storm, moon, fog, snow;
};
static_assert(sizeof(PalHex) / sizeof(uint32_t) == sizeof(UiPalette) / sizeof(lv_color_t),
              "PalHex and UiPalette must list the same colours");

static const PalHex PAL_DARK = {
  0x0B1020, 0x131A35, 0x161D33, 0x11172A, 0x262F4D, 0xE8ECF6, 0x8D97B5, 0x56617F, 0x252D48, 0x1F2742,
  0xD97757, 0x10A37F, 0x4FC3F7, 0x22C55E, 0xF59E0B, 0xEF4444, 0xFBBF24, 0xFBBF24, 0x60A5FA,
  0xDCE3EE, 0xAEB8C9, 0x6B778D, 0x7F8AA0, 0xE6E9F2, 0x94A3B8, 0xF1F5F9,
};
// Light: soft blue-grey screen, white cards, slate text; accents darkened for contrast on white.
static const PalHex PAL_LIGHT = {
  0xE9EEF6, 0xD6DEEB, 0xFFFFFF, 0xF3F6FB, 0xCBD4E2, 0x0F172A, 0x475569, 0x8792A6, 0xE2E8F0, 0xE6EBF2,
  0xC8623F, 0x0D8F6F, 0x0288D1, 0x16A34A, 0xD97706, 0xDC2626, 0xF59E0B, 0xEA580C, 0x2563EB,
  0xB4C0D2, 0x93A1B7, 0x56637A, 0x6B778D, 0xF2B632, 0x94A3B8, 0x7DB4E6,
};

UiPalette g_pal;

static void load_palette(const PalHex& h) {
  const uint32_t* src = reinterpret_cast<const uint32_t*>(&h);
  lv_color_t* dst = reinterpret_cast<lv_color_t*>(&g_pal);
  for (size_t i = 0; i < sizeof(UiPalette) / sizeof(lv_color_t); i++) dst[i] = lv_color_hex(src[i]);
}

static void style_colors() {
  lv_style_set_bg_color(&st_screen, C_BG);
  lv_style_set_text_color(&st_screen, C_TEXT);
  lv_style_set_border_color(&st_card, C_BORDER);
  lv_style_set_arc_color(&st_arc_main, C_TRACK);
  lv_style_set_bg_color(&st_bar_main, C_TRACK);
}

bool theme_is_light() { return s_light; }

void theme_apply(bool light) {
  theme_init();
  if (light == s_light) return;
  s_light = light;
  load_palette(light ? PAL_LIGHT : PAL_DARK);
  style_colors();
  lv_obj_report_style_change(NULL);
}

void theme_init() {
  if (s_styles_ready) return;
  s_styles_ready = true;
  load_palette(PAL_DARK);

  lv_style_init(&st_screen);
  lv_style_set_bg_color(&st_screen, C_BG);   // C_BG -> C_BG2 gradient: see screen_draw_cb
  lv_style_set_bg_opa(&st_screen, LV_OPA_COVER);
  lv_style_set_text_color(&st_screen, C_TEXT);
  lv_style_set_pad_all(&st_screen, 0);

  lv_style_init(&st_card);
  lv_style_set_bg_opa(&st_card, LV_OPA_TRANSP);  // C_CARD -> C_CARD2 gradient: see card_draw_cb
  lv_style_set_radius(&st_card, 12);
  lv_style_set_border_width(&st_card, 1);
  lv_style_set_border_color(&st_card, C_BORDER);
  lv_style_set_border_opa(&st_card, LV_OPA_COVER);
  lv_style_set_pad_all(&st_card, 0);
  lv_style_set_shadow_width(&st_card, 0);

  lv_style_init(&st_arc_main);
  lv_style_set_arc_color(&st_arc_main, C_TRACK);
  lv_style_set_arc_rounded(&st_arc_main, true);
  lv_style_set_pad_all(&st_arc_main, 0);
  lv_style_set_bg_opa(&st_arc_main, LV_OPA_TRANSP);
  lv_style_set_border_width(&st_arc_main, 0);

  lv_style_init(&st_arc_ind);
  lv_style_set_arc_rounded(&st_arc_ind, true);
  lv_style_set_pad_all(&st_arc_ind, 0);

  lv_style_init(&st_bar_main);
  lv_style_set_bg_color(&st_bar_main, C_TRACK);
  lv_style_set_bg_opa(&st_bar_main, LV_OPA_COVER);
  lv_style_set_radius(&st_bar_main, LV_RADIUS_CIRCLE);
  lv_style_set_pad_all(&st_bar_main, 0);
  lv_style_set_anim_time(&st_bar_main, 600);

  lv_style_init(&st_bar_ind);
  lv_style_set_radius(&st_bar_ind, LV_RADIUS_CIRCLE);
  lv_style_set_bg_opa(&st_bar_ind, LV_OPA_COVER);

  lv_style_init(&st_badge);
  lv_style_set_radius(&st_badge, 6);
  lv_style_set_bg_opa(&st_badge, LV_OPA_COVER);
  lv_style_set_pad_hor(&st_badge, 6);
  lv_style_set_pad_ver(&st_badge, 1);
  lv_style_set_text_font(&st_badge, FONT_12);
}

static void make_static(lv_obj_t* o) {
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
}

// Vertical 2-stop gradient drawn as runs of solid rows.
// LVGL's own gradient (with LV_GRAD_CACHE_DEF_SIZE 0; its cache is keyed by a stack address,
// so it cannot be enabled safely) recomputes the whole colour map on every draw call, i.e. once
// per 10-line band per object, then blends row by row. In RGB565 these dark gradients are only
// a handful of distinct colours, so each run of equal rows becomes one fast solid fill. Row
// colours come from lv_gradient_calculate, so the result is pixel-identical to LVGL's.
static void draw_vgrad(lv_draw_ctx_t* ctx, const lv_area_t* coords, lv_coord_t radius, lv_color_t top,
                       lv_color_t bottom, const lv_color_t* skip) {
  lv_area_t clip;
  if (!_lv_area_intersect(&clip, coords, ctx->clip_area)) return;
  lv_grad_dsc_t g;
  lv_memset_00(&g, sizeof(g));
  g.dir = LV_GRAD_DIR_VER;
  g.stops_count = 2;
  g.stops[0].color = top;
  g.stops[0].frac = 0;
  g.stops[1].color = bottom;
  g.stops[1].frac = 255;
  const lv_coord_t h = lv_area_get_height(coords);

  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.radius = radius;
  d.bg_opa = LV_OPA_COVER;

  const lv_area_t* saved = ctx->clip_area;
  lv_coord_t y = clip.y1;
  lv_color_t c = lv_gradient_calculate(&g, h, y - coords->y1);
  while (y <= clip.y2) {
    lv_coord_t y2 = y;
    lv_color_t next = c;
    while (y2 < clip.y2) {
      next = lv_gradient_calculate(&g, h, y2 + 1 - coords->y1);
      if (next.full != c.full) break;
      y2++;
    }
    if (!skip || c.full != skip->full) {
      lv_area_t run = {clip.x1, y, clip.x2, y2};
      ctx->clip_area = &run;
      d.bg_color = c;
      lv_draw_rect(ctx, &d, coords);
    }
    y = y2 + 1;
    c = next;
  }
  ctx->clip_area = saved;
}

// Screen: the class already filled solid C_BG; paint only the rows that differ.
static void screen_draw_cb(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  const lv_color_t bg = C_BG;
  draw_vgrad(lv_event_get_draw_ctx(e), &o->coords, 0, C_BG, C_BG2, &bg);
}

// Card: transparent bg in the style, gradient painted before the class draws the border on top
// (same order as LVGL's bg-then-border).
static void card_draw_cb(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  draw_vgrad(lv_event_get_draw_ctx(e), &o->coords, lv_obj_get_style_radius(o, 0), C_CARD, C_CARD2, nullptr);
}

lv_obj_t* ui_screen_create() {
  lv_obj_t* s = lv_obj_create(NULL);
  lv_obj_add_style(s, &st_screen, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s, screen_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  return s;
}

lv_obj_t* ui_card(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
  lv_obj_t* c = lv_obj_create(parent);
  lv_obj_remove_style_all(c);
  lv_obj_add_style(c, &st_card, 0);
  lv_obj_add_event_cb(c, card_draw_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
  lv_obj_set_pos(c, x, y);
  lv_obj_set_size(c, w, h);
  make_static(c);
  return c;
}

lv_obj_t* ui_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* txt) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, txt ? txt : "");
  return l;
}

lv_obj_t* ui_dot(lv_obj_t* parent, lv_coord_t size, lv_color_t color) {
  lv_obj_t* d = lv_obj_create(parent);
  lv_obj_remove_style_all(d);
  lv_obj_set_size(d, size, size);
  lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(d, color, 0);
  make_static(d);
  return d;
}

lv_obj_t* ui_deg(lv_obj_t* parent, lv_coord_t size, lv_coord_t border, lv_color_t color) {
  lv_obj_t* d = lv_obj_create(parent);
  lv_obj_remove_style_all(d);
  lv_obj_set_size(d, size, size);
  lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(d, border, 0);
  lv_obj_set_style_border_color(d, color, 0);
  lv_obj_set_style_border_opa(d, LV_OPA_COVER, 0);
  make_static(d);
  return d;
}

lv_obj_t* ui_badge(lv_obj_t* parent, lv_color_t color) {
  lv_obj_t* b = lv_label_create(parent);
  lv_obj_add_style(b, &st_badge, 0);
  lv_obj_set_style_bg_color(b, ui_dim_color(color, 90), 0);
  lv_obj_set_style_text_color(b, color, 0);
  lv_label_set_text(b, "");
  return b;
}

lv_obj_t* ui_arc(lv_obj_t* parent, lv_coord_t size, lv_coord_t width) {
  lv_obj_t* a = lv_arc_create(parent);
  lv_obj_remove_style_all(a);
  lv_obj_add_style(a, &st_arc_main, LV_PART_MAIN);
  lv_obj_add_style(a, &st_arc_ind, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
  lv_obj_set_size(a, size, size);
  lv_arc_set_rotation(a, 135);
  lv_arc_set_bg_angles(a, 0, 270);
  lv_arc_set_range(a, 0, 100);
  lv_arc_set_value(a, 0);
  lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
  make_static(a);
  return a;
}

static void arc_anim_cb(void* var, int32_t v) {
  lv_arc_set_value((lv_obj_t*)var, (int16_t)v);
}

void ui_arc_set(lv_obj_t* arc, float pct, lv_color_t color, bool animate) {
  if (!arc) return;
  if (isnan(pct) || pct < 0) {
    lv_anim_del(arc, arc_anim_cb);
    lv_arc_set_value(arc, 0);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    return;
  }
  int v = (int)lroundf(pct > 100 ? 100 : pct);
  if (v < 1) v = 1;   // keep a visible dot at 0 %
  lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
  int cur = lv_arc_get_value(arc);
  if (!animate || cur == v) {
    lv_anim_del(arc, arc_anim_cb);
    lv_arc_set_value(arc, v);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, arc);
  lv_anim_set_exec_cb(&a, arc_anim_cb);
  lv_anim_set_values(&a, cur, v);
  lv_anim_set_time(&a, 300 + abs(v - cur) * 6);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

lv_obj_t* ui_bar(lv_obj_t* parent, lv_coord_t w, lv_coord_t h) {
  lv_obj_t* b = lv_bar_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_add_style(b, &st_bar_main, LV_PART_MAIN);
  lv_obj_add_style(b, &st_bar_ind, LV_PART_INDICATOR);
  lv_obj_set_size(b, w, h);
  lv_bar_set_range(b, 0, 100);
  make_static(b);
  return b;
}

void ui_bar_set(lv_obj_t* bar, float pct, lv_color_t color) {
  if (!bar) return;
  if (isnan(pct) || pct < 0) {
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, LV_PART_INDICATOR);
    return;
  }
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
  int v = (int)lroundf(pct > 100 ? 100 : pct);
  lv_bar_set_value(bar, v < 2 ? 2 : v, LV_ANIM_ON);
}

lv_obj_t* ui_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w) {
  lv_obj_t* l = lv_obj_create(parent);
  lv_obj_remove_style_all(l);
  lv_obj_set_pos(l, x, y);
  lv_obj_set_size(l, w, 1);
  lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(l, C_BORDER, 0);
  make_static(l);
  return l;
}

void ui_set_text(lv_obj_t* label, const char* txt) {
  if (!label) return;
  const char* cur = lv_label_get_text(label);
  if (cur && strcmp(cur, txt) == 0) return;
  lv_label_set_text(label, txt);
}

void ui_set_color(lv_obj_t* label, lv_color_t c) {
  if (!label) return;
  if (lv_obj_get_style_text_color(label, 0).full == c.full) return;
  lv_obj_set_style_text_color(label, c, 0);
}

lv_color_t ui_level_color(float pct, lv_color_t normal) {
  if (isnan(pct) || pct < 0) return C_MUTED;
  if (pct >= g_ui.cfg.crit) return C_CRIT;
  if (pct >= g_ui.cfg.warn) return C_WARN;
  return normal;
}

lv_color_t ui_dim_color(lv_color_t c, uint8_t keep) {
  return lv_color_mix(c, C_CARD, keep);
}

// ---------------------------------------------------------------------------------------------
// Chart decorations
void ui_chart_style_line(lv_obj_t* chart) {
  lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(chart, 0, 0);
  lv_obj_set_style_pad_all(chart, 0, 0);
  lv_obj_set_style_radius(chart, 0, 0);
  lv_obj_set_style_line_color(chart, C_GRID, LV_PART_MAIN);
  lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
  lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
  lv_obj_set_style_size(chart, 0, LV_PART_INDICATOR);  // no point markers
  make_static(chart);
}

// Translucent area under each line segment, fading out towards the chart bottom.
// Blended straight into the draw buffer column by column: the previous version drew a rect per
// segment through a line mask + fade mask, i.e. a mask evaluation and a blend call for every row
// of every few-pixel-wide segment in every 10-line band (~2 ms per band per chart).
static void chart_area_cb(lv_event_t* e) {
  lv_obj_draw_part_dsc_t* dsc = lv_event_get_draw_part_dsc(e);
  if (dsc->part != LV_PART_ITEMS || dsc->type != LV_CHART_DRAW_PART_LINE_AND_POINT) return;
  if (!dsc->p1 || !dsc->p2 || !dsc->line_dsc) return;
  lv_obj_t* obj = lv_event_get_target(e);
  lv_draw_ctx_t* ctx = dsc->draw_ctx;
  const lv_area_t& oc = obj->coords;
  const lv_point_t p1 = *dsc->p1, p2 = *dsc->p2;
  const int32_t dx = p2.x - p1.x, dy = p2.y - p1.y, fh = oc.y2 - oc.y1;
  if (dx <= 0 || fh <= 0) return;

  lv_area_t seg, clip;
  seg.x1 = p1.x;
  seg.x2 = p2.x - 1;   // next segment owns p2.x
  seg.y1 = LV_MIN(p1.y, p2.y);
  seg.y2 = oc.y2;
  if (!_lv_area_intersect(&clip, &seg, ctx->clip_area)) return;

  const lv_color_t col = dsc->line_dsc->color;
  lv_color_t* buf = (lv_color_t*)ctx->buf;
  const lv_area_t* ba = ctx->buf_area;
  const int32_t stride = lv_area_get_width(ba);
  // opacity in 8.8 fixed point: LV_OPA_40 at the chart top, 0 at the bottom
  const int32_t step = ((int32_t)LV_OPA_40 << 8) / fh;
  for (int32_t x = clip.x1; x <= clip.x2; x++) {
    int32_t y = p1.y + dy * (x - p1.x) / dx;
    if (y < clip.y1) y = clip.y1;
    int32_t opa = ((int32_t)LV_OPA_40 * (oc.y2 - y) << 8) / fh;
    lv_color_t* px = buf + (y - ba->y1) * stride + (x - ba->x1);
    for (; y <= clip.y2; y++, px += stride, opa -= step) {
      if (opa < (LV_OPA_MIN << 8)) break;
      *px = lv_color_mix(col, *px, (lv_opa_t)(opa >> 8));
    }
  }
}

void ui_chart_enable_area(lv_obj_t* chart) {
  lv_obj_add_event_cb(chart, chart_area_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
}

static void chart_threshold_cb(lv_event_t* e) {
  lv_obj_draw_part_dsc_t* dsc = lv_event_get_draw_part_dsc(e);
  if (dsc->part != LV_PART_MAIN || dsc->type != LV_CHART_DRAW_PART_DIV_LINE_INIT) return;
  lv_obj_t* obj = lv_event_get_target(e);
  const lv_area_t& c = obj->coords;
  const lv_coord_t h = lv_area_get_height(&c) - 1;
  lv_draw_line_dsc_t ld;
  lv_draw_line_dsc_init(&ld);
  ld.width = 1;
  ld.dash_width = 4;
  ld.dash_gap = 4;
  ld.opa = LV_OPA_70;
  const uint8_t lv[2] = {g_ui.cfg.warn, g_ui.cfg.crit};
  for (int i = 0; i < 2; i++) {
    if (lv[i] == 0 || lv[i] >= 100) continue;
    ld.color = i == 0 ? C_WARN : C_CRIT;
    lv_point_t p1, p2;
    p1.x = c.x1;
    p2.x = c.x2;
    p1.y = p2.y = c.y1 + h - (lv_coord_t)((int32_t)h * lv[i] / 100);
    lv_draw_line(dsc->draw_ctx, &ld, &p1, &p2);
  }
}

void ui_chart_enable_thresholds(lv_obj_t* chart) {
  lv_obj_add_event_cb(chart, chart_threshold_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
}

// ---------------------------------------------------------------------------------------------
// Time / formatting
uint32_t ui_now() {
  time_t t = time(nullptr);
  return t > 1600000000 ? (uint32_t)t : 0;
}

void fmt_pct(char* b, size_t n, float pct) {
  if (isnan(pct) || pct < 0) snprintf(b, n, "--");
  else snprintf(b, n, "%d%%", (int)lroundf(pct > 999 ? 999 : pct));
}

void fmt_dur(char* b, size_t n, int32_t s, bool compact) {
  if (s < 60) { snprintf(b, n, "%s", tr("<1m", "<1 phút")); return; }
  int32_t m = s / 60, h = m / 60, d = h / 24;
  if (d > 0) snprintf(b, n, tr("%ldd %ldh", compact ? "%ldng %ldg" : "%ld ngày %ld giờ"), (long)d, (long)(h % 24));
  else if (h > 0) snprintf(b, n, tr("%ldh %02ldm", compact ? "%ldg %02ldp" : "%ld giờ %02ld phút"), (long)h, (long)(m % 60));
  else snprintf(b, n, tr("%ldm", "%ld phút"), (long)m);
}

void fmt_reset(char* b, size_t n, uint32_t reset, bool compact) {
  uint32_t now = ui_now();
  if (!reset || !now) { snprintf(b, n, "--"); return; }
  if (reset <= now) { snprintf(b, n, "%s", tr("now", "ngay")); return; }
  fmt_dur(b, n, (int32_t)(reset - now), compact);
}

void fmt_ago(char* b, size_t n, uint32_t t, bool compact) {
  uint32_t now = ui_now();
  if (!t) { snprintf(b, n, "%s", tr("never", "chưa có")); return; }
  if (!now || t < 1700000000UL) { snprintf(b, n, "--"); return; }   // pre-SNTP stamp
  int32_t d = (int32_t)(now - t);
  if (d < 45) { snprintf(b, n, "%s", tr("just now", "vừa xong")); return; }
  char tmp[32];
  fmt_dur(tmp, sizeof(tmp), d, compact);
  snprintf(b, n, tr("%s ago", "%s trước"), tmp);
}

void fmt_temp(char* b, size_t n, float t) {
  if (isnan(t)) snprintf(b, n, "--");
  else snprintf(b, n, "%d", (int)lroundf(t));
}

void fmt_hhmm(char* b, size_t n, uint32_t t) {
  if (!t) { snprintf(b, n, "--:--"); return; }
  time_t tt = t;
  struct tm tm;
  localtime_r(&tt, &tm);
  snprintf(b, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

const char* fmt_wday(uint32_t t) {
  static const char* const EN[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char* const VI[] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};
  if (!t) return "---";
  time_t tt = t + 12 * 3600;   // daily timestamps are local midnight; noon avoids TZ edge cases
  struct tm tm;
  localtime_r(&tt, &tm);
  return (g_ui.cfg.vi ? VI : EN)[tm.tm_wday % 7];
}
