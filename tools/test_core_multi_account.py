#!/usr/bin/env python3
"""Run production multi-account lifecycle code on the host with fake NVS/HTTP/clock.

Requires g++ (or --cxx) and ArduinoJson installed by a firmware PlatformIO build.
Tests config migration/validation, retained histories, credential/login ownership,
rotated grants during reorder, stale GET/refresh results, six-slot replacement and reset.
Hardware, TLS and cryptographic correctness are intentionally outside this harness.
"""
import argparse
from pathlib import Path
import shutil
import subprocess

STUBS = {
    "Arduino.h": r'''
#pragma once
#include <string>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <sstream>
#include <iomanip>
using std::min; using std::max;
using std::isnan;
class String : public std::string {
 public:
  using std::string::string; using std::string::operator=;
  String()=default;
  String(const std::string& s):std::string(s){}
  String(float f,int digits) { std::ostringstream os; os<<std::fixed<<std::setprecision(digits)<<f; assign(os.str()); }
  bool isEmpty() const { return empty(); }
  bool startsWith(const char* p) const { return rfind(p,0)==0; }
  int indexOf(char c) const { auto i=find(c); return i==npos?-1:(int)i; }
  String substring(size_t start,size_t end=npos) const { return substr(start,end==npos?npos:end-start); }
  size_t write(uint8_t c) { push_back((char)c); return 1; }
  size_t write(const uint8_t* s,size_t n) { append((const char*)s,n); return n; }
};
inline size_t strlcpy(char* dst,const char* src,size_t n) { size_t len=strlen(src); if(n) { size_t count=std::min(len,n-1); memcpy(dst,src,count);dst[count]=0; } return len; }
inline uint32_t fake_ms=10000;
inline uint32_t millis() { return fake_ms; }
struct ESPClass { unsigned getMaxAllocHeap() { return 100000; } unsigned getFreeHeap() { return 100000; } };
#define pdMS_TO_TICKS(ms) (ms)
inline void vTaskDelay(unsigned) {}
inline ESPClass ESP;
#define log_i(...) ((void)0)
#define log_w(...) ((void)0)
#define log_e(...) ((void)0)
''',
    "esp_system.h": r'''
#pragma once
#include <cstring>
inline void esp_fill_random(void* ptr,size_t n) { static uint8_t seed=0; for(size_t i=0;i<n;++i)((uint8_t*)ptr)[i]=++seed; }
''',
    "freertos/FreeRTOS.h": r'''
#pragma once
#include <mutex>
using SemaphoreHandle_t=std::recursive_mutex*;
constexpr unsigned portMAX_DELAY=~0u;
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() { return new std::recursive_mutex; }
inline void xSemaphoreTakeRecursive(SemaphoreHandle_t m,unsigned) { m->lock(); }
inline void xSemaphoreGiveRecursive(SemaphoreHandle_t m) { m->unlock(); }
''',
    "freertos/semphr.h": r'''
#pragma once
#include "FreeRTOS.h"
''',
    "HTTPClient.h": r'''
#pragma once
#include "Arduino.h"
#include "WiFiClientSecure.h"
#include <functional>
#include <sstream>
inline std::function<void()> http_during;
inline std::string http_response;
inline int http_status=200;
class HTTPClient {
 std::istringstream stream;
 public:
 void useHTTP10(bool) {} void setReuse(bool) {} void setConnectTimeout(int) {} void setTimeout(int) {}
 bool begin(WiFiClientSecure&,const char*) { return true; }
 void addHeader(const char*,const char*) {} void setUserAgent(const char*) {} void end() {}
 int run() { auto callback=std::move(http_during);http_during=nullptr;if(callback)callback();stream.str(http_response);return http_status; }
 int POST(String&) { return run(); } int GET() { return run(); }
 std::istringstream& getStream() { return stream; }
 static String errorToString(int) { return "fake HTTP error"; }
};
''',
    "esp_heap_caps.h": r'''
#pragma once
#include <cstddef>
#define MALLOC_CAP_8BIT 4
#define MALLOC_CAP_INTERNAL 2048
inline size_t heap_caps_get_free_size(unsigned) { return 100000; }
inline size_t heap_caps_get_largest_free_block(unsigned) { return 100000; }
''',
    "mbedtls/sha256.h": r'''
#pragma once
#include <cstdint>
#include <cstring>
// State/lifecycle tests only. Cryptographic behavior is outside this host harness.
inline int mbedtls_sha256_ret(const uint8_t*,size_t,uint8_t* out,int) { memset(out,42,32);return 0; }
''',
    "Preferences.h": r'''
#pragma once
#include <map>
#include <string>
#include <cstring>
class Preferences {
 std::string ns;
 public:
 inline static std::map<std::string,std::map<std::string,std::string>> data;
 bool begin(const char* name,bool) { ns=name; return true; }
 void end() {}
 bool isKey(const char* key) { return data[ns].count(key); }
 size_t getBytesLength(const char* key) { return data[ns][key].size(); }
 size_t getBytes(const char* key,void* ptr,size_t n) { auto& s=data[ns][key]; n=std::min(n,s.size());memcpy(ptr,s.data(),n);return n; }
 size_t putBytes(const char* key,const void* ptr,size_t n) { data[ns][key]=std::string((const char*)ptr,n);return n; }
 bool remove(const char* key) { return data[ns].erase(key); }
 bool clear() { data[ns].clear();return true; }
};
''',
    "WiFiClientSecure.h": r'''
#pragma once
class WiFiClientSecure { public: void setInsecure() {} void setCACert(const char*) {} int lastError(char*,unsigned) { return 0; } };
''',
}

CHECK = r'''
#include "config.h"
#include "net/auth.h"
#include "net/net.h"
#include "net/fetchers.h"
#include "net/http_util.h"
#include <Preferences.h>
#include <HTTPClient.h>
#include <cassert>
#include <iostream>
uint32_t net_now() { return 1800000000; }
void merge(const char* json) { JsonDocument d; assert(!deserializeJson(d,json)); String err; config_merge_json(d.as<JsonVariantConst>(),&err); assert(err.empty()); }
JsonDocument snapshot() { JsonDocument d;auth_status_json(d);return d; }
int main() {
 state_init();
 // Boot from legacy stored config and legacy auth blob without changing the NVS keys.
 Preferences::data["aiq"]["cfg"]=R"({"claude":{"mode":"device"},"codex":{"direct":true,"token":"direct-codex"}})";
 Preferences::data["aiqauth"]["claude"]=R"({"access":"old-access","refresh":"old-refresh","expires":1800000010,"method":1})";
 config_load();auth_init();
 assert(config_get().account_n==2);
 assert(account_find("claude")==0 && account_find("codex")==1);
 assert(config_get().accounts[1].mode==MODE_DIRECT);
 String access,upstream;
 assert(auth_credentials(0,access,upstream) && access=="old-access");
 // A real refresh response rotating during reorder must persist to the same id.
 http_response=R"({"access_token":"rotated-access","refresh_token":"rotated-refresh","expires_in":3600})";
 http_during=[] { merge(R"({"accounts":[{"id":"codex"},{"id":"claude"}]})"); };
 assert(auth_refresh(0,true));
 assert(account_find("claude")==1);
 assert(auth_credentials(1,access,upstream) && access=="rotated-access");
 assert(Preferences::data["aiqauth"]["claude"].find("rotated-refresh")!=std::string::npos);
 assert(Preferences::data["aiqauth"].count("codex")==0);
 // Details/quota/auth follow IDs. Mask merge keeps the correct credential after reorder.
 g_state.acc[1].quota.five_hour.pct=37;
 g_state.acc[1].tokens.lifetime=12;
 merge(R"({"accounts":[{"id":"claude","token":"secret-a"},{"id":"codex","token":"secret-b"},{"id":"work","provider":"claude"}]})");
 assert(g_state.acc[0].tokens.lifetime==12 && g_state.acc[0].quota.five_hour.pct==37);
 merge(R"({"accounts":[{"id":"codex","token":"********"},{"id":"work"},{"id":"claude","token":"********"}]})");
 assert(config_get().accounts[0].token=="secret-b");assert(config_get().accounts[2].token=="secret-a");
 // Single owner, login survives reorder, cancel restores the previous grant.
 String url;
 assert(auth_start_claude(2,url));assert(!auth_start_codex(0));
 merge(R"({"accounts":[{"id":"claude"},{"id":"codex"},{"id":"work"}]})");
 assert(g_state.login.slot==0);
 assert(snapshot()["login"]["account"]=="claude");
 auth_cancel(); assert(g_state.login.slot==-1);
 assert(auth_credentials(0,access,upstream) && access=="rotated-access");
 // A usage GET that finishes after slot replacement must not change the replacement slot.
 merge(R"({"claude":{"mode":"direct","token":"direct-a"}})");
 http_response=R"({"five_hour":{"utilization":88},"seven_day":{"utilization":55}})";
 http_during=[] { merge(R"({"accounts":[{"id":"work"},{"id":"codex"},{"id":"claude"}]})"); };
 assert(!account_fetch(0));assert(g_state.acc[0].quota.five_hour.pct==-1);assert(g_state.acc[2].quota.five_hour.pct==37);
 // Successful fetch and error path are both guarded; provider-only pushes target the first.
 assert(account_fetch(2));assert(g_state.acc[2].quota.five_hour.pct==88);
 http_status=401;http_during=[] { merge(R"({"accounts":[{"id":"claude"},{"id":"codex"},{"id":"work"}]})"); };
 assert(!account_fetch(2));assert(g_state.acc[2].quota.error[0]==0);
 http_status=200;
 JsonDocument push;deserializeJson(push,R"({"provider":"claude","five_hour":{"pct":17}})");char err[64];
 assert(net_apply_push(push.as<JsonVariantConst>(),err,sizeof(err)));assert(g_state.acc[0].quota.five_hour.pct==17);
 deserializeJson(push,R"({"account":"missing"})");assert(!net_apply_push(push.as<JsonVariantConst>(),err,sizeof(err)) && !strcmp(err,"unknown account"));
 // Pushed details: daily tokens are right-aligned, plan fields merge.
 deserializeJson(push,R"({"account":"claude","tokens":{"end":1799971200,"lifetime":5000000000,"peak":9,"streak":2,"daily":[7,9]},"plan_info":{"tier":"Pro","extra_usage":false,"sources":[{"name":"Claude Code","share":100}]}})");
 assert(net_apply_push(push.as<JsonVariantConst>(),err,sizeof(err)));
 {const AccountState& a=g_state.acc[account_find("claude")];
  assert(a.tokens.lifetime==5000000000ULL && a.tokens.daily[USAGE_DAYS-1]==9 && a.tokens.daily[USAGE_DAYS-2]==7 && a.tokens.daily[0]==0);
  assert(!strcmp(a.plan.tier,"Pro") && a.plan.extra_usage==0 && a.plan.src_n==1 && a.plan.src[0].share==100);}
 // Fetched details: Codex daily buckets and Claude subscription.
 merge(R"({"accounts":[{"id":"x9","provider":"codex","mode":"direct","token":"t"},{"id":"c9","provider":"claude","mode":"direct","token":"t"}]})");
 http_response=R"({"rate_limit":{"primary_window":{"used_percent":1}},"stats":{"lifetime_tokens":2554760129,"daily_usage_buckets":[{"start_date":"2026-12-02","tokens":5},{"start_date":"2026-12-04","tokens":8},{"start_date":"2026-01-01","tokens":99}]},"metadata":{"stats_as_of":"2026-12-04"}})";
 assert(account_fetch(0));
 {const TokenStats& t=g_state.acc[0].tokens;
  assert(t.lifetime==2554760129ULL && t.end==parse_iso8601("2026-12-04") && t.daily[USAGE_DAYS-1]==8 && t.daily[USAGE_DAYS-3]==5 && t.daily[0]==0);}
 http_response=R"({"five_hour":{"utilization":1},"seven_day_breakdown":{"rows":[{"display_name":"Claude Code","percent":100}]},"organization":{"organization_type":"claude_max","rate_limit_tier":"default_claude_max_20x","subscription_status":"active"}})";
 assert(account_fetch(1));
 {const PlanInfo& p=g_state.acc[1].plan;
  assert(!strcmp(p.tier,"Max 20x") && !strcmp(p.status,"active") && p.src_n==1 && !strcmp(g_state.acc[1].quota.plan,"max"));}
 merge(R"({"accounts":[{"id":"claude","provider":"claude","mode":"device"},{"id":"codex","provider":"codex"},{"id":"work","provider":"claude"}]})");
 Preferences::data["aiqauth"]["claude"]=R"({"access":"a2","refresh":"r2","expires":1800009999,"method":1})";auth_init();
 // Logout during refresh cannot resurrect a grant, even if the same slot/id is reused.
 merge(R"({"accounts":[{"id":"claude","mode":"device"},{"id":"codex"},{"id":"work"}]})");
 http_response=R"({"access_token":"should-drop","refresh_token":"should-drop","expires_in":3600})";
 http_during=[] { auth_logout(0); };
 assert(!auth_refresh(0,true));assert(!auth_credentials(0,access,upstream));assert(!Preferences::data["aiqauth"].count("claude"));
 // Validation is atomic and full replacement of six live accounts never requires a seventh slot.
 merge(R"({"accounts":[{"id":"a","provider":"claude"},{"id":"b","provider":"claude"},{"id":"c","provider":"claude"},{"id":"d","provider":"codex"},{"id":"e","provider":"codex"},{"id":"f","provider":"codex"}]})");
 JsonDocument bad;deserializeJson(bad,R"({"device_name":"bad","accounts":[{"id":"a","provider":"codex"}]})");String reject;
 config_merge_json(bad.as<JsonVariantConst>(),&reject);assert(!reject.empty() && config_get().account_n==6 && config_get().device_name=="AIQ-Dash");
 merge(R"({"accounts":[{"provider":"claude"},{"provider":"claude"},{"provider":"claude"},{"provider":"codex"},{"provider":"codex"},{"provider":"codex"}]})");
 assert(config_get().account_n==6 && account_find("a")==-1);
 deserializeJson(bad,R"({"accounts":[{"id":"a\u0000b","provider":"claude"}]})");reject="";
 config_merge_json(bad.as<JsonVariantConst>(),&reject);assert(!reject.empty() && config_get().account_n==6);
 deserializeJson(bad,R"({"accounts":[{"id":"a","provider":"claude","label":"a\u0000b"}]})");reject="";
 config_merge_json(bad.as<JsonVariantConst>(),&reject);assert(!reject.empty() && config_get().account_n==6);
 assert(config_save());assert(Preferences::data["aiq"]["cfg"].find("\"accounts\"")!=std::string::npos);
 Preferences::data["aiqauth"]["orphan"]="secret";config_factory_reset();assert(Preferences::data["aiqauth"].empty());
 merge(R"({"accounts":[]})");assert(config_get().account_n==0 && account_first(PROV_CLAUDE)==-1);
 std::cout<<"PASS: production config/auth/quota lifecycle, migration, reorder, stale GET, stale refresh, six-slot replacement, reset\n";
}
'''


# The shipped limit (no -DMAX_ACCOUNTS): a config saved with more accounts keeps WiFi and the first two.
LIMIT = r'''
#include "config.h"
#include <Preferences.h>
#include <cassert>
#include <iostream>
uint32_t net_now() { return 1800000000; }
int main() {
 static_assert(MAX_ACCOUNTS==2,"shipped account limit");
 state_init();
 Preferences::data["aiq"]["cfg"]=R"({"wifi":{"ssid":"home","pass":"p"},"accounts":[{"id":"claude","provider":"claude"},{"id":"codex","provider":"codex"},{"id":"work","provider":"claude"}]})";
 config_load();
 assert(config_get().account_n==2 && account_find("codex")==1 && account_find("work")==-1 && config_get().wifi_ssid=="home");
 JsonDocument d;String err;deserializeJson(d,R"({"accounts":[{"provider":"claude"},{"provider":"claude"},{"provider":"codex"}]})");
 config_merge_json(d.as<JsonVariantConst>(),&err);assert(!err.empty() && config_get().account_n==2);
 std::cout<<"PASS: two-account limit and oversized stored config\n";
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    cxx = shutil.which(args.cxx)
    if not cxx:
        parser.error("C++ compiler not found; pass --cxx <compiler>")
    repo = Path(__file__).resolve().parents[1]
    arduinojson = next((repo / ".pio/libdeps").glob("*/ArduinoJson/src"), None)
    if arduinojson is None:
        parser.error("ArduinoJson not found; run a firmware build first")
    build = repo / ".pio/host-multi-account"
    for name, source in STUBS.items():
        target = build / "stubs" / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(source, encoding="utf-8")
    sources = ["app_state.cpp", "config.cpp", "net/auth.cpp", "net/quota.cpp", "net/http_util.cpp"]
    for name, code, flags in (("check", CHECK, ["-DMAX_ACCOUNTS=6"]), ("limit", LIMIT, [])):
        (build / f"{name}.cpp").write_text(code, encoding="utf-8")
        executable = build / f"{name}.exe"
        subprocess.run([cxx, "-std=c++17", "-O1", *flags, "-I" + str(build / "stubs"),
                        "-I" + str(repo / "src"), "-I" + str(arduinojson),
                        *[str(repo / "src" / s) for s in sources], str(build / f"{name}.cpp"),
                        "-o", str(executable)], check=True, cwd=repo)
        subprocess.run([str(executable)], check=True, cwd=repo)

if __name__ == "__main__":
    main()
