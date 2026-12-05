// Shared application state implementation (W1). Interface: src/app_state.h (coordinator).
//
// Locking: g_state is guarded by a RECURSIVE FreeRTOS mutex, so a function that already holds
// state_lock() may call helpers (e.g. config_merge_json) that lock again. Every state_lock()
// must be paired with exactly one state_unlock() on the same task. Keep critical sections short
// and never do HTTP or LVGL drawing while holding the lock. Local auth/config NVS commits
// hold it to serialize persistence with logout/removal and prevent stale grants being restored.
#include "app_state.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

AppState g_state;

static SemaphoreHandle_t s_mutex = nullptr;

void state_init() {
  if (!s_mutex) s_mutex = xSemaphoreCreateRecursiveMutex();
}

void state_lock() {
  if (!s_mutex) state_init();
  xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
}

void state_unlock() {
  if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
}

// ---------------- HistoryRing ----------------

static int8_t pct_to_i8(float p) {
  if (isnan(p) || p < 0) return -1;
  if (p > 100) p = 100;
  return (int8_t)lroundf(p);
}

// Appends a sample. Samples that fall into the same 15-min slot (t / HIST_INTERVAL_S) as the newest
// point overwrite it instead of adding a new point. Samples older than the newest point are ignored
// (clock went backwards / not yet synced).
void HistoryRing::push(uint32_t t, float p5, float p7) {
  HistPoint np{t, pct_to_i8(p5), pct_to_i8(p7)};
  if (count > 0) {
    uint16_t last = (head + HIST_N - 1) % HIST_N;
    HistPoint& lp = pts[last];
    if (t / HIST_INTERVAL_S == lp.t / HIST_INTERVAL_S) { lp = np; return; }
    if (t < lp.t) return;
  }
  pts[head] = np;
  head = (head + 1) % HIST_N;
  if (count < HIST_N) count++;
}

const HistPoint& HistoryRing::at(uint16_t i) const {
  if (count == 0) return pts[0];
  if (i >= count) i = count - 1;
  return pts[(head + HIST_N - count + i) % HIST_N];
}

#include "config.h"
int account_find(const char* id) {
  if (!id) return -1;
  const AppConfig& c = config_get();
  for (int i=0; i<c.account_n; ++i) if (!strcmp(c.accounts[i].id,id)) return i;
  return -1;
}
int account_first(Provider p) {
  const AppConfig& c = config_get();
  for (int i=0; i<c.account_n; ++i) if (c.accounts[i].provider==p) return i;
  return -1;
}
