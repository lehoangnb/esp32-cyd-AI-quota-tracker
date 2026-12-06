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
