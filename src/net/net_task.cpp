// net_task (W1): the only task doing network I/O. Pinned to core 0 (LVGL owns core 1).
//
// Weather and per-account jobs run sequentially, with bounded exponential backoff.
#include "net.h"
#include "wifi_mgr.h"
#include "fetchers.h"
#include "app_state.h"
#include "config.h"
#include "auth.h"
#include <WiFi.h>
#include <time.h>
#include <esp_task_wdt.h>

#define NET_TASK_STACK  12288   // bytes; mbedTLS handshake + HTTPClient + ArduinoJson parser
#define NET_TASK_PRIO   2
#define NET_TASK_CORE   0
// A verified TLS handshake is several seconds of CPU; with web requests on the same core it starves
// IDLE0 past the default 5 s task watchdog and reboots the board.
#define TASK_WDT_S      30

static const uint32_t EPOCH_VALID = 1700000000UL;   // 2023-11 — anything earlier = not synced

uint32_t net_now() {
  time_t t = time(nullptr);
  return t > (time_t)EPOCH_VALID ? (uint32_t)t : 0;
}

enum JobId : uint8_t { JOB_WEATHER, JOB_ACC0, JOB_N = JOB_ACC0 + MAX_ACCOUNTS };

struct Job {
  uint32_t next_ms = 0;     // millis() when due
  uint8_t  fails = 0;
  bool     active = false;  // currently enabled for fetching
  uint32_t interval_ms = 0;
  String   sig;             // config signature; change -> due now
};

static Job s_jobs[JOB_N];
static String s_tz;

static void apply_tz(const String& tz, bool ntp) {
  if (ntp) configTzTime(tz.c_str(), "pool.ntp.org", "time.google.com", "time.cloudflare.com");
  else { setenv("TZ", tz.c_str(), 1); tzset(); }
  s_tz = tz;
}

// Snapshot config relevant to scheduling; mark jobs whose config changed as due now.
static void refresh_jobs(uint32_t now_ms) {
  String sig[JOB_N];
  bool active[JOB_N] = {};
  uint32_t iv[JOB_N] = {};
  String tz;
  {
    StateGuard g;
    const AppConfig& c = config_get();
    tz = c.timezone;
    sig[JOB_WEATHER] = String(c.lat, 4) + "," + String(c.lon, 4) + (c.imperial ? "I" : "M");
    active[JOB_WEATHER] = true;
    iv[JOB_WEATHER] = (uint32_t)c.weather_interval_min * 60000UL;
    static uint32_t seen_accounts=~0u;
    bool list_changed=seen_accounts!=g_state.rev_accounts;
    seen_accounts=g_state.rev_accounts;
    if(list_changed) for(int i=JOB_ACC0;i<JOB_N;++i) { s_jobs[i].next_ms=now_ms; s_jobs[i].fails=0; }
    for(int i=0;i<c.account_n;++i) {
      const AccountCfg& p=c.accounts[i];
      active[JOB_ACC0+i]=p.enabled && ((p.mode==MODE_DIRECT && p.token.length()) ||
        (p.mode==MODE_DEVICE && g_state.acc[i].auth.state==AUTH_S_OK));
      iv[JOB_ACC0+i]=(uint32_t)p.interval_min*60000UL;
      sig[JOB_ACC0+i]=String(p.id)+":"+String(p.enabled)+String((int)p.mode)+String(p.token.length())+
        p.token.substring(p.token.length()>8?p.token.length()-8:0)+p.account_id+String(auth_generation(i));
      QuotaData& q=g_state.acc[i].quota;
      const char* hint=nullptr;
      if(p.enabled && p.mode==MODE_DIRECT && p.token.isEmpty()) hint="no token";
      else if(p.enabled && p.mode==MODE_PUSH && !q.updated) hint="waiting for bridge";
      else if(p.enabled && p.mode==MODE_DEVICE && (g_state.acc[i].auth.state==AUTH_S_NONE || g_state.acc[i].auth.state==AUTH_S_ERROR)) hint="Login in WebUI";
      if(hint && strcmp(q.error,hint)) {
        strlcpy(q.error,hint,sizeof(q.error)); q.ok=false; ++g_state.acc[i].rev;
      }
    }
  }
  if (tz != s_tz) apply_tz(tz, wifi_sta_ok());
  for (int i = 0; i < JOB_N; i++) {
    Job& j = s_jobs[i];
    if (j.sig != sig[i] || (active[i] && !j.active)) { j.next_ms = now_ms; j.fails = 0; }
    else if (iv[i] < j.interval_ms && (int32_t)(j.next_ms - (now_ms + iv[i])) > 0) j.next_ms = now_ms + iv[i];
    j.sig = sig[i];
    j.active = active[i];
    j.interval_ms = iv[i] ? iv[i] : 60000;
  }
}

static bool run_job(int i) {
  if(i==JOB_WEATHER) return weather_fetch();
  return account_fetch(i-JOB_ACC0);
}

static void net_task(void*) {
  wifi_begin();
  uint32_t seen_cfg = 0xFFFFFFFF;
  bool was_up = false;
  uint32_t up_since = 0;
  bool synced = false;

  for (;;) {
    wifi_loop();
    bool ota_active;
    { StateGuard g; ota_active=g_state.ota_active; }
    if (ota_active) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }   // leave heap/radio to OTA
    uint32_t ms = millis();

    uint32_t rc;
    { StateGuard g; rc = g_state.rev_config; }
    if (rc != seen_cfg) { seen_cfg = rc; refresh_jobs(ms); }

    bool up = wifi_sta_ok();
    // Only this task services queued OAuth HTTP commands; TLS stays sequential.
    auth_tick(up);
    static uint32_t auth_rev[MAX_ACCOUNTS] = {};
    bool auth_changed = false;
    { StateGuard g;
      for (int i=0; i<MAX_ACCOUNTS; ++i) if (auth_rev[i] != g_state.acc[i].rev) {
        auth_rev[i] = g_state.acc[i].rev; auth_changed = true;
      }
    }
    if (auth_changed) refresh_jobs(millis());
    if (up && !was_up) {
      apply_tz(s_tz, true);                                 // (re)start SNTP on every connect
      up_since = ms;
      for (Job& j : s_jobs) if ((int32_t)(j.next_ms - (ms + 3000)) > 0 && j.fails) j.next_ms = ms + 3000;
    }
    was_up = up;

    uint32_t now = net_now();
    if (now && !synced) {
      synced = true;
      StateGuard g;
      g_state.sys.time_synced = true;
      g_state.rev_sys++;
      // Data fetched before SNTP was stamped with time(nullptr) = seconds since boot. Rebase those
      // stamps to real epoch and refetch once so relative resets use the real clock.
      uint32_t boot = millis() / 1000;
      auto rebase = [&](uint32_t& t) {
        if (!t || t >= EPOCH_VALID) return false;
        t = now - (boot > t ? boot - t : 0);
        return true;
      };
      bool stale = false;
      if (rebase(g_state.weather.updated)) { g_state.rev_weather++; stale = true; }
      for (int i = 0; i < MAX_ACCOUNTS; ++i)
        if (rebase(g_state.acc[i].quota.updated)) { g_state.acc[i].rev++; stale = true; }
      if (stale) g_state.req_refresh = true;
      log_i("time synced: %u", now);
    }

    // give SNTP up to 10 s after (re)connect so fetched data gets a real epoch timestamp
    if (up && (now || ms - up_since > 10000)) {
      bool refresh;
      { StateGuard g; refresh=g_state.req_refresh; g_state.req_refresh=false; }
      if (refresh) {
        for (Job& j : s_jobs) { j.next_ms = ms; j.fails = 0; }
      }
      // run at most one due job per iteration so wifi_loop/DNS keep being serviced
      for (int i = 0; i < JOB_N; i++) {
        Job& j = s_jobs[i];
        if (!j.active || (int32_t)(ms - j.next_ms) < 0) continue;
        bool ok = run_job(i);
        uint32_t done = millis();
        if (ok) {
          j.fails = 0;
          j.next_ms = done + j.interval_ms;
        } else {
          uint32_t back = 30000UL << (j.fails < 6 ? j.fails : 6);
          if (back > j.interval_ms) back = j.interval_ms;
          if (j.fails < 255) j.fails++;
          j.next_ms = done + back;
        }
        log_d("job %d %s, heap=%u maxblk=%u stack_free=%u", i, ok ? "ok" : "fail", ESP.getFreeHeap(),
              ESP.getMaxAllocHeap(), uxTaskGetStackHighWaterMark(nullptr));
        break;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(wifi_ap_active() ? 10 : 50));
  }
}

void net_start() {
  {
    StateGuard g;
    s_tz = config_get().timezone;
  }
  esp_task_wdt_init(TASK_WDT_S, true);
  apply_tz(s_tz, false);       // local time works as soon as SNTP sets the clock
  xTaskCreatePinnedToCore(net_task, "net_task", NET_TASK_STACK, nullptr, NET_TASK_PRIO, nullptr, NET_TASK_CORE);
}
