// WiFi manager (W1): STA with 20 s timeout -> AP "AIQ-Setup-XXXX" + DNS captive portal; mDNS "aiq".
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

#define WIFI_AP_IP_STR    "192.168.4.1"
#define WIFI_AP_PASS      ""          // open AP; set to "aiqsetup" for WPA2 (min 8 chars)
#define WIFI_MDNS_HOST    "aiq"

void wifi_begin();        // net task: start STA (or AP if no SSID configured)
void wifi_loop();         // net task: call every <=50 ms (services DNS in AP mode)
bool wifi_sta_ok();       // STA connected with an IP
bool wifi_ap_active();    // setup AP running

// GET /api/wifi/scan helper (AsyncTCP task). Starts an async scan if none is available and fills
// {"scanning":true}; otherwise fills {"networks":[{ssid,rssi,secure}]} (deduped, strongest first).
void wifi_scan_json(JsonDocument& out);
