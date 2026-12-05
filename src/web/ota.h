// OTA firmware update: POST /api/ota (needs a WebUI login) + boot rollback protection.
#pragma once

class AsyncWebServer;

void ota_register(AsyncWebServer& server);
// Confirms the running image so the bootloader keeps it. Cheap no-op after the first call.
void ota_mark_valid();
