// AI Quota + Weather Dashboard — ESP32-3248S035 (CYD 3.5"). Entry point (W1).
// Core 1: Arduino loop -> LVGL/UI (W2). Core 0: net_task (WiFi/NTP/HTTPS) + AsyncTCP web server.
#include <Arduino.h>
#include "app_state.h"
#include "config.h"
#include "display/display.h"
#include "ui/ui.h"
#include "net/net.h"
#include "net/auth.h"
#include "web/web_server.h"
#include "web/ota.h"

// RGB status LED, active LOW
#define LED_R 4
#define LED_G 16
#define LED_B 17

static void led_set(bool r, bool g, bool b) {
  digitalWrite(LED_R, r ? LOW : HIGH);
  digitalWrite(LED_G, g ? LOW : HIGH);
  digitalWrite(LED_B, b ? LOW : HIGH);
}

// Target backlight from config: night window (local time) when auto_dim, else day brightness.
static uint8_t target_brightness() {
  StateGuard g;
  const DisplayCfg& d = config_get().display;
  return config_is_night() ? d.night_brightness : d.brightness;
}

// LED: green < warn <= amber < crit <= red, by the highest known % among enabled providers.
static void led_update() {
  bool en;
  float maxp = -1;
  uint8_t warn, crit;
  {
    StateGuard g;
    const AppConfig& c = config_get();
    en = c.led_alerts;
    warn = c.warn_pct;
    crit = c.crit_pct;
    for (uint8_t i = 0; i < c.account_n; i++) {
      if (!c.accounts[i].enabled || !g_state.acc[i].quota.updated) continue;
      maxp = max(maxp, max(g_state.acc[i].quota.five_hour.pct, g_state.acc[i].quota.seven_day.pct));
    }
  }
  if (!en || maxp < 0) led_set(false, false, false);
  else if (maxp >= crit) led_set(true, false, false);
  else if (maxp >= warn) led_set(true, true, false);    // amber = R+G
  else led_set(false, true, false);
}

void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.printf("\nAIQ-Dash fw %s, heap %u\n", FW_VERSION, ESP.getFreeHeap());

  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  led_set(false, false, false);

  state_init();
  config_load();
  auth_init();
  display_init();
  display_set_brightness(config_get().display.brightness);
  ui_init();
  net_start();
  web_init();
  uint8_t accounts;
  { StateGuard g; accounts = config_get().account_n; }
  Serial.printf("boot heap=%u maxblk=%u accounts=%u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap(), accounts);
}

// Serial dev commands (115200): "shot" dumps the screen (tools/screenshot.py), "page <n>" shows page n,
// "theme dark|light|auto" switches the TFT theme until reboot.
static void serial_cmd() {
  static char buf[24];
  static uint8_t n = 0;
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c != '\n' && c != '\r') { if (n < sizeof(buf) - 1) buf[n++] = c; continue; }
    buf[n] = 0;
    n = 0;
    if (!strcmp(buf, "shot")) display_screenshot_serial();
    else if (!strncmp(buf, "theme ", 6)) {   // RAM only (not saved): reboot restores the stored theme
      JsonDocument doc;
      doc["display"]["theme"] = buf + 6;
      { StateGuard g; config_merge_json(doc.as<JsonVariantConst>()); }
      Serial.printf("theme ok %s\n", buf + 6);
    }
    else if (!strncmp(buf, "page ", 5)) {
      ui_show_page((uint8_t)atoi(buf + 5));
      Serial.printf("page ok n=%u\n", ui_page_count());
    }
  }
}

void loop() {
  const uint32_t lv_idle = ui_loop();
  serial_cmd();

  static uint32_t reboot_at = 0;
  bool reboot_requested; uint32_t config_rev;
  { StateGuard g; reboot_requested=g_state.req_reboot; config_rev=g_state.rev_config; }
  if (reboot_requested && !reboot_at) reboot_at = millis() + 1000;   // let the HTTP reply go out
  if (reboot_at && (int32_t)(millis() - reboot_at) >= 0) {
    ota_mark_valid();               // a requested reboot is not a crash: keep this image
    Serial.println("rebooting");
    Serial.flush();
    ESP.restart();
  }

  if (millis() > 30000) ota_mark_valid();   // stayed up: confirm a freshly flashed image

  static uint32_t t_1s = 0;
  static int16_t last_bl = -1;
  static uint32_t last_cfg_rev = 0;
  uint32_t now = millis();
  if (now - t_1s >= 1000 || config_rev != last_cfg_rev) {
    t_1s = now;
    last_cfg_rev = config_rev;
    uint8_t b = target_brightness();
    if (b != last_bl) {
      display_set_brightness(b);
      last_bl = b;
    }
    led_update();
  }
  // Sleep only until LVGL's next timer (refresh/anim/indev) is due: a fixed delay(5) added up to
  // 5 ms of dead time to every animation frame. Always yield >= 1 tick for the idle task/WDT.
  delay(lv_idle < 1 ? 1 : lv_idle > 5 ? 5 : lv_idle);
}
