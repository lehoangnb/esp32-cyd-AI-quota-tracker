// Display + touch + LVGL port for ESP32-3248S035. Owner: W2.
//
// Flush path: LVGL renders RGB565 big-endian (LV_COLOR_16_SWAP=1) into two DMA-capable partial
// buffers (480 x DISP_BUF_LINES px each). flush_cb hands the buffer to LovyanGFX pushImageDMA as swap565_t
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
#ifndef DISP_BUF_LINES
#define DISP_BUF_LINES 10   // 2 x 9.6 KB. 16 lines drew a little faster but left mbedTLS (now also
                            // verifying certificates) too little heap.
#endif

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
#if defined(AIQ_PERF_LOG) && AIQ_PERF_LOG
static uint32_t s_flush_us = 0, s_bands = 0;   // time spent inside flush_cb (SPI setup + DMA wait)
#endif

// ---------------------------------------------------------------------------------------------
// Hardware-scroll page slide.
//
// A software slide (lv_scr_load_anim MOVE_*) re-renders all 480x320 px every frame (~85 ms on
// this board -> ~10 fps). Instead the ST7796 scrolls its own frame memory: its vertical scroll
// axis is the 480 px one, which is horizontal in landscape. The old page stays in GRAM untouched;
// each frame LVGL renders only the newly exposed column strip of the new page (written at its
// final position) and the scroll start address (VSCRSADD) is moved after the strip is on the
// panel. At the end the scroll offset is back to 0 and GRAM holds the new page 1:1.
// The top bar and dots scroll along with the page (they are part of the strips).
#ifndef LCD_HW_SCROLL
#define LCD_HW_SCROLL 1
#endif
#ifndef LCD_SCROLL_INVERT
#define LCD_SCROLL_INVERT 0   // set 1 if slides tear/run the wrong way (panel scans the other way)
#endif
#ifndef UI_SLIDE_MS
#define UI_SLIDE_MS 320
#endif

static bool    s_slide = false;
static int8_t  s_slide_dir = 1;    // +1: new page enters from the right
static int8_t  s_scroll_k = 1;     // +1: increasing VSCRSADD moves content left, -1: right
static int16_t s_rev = 0;          // columns of the new page already invalidated (revealed)
static uint8_t s_slide_anim_var;

static void lcd_cmd(uint8_t cmd, const uint8_t* data, size_t n) {
  lcd.writeCommand(cmd);
  for (size_t i = 0; i < n; i++) lcd.writeData(data[i]);
}

static void set_scroll(uint16_t vsp) {
  const uint8_t d[2] = {(uint8_t)(vsp >> 8), (uint8_t)vsp};
  lcd_cmd(0x37, d, 2);   // VSCRSADD
}

static void scroll_reset() {
  const bool open = lcd.getStartCount() == 0;
  if (open) lcd.startWrite();
  set_scroll(0);
  if (open) lcd.endWrite();
}

static uint16_t slide_vsp() {
  const int32_t m = s_rev >= DISP_W ? 0 : s_rev;
  return (s_scroll_k * s_slide_dir > 0) ? (uint16_t)m : (uint16_t)((DISP_W - m) % DISP_W);
}

static void slide_exec(void*, int32_t m) {
  if (!s_slide || m <= s_rev) return;
  if (m > DISP_W) m = DISP_W;
  lv_area_t a;
  a.y1 = 0;
  a.y2 = DISP_H - 1;
  if (s_slide_dir > 0) { a.x1 = s_rev; a.x2 = m - 1; }
  else { a.x1 = DISP_W - m; a.x2 = DISP_W - 1 - s_rev; }
  s_rev = (int16_t)m;
  _lv_inv_area(lv_disp_get_default(), &a);
}

bool display_slide_begin(int dir) {
#if LCD_HW_SCROLL
  if (!s_inited) return false;
  lv_disp_t* d = lv_disp_get_default();
  // Settle layout now: positioning the new page's objects invalidates them, and if that happened
  // in the first refresh LVGL would render the whole page only for the slide filter to drop it.
  lv_obj_update_layout(lv_scr_act());
  lv_obj_update_layout(lv_layer_top());
  d->inv_p = 0;   // drop the full-screen invalidation of the screen load: strips reveal it instead
  s_slide_dir = dir >= 0 ? 1 : -1;
  // Verified on hardware: rotation 1 scrolls content right for increasing VSCRSADD.
  s_scroll_k = lcd.getRotation() == 1 ? -1 : 1;
  if (LCD_SCROLL_INVERT) s_scroll_k = -s_scroll_k;
  s_rev = 0;
  s_slide = true;
  lv_anim_del(&s_slide_anim_var, NULL);
  lv_anim_t an;
  lv_anim_init(&an);
  lv_anim_set_var(&an, &s_slide_anim_var);
  lv_anim_set_exec_cb(&an, slide_exec);
  lv_anim_set_values(&an, 0, DISP_W);
  lv_anim_set_time(&an, UI_SLIDE_MS);
  lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
  lv_anim_start(&an);
  return true;
#else
  (void)dir;
  return false;
#endif
}

uint32_t display_slide_ms() { return UI_SLIDE_MS; }

// Ends a running slide at once (forced page load, rotation change): scroll back to 0 and let
// LVGL redraw everything 1:1.
void display_slide_abort() {
  if (!s_slide) return;
  lv_anim_del(&s_slide_anim_var, NULL);
  s_slide = false;
  scroll_reset();
  lv_obj_invalidate(lv_scr_act());
  lv_obj_invalidate(lv_layer_top());
}

// Push only the part of an area that lies inside the revealed column range.
static void flush_slide(const lv_area_t* a, lv_color_t* px) {
  const int32_t rx1 = s_slide_dir > 0 ? 0 : DISP_W - s_rev;
  const int32_t rx2 = s_slide_dir > 0 ? s_rev - 1 : DISP_W - 1;
  const int32_t x1 = LV_MAX(a->x1, rx1), x2 = LV_MIN(a->x2, rx2);
  if (x1 > x2) return;
  const int32_t w = a->x2 - a->x1 + 1;
  if (x1 == a->x1 && x2 == a->x2) {
    lcd.pushImageDMA(a->x1, a->y1, w, a->y2 - a->y1 + 1, (const lgfx::swap565_t*)&px->full);
    return;
  }
  for (int32_t y = a->y1; y <= a->y2; y++)
    lcd.pushImageDMA(x1, y, x2 - x1 + 1, 1, (const lgfx::swap565_t*)&px[(y - a->y1) * w + (x1 - a->x1)].full);
}

static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
#if defined(AIQ_PERF_LOG) && AIQ_PERF_LOG
  const uint32_t t0 = micros();
#endif
  const int32_t w = a->x2 - a->x1 + 1;
  const int32_t h = a->y2 - a->y1 + 1;
  if (lcd.getStartCount() == 0) lcd.startWrite();
  if (s_slide) flush_slide(a, px);
  else lcd.pushImageDMA(a->x1, a->y1, w, h, (const lgfx::swap565_t*)&px->full);
  if (lv_disp_flush_is_last(drv)) {
    if (s_slide) {
      set_scroll(slide_vsp());           // move the panel only once the strip is in GRAM
      if (s_rev >= DISP_W) s_slide = false;
    }
    lcd.endWrite();   // waits for DMA, frees the shared bus
  }
  lv_disp_flush_ready(drv);
#if defined(AIQ_PERF_LOG) && AIQ_PERF_LOG
  s_flush_us += micros() - t0;
  s_bands++;
#endif
}

#if defined(AIQ_PERF_LOG) && AIQ_PERF_LOG
// Build with -DAIQ_PERF_LOG=1 to print refresh stats once a second:
//   fps = refreshes/s, avg/max = ms per refresh (render + SPI), flush = ms of that spent in
//   flush_cb (SPI/DMA wait; the rest is LVGL rendering), px = avg pixels redrawn per refresh.
static void monitor_cb(lv_disp_drv_t*, uint32_t ms, uint32_t px) {
  static uint32_t t0 = 0, n = 0, ms_sum = 0, px_sum = 0, ms_max = 0, mem_peak = 0, frag_min = ~0u;
  n++; ms_sum += ms; px_sum += px;
  if (ms > ms_max) ms_max = ms;
  lv_mem_monitor_t mm;
  lv_mem_monitor(&mm);   // real pool usage incl. TLSF block overhead (max_used counts requests only)
  const uint32_t used = mm.total_size - mm.free_size;
  if (used > mem_peak) mem_peak = used;
  if (mm.free_biggest_size < frag_min) frag_min = mm.free_biggest_size;
  const uint32_t now = millis();
  if (now - t0 >= 1000) {
    Serial.printf("[lvgl] fps=%u avg=%ums max=%ums flush=%ums bands=%u px=%u heap=%u lvmem=%u peak=%u/%u minblk=%u\n",
                  n, ms_sum / n, ms_max, s_flush_us / 1000 / n, s_bands / n, px_sum / n, ESP.getFreeHeap(),
                  used, mem_peak, (unsigned)mm.total_size, frag_min);
    t0 = now; n = ms_sum = px_sum = ms_max = 0;
    s_flush_us = s_bands = 0;
  }
}
#endif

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
  display_slide_abort();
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
  display_slide_abort();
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
  {
    // VSCRDEF: whole 480-line GRAM is the scroll area (no fixed areas); start at line 0.
    static const uint8_t vscrdef[6] = {0, 0, DISP_W >> 8, DISP_W & 0xFF, 0, 0};
    lcd.startWrite();
    lcd_cmd(0x33, vscrdef, sizeof(vscrdef));
    set_scroll(0);
    lcd.endWrite();
  }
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
#if defined(AIQ_PERF_LOG) && AIQ_PERF_LOG
  s_disp_drv.monitor_cb = monitor_cb;
#endif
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

// ---------------------------------------------------------------------------------------------
void display_screenshot_serial() {
  if (!s_inited) return;
  lgfx::rgb888_t* row = (lgfx::rgb888_t*)malloc(DISP_W * sizeof(lgfx::rgb888_t));
  if (!row) return;
  display_slide_abort();
  lv_refr_now(NULL);                       // GRAM == what LVGL thinks is on screen
  if (lcd.getStartCount()) lcd.endWrite();
  const uint32_t baud = 921600;
  Serial.printf("AIQSHOT %d %d %u\n", DISP_W, DISP_H, baud);
  Serial.flush();
  delay(50);
  Serial.updateBaudRate(baud);
  delay(300);                              // host switches its port speed meanwhile
  for (int y = 0; y < DISP_H; y++) {
    lcd.readRect(0, y, DISP_W, 1, row);
    // ST7796 reads GRAM back in BGR order: swap so the host gets true RGB.
    for (int x = 0; x < DISP_W; x++) { const uint8_t t = row[x].r; row[x].r = row[x].b; row[x].b = t; }
    Serial.write((const uint8_t*)row, DISP_W * sizeof(lgfx::rgb888_t));
  }
  free(row);
  Serial.flush();
  delay(50);
  Serial.updateBaudRate(115200);
}
