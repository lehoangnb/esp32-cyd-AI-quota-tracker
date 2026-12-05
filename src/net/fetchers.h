// Data fetchers run by net_task (W1). Each does ONE HTTPS request, writes g_state under lock,
// bumps the matching rev counter and returns true on success.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "app_state.h"

bool weather_fetch();
bool account_fetch(int slot);

// Shared helpers (fetchers.cpp / push.cpp)
void quota_set_error(int slot, const char* err);          // ok=false, keeps last values
void history_sample_all(uint32_t now);                       // 5-min sampler, see net_task
