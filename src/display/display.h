// Display + touch + LVGL port. Owner: W2. Interface fixed by docs/CONTRACT.md §4.
#pragma once
#include <Arduino.h>

void display_init();                        // LovyanGFX + LVGL init, backlight on, touch init
void display_set_brightness(uint8_t pct);   // 0..100
