#pragma once
#include "app_state.h"
#include <ArduinoJson.h>

const char* auth_state_name(AuthState state);
void auth_init();                        // load NVS once, before starting net task
void auth_tick(bool connected);          // net_task only; sequential TLS operations
bool auth_start_codex(int slot);                 // queue only
bool auth_start_claude(int slot, String& url);      // PKCE in RAM, no network
bool auth_finish_claude(int slot, const String& code, String& error);
bool auth_setup_claude(int slot, const String& token);
void auth_logout(int slot);             // invalidate in-flight work and erase NVS immediately
void auth_factory_reset();               // invalidate in-flight requests + clear entire auth namespace
void auth_status_json(JsonDocument& doc);
bool auth_credentials(int slot, String& access, String& account); // net_task only
bool auth_refresh(int slot, bool force = false); // net_task only; force = one 401 recovery
void auth_usage_error(int slot, int http_code);

void auth_cancel();
// Caller holds state_lock(); credentials/generations and pending ownership follow the slot.
void auth_swap_slots(int a, int b);

uint32_t auth_generation(int slot);

void auth_new_slot(int slot);
