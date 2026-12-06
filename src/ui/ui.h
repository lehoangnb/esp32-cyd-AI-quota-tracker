// TFT UI (LVGL v8). Owner: W2. Interface fixed by docs/CONTRACT.md §4.
#pragma once
#include <stdint.h>

void ui_init();   // build top bar / dots and the first page
uint32_t ui_loop();   // call from loop(): lv_timer_handler + refresh from AppState; returns ms until LVGL needs to run again
uint8_t ui_page_count();
void ui_show_page(uint8_t index);   // instant switch (no slide), for screenshots
