#include "http_util.h"
#include "tls_roots.h"
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_heap_caps.h>

// Gate on byte-addressable heap: ESP.getFreeHeap() also counts ~24 KB of IRAM that mbedTLS cannot
// use. A verified handshake needs ~60 KB of it; the rest is headroom for concurrent web requests.
static const uint32_t TLS_MIN_BLOCK = 32000;   // two ~17 KB buffers; boots often settle at 34.8 KB
static const uint32_t TLS_MIN_FREE = 68000;
static const uint32_t TLS_HEAP_CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

static uint32_t tls_free() { return heap_caps_get_free_size(TLS_HEAP_CAPS); }
static uint32_t tls_block() { return heap_caps_get_largest_free_block(TLS_HEAP_CAPS); }

bool tls_heap_ready(uint32_t wait_ms) {
  uint32_t t0 = millis();
  for (;;) {
    if (tls_free() >= TLS_MIN_FREE && tls_block() >= TLS_MIN_BLOCK) return true;
    if (millis() - t0 >= wait_ms) return false;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void tls_pin(WiFiClientSecure& client, bool rsa) {
  client.setCACert(rsa ? AI_TLS_ROOTS_RSA : AI_TLS_ROOTS_EC);
}

static int get_json(const char* url, const HttpHeader* hdrs, size_t nhdrs, JsonDocument& doc,
                    const JsonDocument& filter, char* err, size_t errlen, bool rsa, int& tls);

// HTTPC_ERROR_CONNECTION_REFUSED (-1) means the TCP connect or TLS handshake failed before the request
// was sent (WiFi hiccup, SYN lost, peer RST). A GET is idempotent, so retry a couple of times here
// instead of surfacing a transient error and waiting for the job backoff.
int https_get_json(const char* url, const HttpHeader* hdrs, size_t nhdrs,
                   JsonDocument& doc, const JsonDocument& filter, char* err, size_t errlen) {
  bool rsa = false;
  for (int attempt = 1;;) {
    int tls = 0;
    int code = get_json(url, hdrs, nhdrs, doc, filter, err, errlen, rsa, tls);
    if (tls == TLS_ERR_CERT) {
      if (rsa) return code;
      rsa = true;   // ECC roots rejected the chain: try the RSA bundle
      continue;
    }
    if (code != HTTPC_ERROR_CONNECTION_REFUSED || attempt >= 3) return code;
    log_w("GET connect failed (%s), retry %d", err, attempt);
    attempt++;
    vTaskDelay(pdMS_TO_TICKS(1500 * (attempt - 1)));
  }
}

static int get_json(const char* url, const HttpHeader* hdrs, size_t nhdrs, JsonDocument& doc,
                    const JsonDocument& filter, char* err, size_t errlen, bool rsa, int& tls) {
  tls = 0;
  err[0] = 0;
  if (!tls_heap_ready(3000)) {
    snprintf(err, errlen, "low memory (%u/%u)", (unsigned)tls_free(), (unsigned)tls_block());
    return -100;
  }
  WiFiClientSecure client;
  if (!strncmp(url, "https://api.open-meteo.com/", 27)) client.setInsecure();   // public data, no secrets
  else tls_pin(client, rsa);
  HTTPClient http;
  http.useHTTP10(true);          // no chunked encoding -> raw JSON on the stream
  http.setReuse(false);
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  if (!http.begin(client, url)) {
    snprintf(err, errlen, "bad url");
    return -1;
  }
  for (size_t i = 0; i < nhdrs; i++) {
    if (strcasecmp(hdrs[i].name, "User-Agent") == 0) http.setUserAgent(hdrs[i].value);
    else http.addHeader(hdrs[i].name, hdrs[i].value);
  }
  int code = http.GET();
  if (code != 200) {
    if (code < 0) {
      char b[8]; tls = client.lastError(b, sizeof(b));
      if (tls == TLS_ERR_CERT) snprintf(err, errlen, "TLS cert not trusted");
      // start_ssl_client() returns a bare -1 for socket/connect/select failures (no mbedTLS code)
      else if (tls == -1) snprintf(err, errlen, "TCP connect failed");
      else if (tls < 0) snprintf(err, errlen, "%s (tls -0x%04X)", HTTPClient::errorToString(code).c_str(), (unsigned)(-tls));
      else snprintf(err, errlen, "%s", HTTPClient::errorToString(code).c_str());
    }
    else snprintf(err, errlen, "HTTP %d", code);
    http.end();
    return code;
  }
  doc.clear();
  DeserializationError e = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (e) {
    snprintf(err, errlen, "json: %s", e.c_str());
    return -101;
  }
  return 200;
}

// days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's algorithm)
static int32_t days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int32_t)doe - 719468;
}

uint32_t parse_iso8601(const char* s) {
  if (!s || !*s) return 0;
  int Y, M, D, h = 0, m = 0, sec = 0, n = 0;
  if (sscanf(s, "%4d-%2d-%2d%n", &Y, &M, &D, &n) != 3) return 0;
  const char* p = s + n;
  if (*p == 'T' || *p == ' ') {
    int n2 = 0;
    if (sscanf(p + 1, "%2d:%2d:%2d%n", &h, &m, &sec, &n2) < 2) return 0;
    if (n2 == 0) {  // "HH:MM" only
      sscanf(p + 1, "%2d:%2d%n", &h, &m, &n2);
    }
    p += 1 + n2;
    if (*p == '.') { p++; while (*p >= '0' && *p <= '9') p++; }
  }
  int32_t off = 0;
  if (*p == '+' || *p == '-') {
    int oh = 0, om = 0;
    int sign = (*p == '-') ? -1 : 1;
    if (sscanf(p + 1, "%2d:%2d", &oh, &om) < 1) sscanf(p + 1, "%2d%2d", &oh, &om);
    off = sign * (oh * 3600 + om * 60);
  }
  if (M < 1 || M > 12 || D < 1 || D > 31) return 0;
  int64_t t = (int64_t)days_from_civil(Y, M, D) * 86400 + h * 3600 + m * 60 + sec - off;
  return t > 0 ? (uint32_t)t : 0;
}

float json_float(JsonVariantConst v, float def) {
  if (v.isNull()) return def;
  if (v.is<float>() || v.is<long>()) return v.as<float>();
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    char* end;
    float f = strtof(s, &end);
    return end != s ? f : def;
  }
  return def;
}

uint32_t json_u32(JsonVariantConst v) {
  double d;
  if (v.is<double>() || v.is<long>()) d = v.as<double>();
  else if (v.is<const char*>()) d = strtod(v.as<const char*>(), nullptr);
  else return 0;
  return (d > 0 && d < 4294967295.0) ? (uint32_t)d : 0;
}
