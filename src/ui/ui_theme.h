// Colors, shared styles, widget helpers and formatters (W2).
#pragma once
#include <lvgl.h>
#include <stddef.h>

// Palette (CONTRACT §9)
#define C_BG        lv_color_hex(0x0B1020)
#define C_BG2       lv_color_hex(0x131A35)
#define C_CARD      lv_color_hex(0x161D33)
#define C_CARD2     lv_color_hex(0x11172A)
#define C_BORDER    lv_color_hex(0x262F4D)
#define C_TEXT      lv_color_hex(0xE8ECF6)
#define C_DIM       lv_color_hex(0x8D97B5)
#define C_MUTED     lv_color_hex(0x56617F)
#define C_TRACK     lv_color_hex(0x252D48)
#define C_GRID      lv_color_hex(0x1F2742)
#define C_CLAUDE    lv_color_hex(0xD97757)
#define C_CODEX     lv_color_hex(0x10A37F)
#define C_WEATHER   lv_color_hex(0x4FC3F7)
#define C_OK        lv_color_hex(0x22C55E)
#define C_WARN      lv_color_hex(0xF59E0B)
#define C_CRIT      lv_color_hex(0xEF4444)
#define C_SUN       lv_color_hex(0xFBBF24)
#define C_TEMP      lv_color_hex(0xFBBF24)
#define C_RAIN      lv_color_hex(0x60A5FA)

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
void fmt_dur(char* b, size_t n, int32_t s);           // "2h 13m" | "4d 3h" | "45m" | "<1m"
void fmt_reset(char* b, size_t n, uint32_t reset);    // "2h 13m" | "now" | "--"
void fmt_ago(char* b, size_t n, uint32_t t);          // "just now" | "3m ago" | "never"
void fmt_temp(char* b, size_t n, float t);            // "25" | "--"
void fmt_hhmm(char* b, size_t n, uint32_t t);         // local "06:12" | "--:--"
const char* fmt_wday(uint32_t t);                     // local "Mon" | "---"
