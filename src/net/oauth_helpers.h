#pragma once
#include <string>
#include <stdint.h>
#include <ArduinoJson.h>
#include <mbedtls/sha256.h>

namespace oauth {
inline std::string base64url(const uint8_t* data, size_t n) {
  static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string out;
  out.reserve((n * 4 + 2) / 3);
  uint32_t bits = 0; unsigned count = 0;
  for (size_t i = 0; i < n; ++i) {
    bits = (bits << 8) | data[i]; count += 8;
    while (count >= 6) { count -= 6; out += chars[(bits >> count) & 63]; }
  }
  if (count) out += chars[(bits << (6 - count)) & 63];
  return out;
}

inline bool base64url_decode(const std::string& in, std::string& out) {
  out.clear();
  if (in.size() % 4 == 1) return false;
  uint32_t bits = 0; unsigned count = 0;
  for (char c : in) {
    int v = c >= 'A' && c <= 'Z' ? c-'A' : c >= 'a' && c <= 'z' ? c-'a'+26 :
            c >= '0' && c <= '9' ? c-'0'+52 : c == '-' ? 62 : c == '_' ? 63 : -1;
    if (v < 0) { out.clear(); return false; }
    bits = (bits << 6) | (unsigned)v; count += 6;
    if (count >= 8) { count -= 8; out += char((bits >> count) & 255); }
  }
  if (count && (bits & ((1u << count) - 1))) { out.clear(); return false; }
  return true;
}

inline std::string pkce_s256(const std::string& verifier) {
  uint8_t digest[32];
  if (mbedtls_sha256_ret((const uint8_t*)verifier.data(), verifier.size(), digest, 0)) return {};
  return base64url(digest, sizeof(digest));
}

inline bool split_code(const std::string& input, const std::string& expected, std::string& code) {
  size_t begin = input.find_first_not_of(" \r\n\t");
  if (begin == std::string::npos) return false;
  size_t end = input.find_last_not_of(" \r\n\t");
  std::string s = input.substr(begin, end-begin+1);
  size_t hash = s.find('#');
  if (hash != std::string::npos && s.substr(hash+1) != expected) return false;
  code = s.substr(0, hash);
  if (code.empty() || code.size() > 2048 || code.find_first_of(" \r\n\t&#") != std::string::npos) return false;
  return true;
}

struct JwtClaims { std::string account_id; uint32_t expires = 0; };
// Claims are metadata from a TLS token response, NOT signature verification / trust decisions.
inline bool jwt_claims(const std::string& jwt, JwtClaims& claims) {
  size_t a = jwt.find('.'), b = a == std::string::npos ? a : jwt.find('.', a+1);
  if (a == std::string::npos || !a || b == std::string::npos || b == jwt.size()-1 ||
      jwt.find('.', b+1) != std::string::npos || b-a > 8192) return false;
  std::string payload;
  if (!base64url_decode(jwt.substr(a+1, b-a-1), payload)) return false;
  JsonDocument doc, filter;
  filter["exp"] = true;
  filter["https://api.openai.com/auth"]["chatgpt_account_id"] = true;
  if (deserializeJson(doc, payload, DeserializationOption::Filter(filter)) || !doc.is<JsonObject>()) return false;
  claims.account_id = doc["https://api.openai.com/auth"]["chatgpt_account_id"] | "";
  claims.expires = doc["exp"] | uint32_t(0);
  return true;
}
}
