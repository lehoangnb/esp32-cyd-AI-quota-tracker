// Display + touch + LVGL port. Owner: W2. Interface fixed by docs/CONTRACT.md §4.
#pragma once
#include <Arduino.h>

void display_init();                        // LovyanGFX + LVGL init, backlight on, touch init
void display_set_brightness(uint8_t pct);   // 0..100

// Dev aid: dumps the panel's GRAM over Serial as raw RGB888 (header line "AIQSHOT <w> <h> <baud>\n",
// then w*h*3 bytes at <baud>, then back to 115200). Call from the loop core only. See tools/screenshot.py.
void display_screenshot_serial();
