// WebUI login: one password (salted SHA-256 in NVS) + in-RAM session tokens.
// Only the dashboard data is public; everything else needs the X-Session header.
#pragma once

class AsyncWebServer;
class AsyncWebServerRequest;

void web_auth_register(AsyncWebServer& server);   // /api/session, /api/login, /api/logout, /api/password
bool web_auth_ok(AsyncWebServerRequest* req);     // valid session
bool web_auth_require(AsyncWebServerRequest* req);// same, but replies 401 when not logged in
void web_auth_reset();                            // forget password + sessions (factory reset, TFT button)
