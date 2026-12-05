// Display + touch + LVGL port for ESP32-3248S035. Owner: W2.
//
// Flush path: LVGL renders RGB565 big-endian (LV_COLOR_16_SWAP=1) into two DMA-capable partial
// buffers (480 x 10 px each). flush_cb hands the buffer to LovyanGFX pushImageDMA as swap565_t
// (no conversion, DMA streams straight from the LVGL buffer) and returns immediately, so LVGL
// renders the next band while the previous one is on the wire. The SPI transaction is closed
// on the last band of every refresh (endWrite waits for DMA), which releases HSPI for the
// XPT2046 that shares the bus — touch is only polled between refreshes.
#include "display.h"
#include "display_port.h"
#include "lgfx_cyd35.h"

#include <lvgl.h>
#include <Preferences.h>
#include <esp_heap_caps.h>

#include "../config.h"
#include "../ui/ui_theme.h"

#define DISP_W 480
#define DISP_H 320
#define DISP_BUF_LINES 10   // 2 x 9.6 KB; 20 lines starved mbedTLS of heap

static LGFX_CYD35          lcd;
static lv_disp_draw_buf_t  s_draw_buf;
static lv_disp_drv_t       s_disp_drv;
static lv_indev_drv_t      s_indev_drv;
static bool                s_inited = false;
static uint8_t             s_brightness = 80;
static uint32_t            s_last_touch_ms = 0;
static bool                s_have_touch = false;

static const char* NVS_NS  = "aiqtouch";
static const char* NVS_KEY = "cal";

// ---------------------------------------------------------------------------------------------
static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  const int32_t w = a->x2 - a->x1 + 1;
  const int32_t h = a->y2 - a->y1 + 1;
  if (lcd.getStartCount() == 0) lcd.startWrite();
  lcd.pushImageDMA(a->x1, a->y1, w, h, (const lgfx::swap565_t*)&px->full);
  if (lv_disp_flush_is_last(drv)) lcd.endWrite();   // waits for DMA, frees the shared bus
  lv_disp_flush_ready(drv);
}

static void touch_read_cb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int32_t x, y;
  if (lcd.getTouch(&x, &y)) {
    s_last_touch_ms = millis();
    s_have_touch = true;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= lcd.width())  x = lcd.width() - 1;
    if (y >= lcd.height()) y = lcd.height() - 1;
    data->point.x = (lv_coord_t)x;
    data->point.y = (lv_coord_t)y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

// ---------------------------------------------------------------------------------------------
bool display_touch_recent(uint32_t timeout_ms) {
  return s_have_touch && millis() - s_last_touch_ms < timeout_ms;
}

static bool load_touch_cal() {
#if !(defined(TOUCH_CAPACITIVE) && TOUCH_CAPACITIVE)
  Preferences p;
  if (!p.begin(NVS_NS, true)) return false;
  uint16_t cal[8];
  bool ok = p.getBytesLength(NVS_KEY) == sizeof(cal) && p.getBytes(NVS_KEY, cal, sizeof(cal)) == sizeof(cal);
  p.end();
  if (ok) lcd.setTouchCalibrate(cal);
  return ok;
#else
  return false;
#endif
}

bool display_touch_is_resistive() {
#if defined(TOUCH_CAPACITIVE) && TOUCH_CAPACITIVE
  return false;
#else
  return true;
#endif
}

bool display_touch_calibrate() {
#if defined(TOUCH_CAPACITIVE) && TOUCH_CAPACITIVE
  return false;
#else
  if (lcd.getStartCount()) lcd.endWrite();
  uint16_t cal[8];
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setFont(&fonts::Font2);
  lcd.drawString("Touch calibration: tap each arrow tip", lcd.width() / 2, lcd.height() / 2 - 10);
  lcd.drawString("(use a stylus for best accuracy)", lcd.width() / 2, lcd.height() / 2 + 12);
  lcd.calibrateTouch(cal, TFT_WHITE, TFT_BLACK, 24);
  Preferences p;
  if (p.begin(NVS_NS, false)) {
    p.putBytes(NVS_KEY, cal, sizeof(cal));
    p.end();
  }
  lcd.fillScreen(TFT_BLACK);
  return true;
#endif
}

void display_touch_clear_calibration() {
  Preferences p;
  if (p.begin(NVS_NS, false)) {
    p.remove(NVS_KEY);
    p.end();
  }
}

// ---------------------------------------------------------------------------------------------
void display_set_brightness(uint8_t pct) {
  if (pct > 100) pct = 100;
  s_brightness = pct;
  if (!s_inited) return;
  // Perceptual curve: PWM ~ pct^2, never fully off unless 0 was requested.
  uint32_t v = (uint32_t)pct * pct * 255 / 10000;
  if (pct > 0 && v < 3) v = 3;
  lcd.setBrightness((uint8_t)v);
}

uint8_t display_get_brightness() { return s_brightness; }

void display_set_flip(bool flip) {
  if (!s_inited) return;
  uint8_t r = flip ? 3 : 1;
  if (lcd.getRotation() == r) return;
  if (lcd.getStartCount()) lcd.endWrite();
  lcd.setRotation(r);
  lv_obj_invalidate(lv_scr_act());
  lv_obj_invalidate(lv_layer_top());
}

void display_init() {
  const AppConfig& cfg = config_get();

  lcd.init();
  lcd.setRotation(cfg.display.flip ? 3 : 1);   // landscape 480x320
  lcd.setColorDepth(16);
  lcd.fillScreen(lcd.color565(0x0B, 0x10, 0x20));
  s_inited = true;

  const bool have_cal = load_touch_cal();
  display_set_brightness(cfg.display.brightness < 5 ? 5 : cfg.display.brightness);

  // Resistive board: holding a finger on the screen while powering up forces calibration.
  if (display_touch_is_resistive()) {
    int32_t x, y;
    uint32_t t0 = millis();
    bool held = lcd.getTouch(&x, &y);
    while (held && millis() - t0 < 1500) { delay(50); held = lcd.getTouch(&x, &y); }
    if (held) display_touch_calibrate();
    (void)have_cal;
  }

  lv_init();

  const size_t buf_px = DISP_W * DISP_BUF_LINES;
  lv_color_t* b1 = (lv_color_t*)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  lv_color_t* b2 = (lv_color_t*)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  size_t n = buf_px;
  if (!b1) {  // extremely low memory: fall back to a single small buffer
    n = DISP_W * 8;
    b1 = (lv_color_t*)heap_caps_malloc(n * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (b2) { heap_caps_free(b2); b2 = nullptr; }
  }
  lv_disp_draw_buf_init(&s_draw_buf, b1, b2, n);

  lv_disp_drv_init(&s_disp_drv);
  s_disp_drv.hor_res  = lcd.width();
  s_disp_drv.ver_res  = lcd.height();
  s_disp_drv.flush_cb = flush_cb;
  s_disp_drv.draw_buf = &s_draw_buf;
  lv_disp_t* disp = lv_disp_drv_register(&s_disp_drv);

  lv_theme_t* th = lv_theme_default_init(disp, lv_color_hex(0x4FC3F7), lv_color_hex(0xD97757),
                                         true, FONT_14);
  lv_disp_set_theme(disp, th);

  lv_indev_drv_init(&s_indev_drv);
  s_indev_drv.type    = LV_INDEV_TYPE_POINTER;
  s_indev_drv.read_cb = touch_read_cb;
  s_indev_drv.gesture_min_velocity = 3;
  s_indev_drv.gesture_limit        = 40;
  lv_indev_drv_register(&s_indev_drv);
}
