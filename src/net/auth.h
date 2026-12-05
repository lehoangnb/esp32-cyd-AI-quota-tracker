#pragma once
#include "app_state.h"
#include <ArduinoJson.h>

const char* auth_state_name(AuthState state);
void auth_init();                        // load NVS once, before starting net task
void auth_tick(bool connected);          // net_task only; sequential TLS operations
bool auth_start_codex();                 // queue only
bool auth_start_claude(String& url);      // PKCE in RAM, no network
bool auth_finish_claude(const String& code, String& error);
bool auth_setup_claude(const String& token);
void auth_logout(Provider p);             // invalidate in-flight work and erase NVS immediately
void auth_factory_reset();               // invalidate in-flight requests + erase both blobs
void auth_status_json(JsonDocument& doc);
bool auth_credentials(Provider p, String& access, String& account); // net_task only
bool auth_refresh(Provider p, bool force = false); // net_task only; force = one 401 recovery
void auth_usage_error(Provider p, int http_code);
