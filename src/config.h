// Device configuration — header OWNED BY COORDINATOR (interface), config.cpp owned by W1.
// Persisted as one JSON blob in NVS (namespace "aiq", key "cfg"). See docs/CONTRACT.md §8.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "app_state.h"

enum ProvMode : uint8_t { MODE_PUSH, MODE_DIRECT, MODE_DEVICE };
inline const char* prov_mode_name(ProvMode mode) {
  return mode == MODE_DEVICE ? "device" : mode == MODE_DIRECT ? "direct" : "push";
}

struct AccountCfg {
  char id[ACC_ID_LEN] = "";
  Provider provider = PROV_CLAUDE;
  char label[ACC_LABEL_LEN] = "";
  bool    enabled = true;
  ProvMode mode = MODE_PUSH;
  String  token;                   // direct-mode bearer token
  String  account_id;              // codex only
  uint16_t interval_min = 5;
};

struct DisplayCfg {
  uint8_t brightness = 80;         // 0..100
  bool    auto_dim = true;
  uint8_t night_brightness = 15;
  uint8_t night_start = 23;        // hour 0..23
  uint8_t night_end = 6;
  bool    rotate_screens = true;
  uint16_t rotate_sec = 15;
  bool    flip = true;             // rotate 180° (default: flipped)
  String  theme = "dark";
  bool    vi = true;               // TFT language: "vi" | "en"
  bool acc_slide = true;
  uint16_t acc_slide_sec = 6;
};

struct AppConfig {
  String  device_name = "AIQ-Dash";
  String  wifi_ssid;
  String  wifi_pass;
  String  api_key;
  String  timezone = "ICT-7";      // POSIX TZ
  String  tz_label = "Asia/Ho_Chi_Minh";
  bool    imperial = false;        // units: "metric" | "imperial"
  String  city = "Hanoi";
  float   lat = 21.0285f;
  float   lon = 105.8542f;
  uint16_t weather_interval_min = 15;
  AccountCfg accounts[MAX_ACCOUNTS];
  uint8_t account_n = 2;
  AppConfig() {
    strlcpy(accounts[0].id,"claude",ACC_ID_LEN);
    strlcpy(accounts[1].id,"codex",ACC_ID_LEN);
    accounts[1].provider = PROV_CODEX;
  }
  DisplayCfg display;
  uint8_t warn_pct = 75;
  uint8_t crit_pct = 90;
  bool    led_alerts = true;
};

// Access. config_get() returns a reference valid for the program lifetime; read fields under
// state_lock() if another task may be saving concurrently (including UI snapshots).
void              config_load();                       // NVS -> g_config (defaults if absent)
bool              config_save();                       // g_config -> NVS
const AppConfig&  config_get();
// True inside the auto-dim night window (auto_dim on, clock synced). Caller holds state_lock().
bool              config_is_night();
void              config_to_json(JsonDocument& doc, bool mask_secrets);
// Merge partial JSON into config. "********" keeps existing secret. Returns true if wifi changed
// (reboot needed). Rejection fills error with no changes. Bumps g_state.rev_config on success.
bool              config_merge_json(JsonVariantConst in, String* error = nullptr);
// Caller holds state_lock(); used by auth endpoints without replacing the list.
void              config_device_mode(int slot);
void              config_factory_reset();
