// Colors, shared styles, widget helpers and formatters (W2).
#pragma once
#include <lvgl.h>
#include <stddef.h>

// Palette (CONTRACT §9). Runtime-switchable: display.theme "dark" | "light" | "auto" (light outside
// the auto-dim night hours). Every field is an lv_color_t, in the same order as PalHex in ui_theme.cpp.
struct UiPalette {
  lv_color_t bg, bg2, card, card2, border, text, dim, muted, track, grid;
  lv_color_t claude, codex, weather, ok, warn, crit, sun, temp, rain;
  lv_color_t cloud, cloud_rain, cloud_dark, cloud_storm, moon, fog, snow;
};
extern UiPalette g_pal;

#define C_BG        (g_pal.bg)
#define C_BG2       (g_pal.bg2)
#define C_CARD      (g_pal.card)
#define C_CARD2     (g_pal.card2)
#define C_BORDER    (g_pal.border)
#define C_TEXT      (g_pal.text)
#define C_DIM       (g_pal.dim)
#define C_MUTED     (g_pal.muted)
#define C_TRACK     (g_pal.track)
#define C_GRID      (g_pal.grid)
#define C_CLAUDE    (g_pal.claude)
#define C_CODEX     (g_pal.codex)
#define C_WEATHER   (g_pal.weather)
#define C_OK        (g_pal.ok)
#define C_WARN      (g_pal.warn)
#define C_CRIT      (g_pal.crit)
#define C_SUN       (g_pal.sun)
#define C_TEMP      (g_pal.temp)
#define C_RAIN      (g_pal.rain)

// 12..28 add Vietnamese letters and fall back to Montserrat; 40/48 only show digits.
LV_FONT_DECLARE(font_vi_12)
LV_FONT_DECLARE(font_vi_14)
LV_FONT_DECLARE(font_vi_16)
LV_FONT_DECLARE(font_vi_20)
LV_FONT_DECLARE(font_vi_28)
#define FONT_12 (&font_vi_12)
#define FONT_14 (&font_vi_14)
#define FONT_16 (&font_vi_16)
#define FONT_20 (&font_vi_20)
#define FONT_28 (&font_vi_28)
#define FONT_40 (&lv_font_montserrat_40)
#define FONT_48 (&lv_font_montserrat_48)

void theme_init();
void theme_apply(bool light);   // swaps g_pal + shared styles; caller rebuilds screens
bool theme_is_light();

lv_obj_t* ui_screen_create();                                    // gradient bg, not scrollable
lv_obj_t* ui_card(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h);
lv_obj_t* ui_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* txt = "");
lv_obj_t* ui_dot(lv_obj_t* parent, lv_coord_t size, lv_color_t color);
lv_obj_t* ui_deg(lv_obj_t* parent, lv_coord_t size, lv_coord_t border, lv_color_t color); // degree ring
lv_obj_t* ui_badge(lv_obj_t* parent, lv_color_t color);           // small pill label
lv_obj_t* ui_arc(lv_obj_t* parent, lv_coord_t size, lv_coord_t width);
void      ui_arc_set(lv_obj_t* arc, float pct, lv_color_t color, bool animate);
lv_obj_t* ui_bar(lv_obj_t* parent, lv_coord_t w, lv_coord_t h);
void      ui_bar_set(lv_obj_t* bar, float pct, lv_color_t color);
lv_obj_t* ui_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w);
void      ui_set_text(lv_obj_t* label, const char* txt);          // only touches LVGL if changed
void      ui_set_color(lv_obj_t* label, lv_color_t c);

lv_color_t ui_level_color(float pct, lv_color_t normal);          // warn/crit thresholds from cfg
lv_color_t ui_dim_color(lv_color_t c, uint8_t keep);              // mix toward card bg (keep 0..255)

// Chart helpers: area fill under line series + dashed warn/crit guide lines
void ui_chart_style_line(lv_obj_t* chart);
void ui_chart_enable_area(lv_obj_t* chart);
void ui_chart_enable_thresholds(lv_obj_t* chart);                 // reads warn/crit from g_ui.cfg

// Time / formatting
uint32_t ui_now();                                    // epoch s, 0 if clock not synced
void fmt_pct(char* b, size_t n, float pct);           // "37%" | "--"
// compact: short Vietnamese units for narrow labels ("3ng 22g", "4g 59p"); full: "3 ngày 22 giờ"
void fmt_dur(char* b, size_t n, int32_t s, bool compact = false);           // "2h 13m" | "4d 3h" | "45m" | "<1m"
void fmt_reset(char* b, size_t n, uint32_t reset, bool compact = false);    // "2h 13m" | "now" | "--"
void fmt_ago(char* b, size_t n, uint32_t t, bool compact = false);          // "just now" | "3m ago" | "never"
void fmt_temp(char* b, size_t n, float t);            // "25" | "--"
void fmt_hhmm(char* b, size_t n, uint32_t t);         // local "06:12" | "--:--"
const char* fmt_wday(uint32_t t);                     // local "Mon" | "---"
