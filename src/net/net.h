// Network subsystem public API (W1). Everything here runs/starts on core 0.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// Start WiFi manager (STA / AP captive portal), NTP and the `net_task` (pinned to core 0) that
// schedules weather + direct-mode quota fetches and history sampling. Call once from setup()
// after config_load().
void net_start();

// Current UTC epoch seconds, or 0 if the clock is not yet NTP-synced.
uint32_t net_now();

// Apply a bridge push payload (CONTRACT §7 POST /api/push). Safe to call from the AsyncTCP task:
// takes state_lock(), no I/O. Returns false and fills `err` on invalid payload.
bool net_apply_push(JsonVariantConst body, char* err, size_t errlen);
