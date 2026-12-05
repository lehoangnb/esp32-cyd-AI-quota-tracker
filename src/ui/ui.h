// TFT UI (LVGL v8). Owner: W2. Interface fixed by docs/CONTRACT.md §4.
#pragma once

void ui_init();   // build top bar / dots and the first page
void ui_loop();   // call from loop(): lv_timer_handler + refresh from AppState
