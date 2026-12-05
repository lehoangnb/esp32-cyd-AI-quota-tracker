// net_task (W1): the only task doing network I/O. Pinned to core 0 (LVGL owns core 1).
//
// Schedule (one HTTPS request at a time, sequential):
//   weather  every config.weather_interval_min
//   claude   every config.claude.interval_min  (only enabled + mode "direct" + token set)
//   codex    every config.codex.interval_min   (only enabled + mode "direct" + token set)
// Failures back off exponentially: 30 s, 60 s, 120 s ... capped at the job's interval.
// g_state.req_refresh (set by web/UI) makes every job due immediately and clears backoff.
// Config changes (rev_config) that affect a job make it due immediately; TZ changes re-apply NTP.
// History: once per 5-min slot (needs NTP time) sample enabled providers with data < 15 min old.
#include "net.h"
#include "wifi_mgr.h"
#include "fetchers.h"
#include "app_state.h"
#include "config.h"
#include "auth.h"
#include <WiFi.h>
#include <time.h>

#define NET_TASK_STACK  12288   // bytes; mbedTLS handshake + HTTPClient + ArduinoJson parser
#define NET_TASK_PRIO   2
#define NET_TASK_CORE   0

static const uint32_t EPOCH_VALID = 1700000000UL;   // 2023-11 — anything earlier = not synced

uint32_t net_now() {
  time_t t = time(nullptr);
  return t > (time_t)EPOCH_VALID ? (uint32_t)t : 0;
}

enum JobId : uint8_t { JOB_WEATHER, JOB_CLAUDE, JOB_CODEX, JOB_N };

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
  bool active[JOB_N];
  uint32_t iv[JOB_N];
  String tz;
  {
    StateGuard g;
    const AppConfig& c = config_get();
    tz = c.timezone;
    sig[JOB_WEATHER] = String(c.lat, 4) + "," + String(c.lon, 4) + (c.imperial ? "I" : "M");
    active[JOB_WEATHER] = true;
    iv[JOB_WEATHER] = (uint32_t)c.weather_interval_min * 60000UL;
    const ProviderCfg* pc[2] = {&c.claude, &c.codex};
    for (int i = 0; i < 2; i++) {
      const ProviderCfg& p = *pc[i];
      active[JOB_CLAUDE + i] = p.enabled && ((p.mode == MODE_DIRECT && p.token.length() > 0) ||
          (p.mode == MODE_DEVICE && g_state.auth[i].state == AUTH_S_OK));
      iv[JOB_CLAUDE + i] = (uint32_t)p.interval_min * 60000UL;
      // cheap signature: token length + tail + account id
      sig[JOB_CLAUDE + i] = String(p.enabled) + String((int)p.mode) + String(p.token.length()) +
                            p.token.substring(p.token.length() > 8 ? p.token.length() - 8 : 0) + p.account_id;
    }
    // provider status hints when nothing will fetch
    for (int i = 0; i < 2; i++) {
      const ProviderCfg& p = *pc[i];
      QuotaData& q = g_state.quota[i];
      const char* hint = nullptr;
      if (p.enabled && p.mode == MODE_DIRECT && p.token.isEmpty()) hint = "no token";
      else if (p.enabled && p.mode == MODE_PUSH && q.updated == 0) hint = "waiting for bridge";
      else if (p.enabled && p.mode == MODE_DEVICE && (g_state.auth[i].state == AUTH_S_NONE || g_state.auth[i].state == AUTH_S_ERROR)) hint = "Login in WebUI";
      if (hint && strcmp(q.error, hint) != 0) {
        strlcpy(q.error, hint, sizeof(q.error));
        q.ok = false;
        g_state.rev_quota[i]++;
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
  switch (i) {
    case JOB_WEATHER: return weather_fetch();
    case JOB_CLAUDE:  return claude_fetch();
    case JOB_CODEX:   return codex_fetch();
  }
  return false;
}

static void net_task(void*) {
  wifi_begin();
  uint32_t seen_cfg = 0xFFFFFFFF;
  bool was_up = false;
  uint32_t up_since = 0;
  bool synced = false;
  uint32_t last_slot = 0;

  for (;;) {
    wifi_loop();
    if (g_state.ota_active) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }   // leave heap/radio to OTA
    uint32_t ms = millis();

    uint32_t rc;
    { StateGuard g; rc = g_state.rev_config; }
    if (rc != seen_cfg) { seen_cfg = rc; refresh_jobs(ms); }

    bool up = wifi_sta_ok();
    // Auth commands (including offline erase/store) are serviced only here. TLS stays sequential.
    auth_tick(up);
    static uint32_t auth_rev[PROV_COUNT] = {~0u, ~0u};
    bool auth_changed = false;
    { StateGuard g;
      for (int i=0; i<PROV_COUNT; ++i) if (auth_rev[i] != g_state.rev_quota[i]) {
        auth_rev[i] = g_state.rev_quota[i]; auth_changed = true;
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
      log_i("time synced: %u", now);
    }

    // give SNTP up to 10 s after (re)connect so fetched data gets a real epoch timestamp
    if (up && (now || ms - up_since > 10000)) {
      if (g_state.req_refresh) {
        g_state.req_refresh = false;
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

    if (now) {
      uint32_t slot = now / HIST_INTERVAL_S;
      if (slot != last_slot) {
        if (last_slot) history_sample_all(now);
        last_slot = slot;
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
  apply_tz(s_tz, false);       // local time works as soon as SNTP sets the clock
  xTaskCreatePinnedToCore(net_task, "net_task", NET_TASK_STACK, nullptr, NET_TASK_PRIO, nullptr, NET_TASK_CORE);
}
