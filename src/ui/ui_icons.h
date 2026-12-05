// Vector weather icons drawn with LVGL primitives (one lv_obj each, any size). W2.
#pragma once
#include <lvgl.h>
#include <stdint.h>

enum WxKind : uint8_t {
  WX_CLEAR, WX_MOSTLY_CLEAR, WX_PARTLY, WX_OVERCAST, WX_FOG, WX_DRIZZLE, WX_RAIN,
  WX_FREEZING, WX_SNOW, WX_SHOWERS, WX_THUNDER, WX_UNKNOWN
};

WxKind      wx_kind(uint8_t wmo_code);
const char* wx_text(uint8_t wmo_code);                 // ASCII description

lv_obj_t* wx_icon_create(lv_obj_t* parent, lv_coord_t size);
void      wx_icon_set(lv_obj_t* icon, uint8_t wmo_code, bool is_day, bool valid = true);
