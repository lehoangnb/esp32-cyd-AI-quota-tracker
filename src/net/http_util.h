// HTTPS + JSON helpers for the net task (W1).
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

struct HttpHeader { const char* name; const char* value; };

// HTTPS GET `url` and stream-parse the
// JSON body into `doc` through `filter`. Uses HTTP/1.0 so the body is never chunked and can be fed
// straight from the socket into ArduinoJson. Returns the HTTP status code (200 = parsed OK),
// a negative HTTPClient error, or -100 (low heap) / -101 (JSON error). `err` gets a short message
// on failure. Only the net task calls this, so at most one TLS session exists at a time.
// Server certificates are verified against the pinned roots in tls_roots.h (chain + host name; this
// mbedTLS build does not check validity dates). Only the weather host, which gets no secrets, is not.
// The ECC roots match today's chains; pass rsa=true to retry after TLS_ERR_CERT.
class WiFiClientSecure;
void tls_pin(WiFiClientSecure& client, bool rsa = false);
// mbedTLS error for a certificate that does not chain to a pinned root or does not match the host.
constexpr int TLS_ERR_CERT = -0x2700;

int https_get_json(const char* url, const HttpHeader* hdrs, size_t nhdrs,
                   JsonDocument& doc, const JsonDocument& filter, char* err, size_t errlen);

// mbedTLS here uses 16 KB in + 16 KB out record buffers; a verified handshake peaks around 60 KB of
// byte-addressable heap (measured on the CYD).
// Waits up to `wait_ms` for the WebUI/LVGL to release transient heap. False = still too low.
bool tls_heap_ready(uint32_t wait_ms);

// ISO-8601 "2026-12-05T10:00:00.123+00:00" / "...Z" -> UTC epoch seconds; 0 if null/invalid.
uint32_t parse_iso8601(const char* s);

// JSON number (or numeric string) -> float, `def` if null/missing.
float json_float(JsonVariantConst v, float def);
// JSON number -> uint32 epoch (via double: floats lose ~2 min of precision at 1.7e9). 0 if invalid.
uint32_t json_u32(JsonVariantConst v);
