// W2-internal extras of the display layer (used by src/ui only; not part of the shared contract).
#pragma once
#include <Arduino.h>

uint8_t display_get_brightness();           // last value set, 0..100
void    display_set_flip(bool flip);        // landscape 1 <-> 3 at runtime, touch follows
bool    display_touch_recent(uint32_t timeout_ms); // loop core; false until the first actual touch
bool    display_touch_is_resistive();
// Resistive only: blocking 4-corner calibration drawn directly by LovyanGFX, result stored in
// NVS (namespace "aiqtouch", key "cal"). Caller must invalidate the LVGL screen afterwards.
bool    display_touch_calibrate();
void    display_touch_clear_calibration();
