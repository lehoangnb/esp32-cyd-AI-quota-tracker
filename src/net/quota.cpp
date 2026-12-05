// Claude / Codex usage: direct-mode fetchers, bridge push handler, history sampler (W1).
// All parsers are tolerant: missing/null fields -> pct -1 / reset 0.
#include "fetchers.h"
#include "http_util.h"
#include "net.h"
#include "config.h"
#include "auth.h"

// A 401 gets exactly one refresh-and-retry for a device-owned grant. Direct mode never refreshes.
static int usage_get(Provider p, const char* url, JsonDocument& doc, const JsonDocument& filter,
                     char* err, size_t errlen, bool& device, String& used_token) {
  String account;
  {
    StateGuard g;
    const ProviderCfg& c = p==PROV_CLAUDE ? config_get().claude : config_get().codex;
    device = c.mode==MODE_DEVICE;
    if (!device) { used_token=c.token; account=c.account_id; }
  }
  if (device && !auth_credentials(p,used_token,account)) { strlcpy(err,"Login in WebUI",errlen); return -102; }
  int code=0;
  for (int attempt=0; attempt<2; ++attempt) {
    String bearer="Bearer "+used_token;
    HttpHeader headers[]={{"Authorization",bearer.c_str()}, {"Accept","application/json"},
      {"User-Agent",p==PROV_CLAUDE?"claude-code/2.0.0":"codex_cli_rs/0.174.0"},
      {p==PROV_CLAUDE?"anthropic-beta":"ChatGPT-Account-Id",p==PROV_CLAUDE?"oauth-2025-04-20":account.c_str()}};
    code=https_get_json(url,headers,4,doc,filter,err,errlen);
    if (code!=401 || !device || attempt || !auth_refresh(p,true)) break;
    if (!auth_credentials(p,used_token,account)) break;
  }
  if (device && code!=200) auth_usage_error(p,code);
  return code;
}

// Caller holds StateGuard. A logout / changed grant while GET was in flight drops its result.
static bool usage_current(Provider p, bool device, const String& used) {
  const ProviderCfg& c=p==PROV_CLAUDE?config_get().claude:config_get().codex;
  if (!device) return c.mode==MODE_DIRECT && c.token==used;
  String access, account;
  return c.mode==MODE_DEVICE && auth_credentials(p,access,account) && access==used;
}

static void set_window(QuotaWindow& w, float pct, uint32_t reset) {
  w.pct = (isnan(pct) || pct < 0) ? -1 : (pct > 100 ? 100 : pct);
  w.reset = reset;
}

static void add_extra(QuotaData& q, const char* label, float pct, uint32_t reset, const char* text) {
  if (q.extra_n >= QUOTA_EXTRA_N) return;
  QuotaExtra& e = q.extra[q.extra_n++];
  strlcpy(e.label, label ? label : "", sizeof(e.label));
  e.pct = (isnan(pct) || pct < 0) ? -1 : pct;
  e.reset = reset;
  strlcpy(e.text, text ? text : "", sizeof(e.text));
}

static uint32_t stamp() {
  uint32_t n = net_now();
  return n ? n : (uint32_t)time(nullptr);
}

void quota_set_error(Provider p, const char* err) {
  StateGuard g;
  QuotaData& q = g_state.quota[p];
  q.ok = false;
  strlcpy(q.error, err, sizeof(q.error));
  g_state.rev_quota[p]++;
}

static void history_add(Provider p) {     // caller holds lock
  uint32_t now = net_now();
  if (!now) return;
  const QuotaData& q = g_state.quota[p];
  if (q.five_hour.pct < 0 && q.seven_day.pct < 0) return;
  g_state.history[p].push(now, q.five_hour.pct, q.seven_day.pct);
}

static const char* http_err(int code, const char* err) {
  if (code == 401) return "token expired";
  if (code == 403) return "auth failed";
  if (code == 429) return "rate limited";
  return err;
}

// ---------------- Claude ----------------

bool claude_fetch() {
  bool device; String used_token;
  JsonDocument filter;
  for (const char* k : {"five_hour", "seven_day", "seven_day_opus", "seven_day_sonnet"}) {
    filter[k]["utilization"] = true;
    filter[k]["utilization_precise"] = true;
    filter[k]["resets_at"] = true;
  }
  for (const char* k : {"is_enabled", "monthly_limit", "used_credits", "utilization"}) filter["extra_usage"][k] = true;
  JsonDocument doc;
  char err[48];
  int code = usage_get(PROV_CLAUDE,"https://api.anthropic.com/api/oauth/usage",doc,filter,err,sizeof(err),device,used_token);
  if (code != 200) {
    log_w("claude: %d %s", code, err);
    quota_set_error(PROV_CLAUDE, http_err(code, err));
    return false;
  }
  auto win = [&](const char* k, float& pct, uint32_t& reset) -> bool {
    JsonVariantConst o = doc[k];
    pct = -1; reset = 0;
    if (!o.is<JsonObjectConst>()) return false;
    pct = json_float(o["utilization_precise"], NAN);         // one decimal; `utilization` is rounded up
    if (isnan(pct)) pct = json_float(o["utilization"], -1);
    reset = parse_iso8601(o["resets_at"].as<const char*>());
    return true;
  };
  float p5, p7, po, ps;
  uint32_t r5, r7, ro, rs;
  win("five_hour", p5, r5);
  win("seven_day", p7, r7);
  bool has_o = win("seven_day_opus", po, ro);
  bool has_s = win("seven_day_sonnet", ps, rs);

  StateGuard g;
  if (!usage_current(PROV_CLAUDE,device,used_token)) return false;
  QuotaData& q = g_state.quota[PROV_CLAUDE];
  set_window(q.five_hour, p5, r5);
  set_window(q.seven_day, p7, r7);
  q.extra_n = 0;
  if (has_o) add_extra(q, "7d Opus", po, ro, "");
  if (has_s) add_extra(q, "7d Sonnet", ps, rs, "");
  JsonVariantConst ex = doc["extra_usage"];
  if (ex.is<JsonObjectConst>() && ex["is_enabled"].as<bool>()) {
    char txt[16] = "";
    float used = json_float(ex["used_credits"], NAN), lim = json_float(ex["monthly_limit"], NAN);
    if (!isnan(used) && !isnan(lim)) snprintf(txt, sizeof(txt), "%.0f/%.0f", used, lim);
    else if (!isnan(used)) snprintf(txt, sizeof(txt), "%.0f", used);
    add_extra(q, "Extra usage", json_float(ex["utilization"], -1), 0, txt);
  }
  // plan is not part of this response; keep whatever the bridge pushed last
  q.ok = true;
  q.error[0] = 0;
  q.updated = stamp();
  history_add(PROV_CLAUDE);
  g_state.rev_quota[PROV_CLAUDE]++;
  log_i("claude ok: 5h=%.0f 7d=%.0f", p5, p7);
  return true;
}

// ---------------- Codex ----------------

bool codex_fetch() {
  bool device; String used_token;
  JsonDocument filter;
  filter["plan_type"] = true;
  for (const char* k : {"primary_window", "secondary_window"}) {
    JsonObject f = filter["rate_limit"][k].to<JsonObject>();
    f["used_percent"] = true;
    f["reset_at"] = true;
    f["reset_after_seconds"] = true;
  }
  filter["credits"] = true;
  JsonDocument doc;
  char err[48];
  int code = usage_get(PROV_CODEX,"https://chatgpt.com/backend-api/wham/usage",doc,filter,err,sizeof(err),device,used_token);
  if (code != 200) {
    log_w("codex: %d %s", code, err);
    quota_set_error(PROV_CODEX, http_err(code, err));
    return false;
  }
  uint32_t now = stamp();
  auto win = [&](const char* k, float& pct, uint32_t& reset) {
    JsonVariantConst o = doc["rate_limit"][k];
    pct = -1; reset = 0;
    if (!o.is<JsonObjectConst>()) return;
    pct = json_float(o["used_percent"], -1);
    uint32_t ra = json_u32(o["reset_at"]);
    if (ra > 0) reset = ra;
    else {
      float rs = json_float(o["reset_after_seconds"], -1);
      if (rs >= 0 && now > 1700000000) reset = now + (uint32_t)rs;
    }
  };
  float p5, p7;
  uint32_t r5, r7;
  win("primary_window", p5, r5);
  win("secondary_window", p7, r7);

  StateGuard g;
  if (!usage_current(PROV_CODEX,device,used_token)) return false;
  QuotaData& q = g_state.quota[PROV_CODEX];
  set_window(q.five_hour, p5, r5);
  set_window(q.seven_day, p7, r7);
  const char* plan = doc["plan_type"].as<const char*>();
  if (plan) strlcpy(q.plan, plan, sizeof(q.plan));
  q.extra_n = 0;
  JsonVariantConst cr = doc["credits"];
  if (cr.is<JsonObjectConst>()) {
    char txt[16];
    if (cr["unlimited"].as<bool>()) strlcpy(txt, "unlimited", sizeof(txt));
    else if (cr["balance"].is<const char*>()) strlcpy(txt, cr["balance"].as<const char*>(), sizeof(txt));
    else snprintf(txt, sizeof(txt), "%g", json_float(cr["balance"], 0));
    add_extra(q, "Credits", -1, 0, txt);
  }
  q.ok = true;
  q.error[0] = 0;
  q.updated = now;
  history_add(PROV_CODEX);
  g_state.rev_quota[PROV_CODEX]++;
  log_i("codex ok: 5h=%.0f 7d=%.0f", p5, p7);
  return true;
}

// ---------------- Bridge push ----------------

bool net_apply_push(JsonVariantConst b, char* err, size_t errlen) {
  const char* prov = b["provider"].as<const char*>();
  Provider p;
  if (prov && strcmp(prov, "claude") == 0) p = PROV_CLAUDE;
  else if (prov && strcmp(prov, "codex") == 0) p = PROV_CODEX;
  else { snprintf(err, errlen, "provider must be claude|codex"); return false; }

  const char* perr = b["error"].as<const char*>();
  if (!perr) perr = "";

  StateGuard g;
  QuotaData& q = g_state.quota[p];
  if (b["plan"].is<const char*>()) strlcpy(q.plan, b["plan"].as<const char*>(), sizeof(q.plan));
  JsonVariantConst w5 = b["five_hour"], w7 = b["seven_day"];
  if (w5.is<JsonObjectConst>()) set_window(q.five_hour, json_float(w5["pct"], -1), json_u32(w5["reset"]));
  if (w7.is<JsonObjectConst>()) set_window(q.seven_day, json_float(w7["pct"], -1), json_u32(w7["reset"]));
  if (b["extra"].is<JsonArrayConst>()) {
    q.extra_n = 0;
    for (JsonObjectConst e : b["extra"].as<JsonArrayConst>()) {
      add_extra(q, e["label"].as<const char*>(), json_float(e["pct"], -1),
                json_u32(e["reset"]), e["text"].as<const char*>());
    }
  }
  q.ok = perr[0] == 0;
  strlcpy(q.error, perr, sizeof(q.error));
  q.updated = stamp();
  if (q.ok) history_add(p);
  g_state.rev_quota[p]++;
  return true;
}

// ---------------- History sampler ----------------

// Called by net_task once per 5-min slot: append current 5h/7d % for each enabled provider whose
// data is newer than 15 min. (Pushes/fetches also add points; HistoryRing coalesces per slot.)
void history_sample_all(uint32_t now) {
  bool en[PROV_COUNT];
  {
    StateGuard g;
    en[PROV_CLAUDE] = config_get().claude.enabled;
    en[PROV_CODEX] = config_get().codex.enabled;
  }
  StateGuard g;
  for (uint8_t i = 0; i < PROV_COUNT; i++) {
    const QuotaData& q = g_state.quota[i];
    if (!en[i] || !q.updated || now < q.updated || now - q.updated > 900) continue;
    if (q.five_hour.pct < 0 && q.seven_day.pct < 0) continue;
    g_state.history[i].push(now, q.five_hour.pct, q.seven_day.pct);
    g_state.rev_quota[i]++;
  }
}
