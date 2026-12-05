// OTA firmware update: password-protected /api/ota* endpoints + boot rollback protection.
#pragma once

class AsyncWebServer;

void ota_register(AsyncWebServer& server);
void ota_password_clear();   // factory reset
// Confirms the running image so the bootloader keeps it. Cheap no-op after the first call.
void ota_mark_valid();
