// Claude / Codex usage: direct-mode fetchers, bridge push handler, history sampler (W1).
// All parsers are tolerant: missing/null fields -> pct -1 / reset 0.
#include "fetchers.h"
#include "http_util.h"
#include "net.h"
#include "config.h"
#include "auth.h"

struct UsageRequest {
  char id[ACC_ID_LEN] = "";
  Provider provider;
  ProvMode mode;
  uint32_t generation;
  String token, account;
};
// Caller holds StateGuard, including error paths: removed/reordered slots never receive old results.
static bool usage_current(int slot,const UsageRequest& r) {
  if(slot<0 || slot>=config_get().account_n) return false;
  const AccountCfg& c=config_get().accounts[slot];
  if(strcmp(c.id,r.id) || c.provider!=r.provider || c.mode!=r.mode || !c.enabled ||
     auth_generation(slot)!=r.generation) return false;
  if(r.mode==MODE_DIRECT) return c.token==r.token && c.account_id==r.account;
  String access,account;
  return r.mode==MODE_DEVICE && auth_credentials(slot,access,account) && access==r.token && account==r.account;
}
static int usage_get(int slot,const char* url,JsonDocument& doc,const JsonDocument& filter,
                     char* err,size_t errlen,UsageRequest& r) {
  int code=0;
  for(int attempt=0;attempt<2;++attempt) {
    String bearer="Bearer "+r.token;
    HttpHeader headers[]={{"Authorization",bearer.c_str()}, {"Accept","application/json"},
      {"User-Agent",r.provider==PROV_CLAUDE?"claude-code/2.0.0":"codex_cli_rs/0.174.0"},
      {r.provider==PROV_CLAUDE?"anthropic-beta":"ChatGPT-Account-Id",r.provider==PROV_CLAUDE?"oauth-2025-04-20":r.account.c_str()}};
    code=https_get_json(url,headers,4,doc,filter,err,errlen);
    if(code!=401 || r.mode!=MODE_DEVICE || attempt) break;
    { StateGuard g; if(!usage_current(slot,r)) break; }
    if(!auth_refresh(slot,true)) break;
    { StateGuard g;
      if(slot>=config_get().account_n || strcmp(config_get().accounts[slot].id,r.id) || auth_generation(slot)!=r.generation) break;
      if(!auth_credentials(slot,r.token,r.account)) break;
    }
  }
  return code;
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

void quota_set_error(int slot, const char* err) {
  StateGuard g;
  QuotaData& q = g_state.acc[slot].quota;
  q.ok = false;
  strlcpy(q.error, err, sizeof(q.error));
  g_state.acc[slot].rev++;
}

static void history_add(int slot) {     // caller holds lock
  uint32_t now = net_now();
  if (!now) return;
  const QuotaData& q = g_state.acc[slot].quota;
  if (q.five_hour.pct < 0 && q.seven_day.pct < 0) return;
  g_state.acc[slot].history.push(now, q.five_hour.pct, q.seven_day.pct);
}

static const char* http_err(int code, const char* err) {
  if (code == 401) return "token expired";
  if (code == 403) return "auth failed";
  if (code == 429) return "rate limited";
  return err;
}

// ---------------- Claude ----------------

static bool claude_fetch(int slot,UsageRequest& request) {
  JsonDocument filter;
  for (const char* k : {"five_hour", "seven_day", "seven_day_opus", "seven_day_sonnet"}) {
    filter[k]["utilization"] = true;
    filter[k]["utilization_precise"] = true;
    filter[k]["resets_at"] = true;
  }
  for (const char* k : {"is_enabled", "monthly_limit", "used_credits", "utilization"}) filter["extra_usage"][k] = true;
  JsonDocument doc;
  char err[48];
  int code = usage_get(slot,"https://api.anthropic.com/api/oauth/usage",doc,filter,err,sizeof(err),request);
  if (code != 200) {
    log_w("claude: %d %s", code, err);
    StateGuard g;
    if(usage_current(slot,request)) {
      if(request.mode==MODE_DEVICE) auth_usage_error(slot,code);
      quota_set_error(slot,http_err(code,err));
    }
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
  if (!usage_current(slot,request)) return false;
  QuotaData& q = g_state.acc[slot].quota;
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
  history_add(slot);
  g_state.acc[slot].rev++;
  log_i("claude ok: 5h=%.0f 7d=%.0f", p5, p7);
  return true;
}

// ---------------- Codex ----------------

static bool codex_fetch(int slot,UsageRequest& request) {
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
  int code = usage_get(slot,"https://chatgpt.com/backend-api/wham/usage",doc,filter,err,sizeof(err),request);
  if (code != 200) {
    log_w("codex: %d %s", code, err);
    StateGuard g;
    if(usage_current(slot,request)) {
      if(request.mode==MODE_DEVICE) auth_usage_error(slot,code);
      quota_set_error(slot,http_err(code,err));
    }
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
  if (!usage_current(slot,request)) return false;
  QuotaData& q = g_state.acc[slot].quota;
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
  history_add(slot);
  g_state.acc[slot].rev++;
  log_i("codex ok: 5h=%.0f 7d=%.0f", p5, p7);
  return true;
}

bool account_fetch(int slot) {
  UsageRequest r;
  { StateGuard g;
    if(slot<0 || slot>=config_get().account_n) return false;
    const AccountCfg& c=config_get().accounts[slot];
    if(!c.enabled || c.mode==MODE_PUSH) return false;
    strlcpy(r.id,c.id,sizeof(r.id)); r.provider=c.provider; r.mode=c.mode;
    r.generation=auth_generation(slot);
    if(c.mode==MODE_DEVICE) { if(!auth_credentials(slot,r.token,r.account)) return false; }
    else { r.token=c.token; r.account=c.account_id; }
  }
  return r.provider==PROV_CLAUDE?claude_fetch(slot,r):codex_fetch(slot,r);
}

// ---------------- Bridge push ----------------

bool net_apply_push(JsonVariantConst b, char* err, size_t errlen) {
  StateGuard g;
  const char* prov=b["provider"].as<const char*>();
  bool has_provider=!b["provider"].isUnbound();
  if(has_provider && (!prov || (strcmp(prov,"claude") && strcmp(prov,"codex")))) {
    strlcpy(err,"provider must be claude|codex",errlen); return false;
  }
  int slot;
  if(!b["account"].isUnbound()) slot=account_find(b["account"].as<const char*>());
  else if(prov) slot=account_first(!strcmp(prov,"claude")?PROV_CLAUDE:PROV_CODEX);
  else { strlcpy(err,"provider or account required",errlen); return false; }
  if(slot<0) { strlcpy(err,"unknown account",errlen); return false; }
  if(prov && strcmp(provider_name(config_get().accounts[slot].provider),prov)) {
    strlcpy(err,"account/provider mismatch",errlen); return false;
  }

  const char* perr = b["error"].as<const char*>();
  if (!perr) perr = "";

  QuotaData& q = g_state.acc[slot].quota;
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
  if (q.ok) history_add(slot);
  g_state.acc[slot].rev++;
  return true;
}

// ---------------- History sampler ----------------

// Called by net_task once per 15-min history slot: append current 5h/7d % for each enabled provider whose
// data is newer than 15 min. (Pushes/fetches also add points; HistoryRing coalesces per slot.)
void history_sample_all(uint32_t now) {
  StateGuard g;
  for(int i=0;i<config_get().account_n;++i) {
    const QuotaData& q=g_state.acc[i].quota;
    if(!config_get().accounts[i].enabled || !q.updated || now<q.updated || now-q.updated>900) continue;
    if(q.five_hour.pct<0 && q.seven_day.pct<0) continue;
    g_state.acc[i].history.push(now,q.five_hour.pct,q.seven_day.pct);
    ++g_state.acc[i].rev;
  }
}
