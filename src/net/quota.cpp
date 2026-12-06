// Claude / Codex usage: direct-mode fetchers, account details, bridge push handler (W1).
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

static const char* http_err(int code, const char* err) {
  if (code == 401) return "token expired";
  if (code == 403) return "auth failed";
  if (code == 429) return "rate limited";
  return err;
}

// "claude_max" + "default_claude_max_5x" -> "Max 5x"
static void plan_tier(const char* org, const char* limit, char* out, size_t n) {
  if (!strncmp(org, "claude_", 7)) org += 7;
  const char* mult = "";
  if (!strcmp(org, "max") && limit) {
    if (strstr(limit, "max_20x")) mult = " 20x";
    else if (strstr(limit, "max_5x")) mult = " 5x";
  }
  snprintf(out, n, "%s%s", org, mult);
  if (out[0] >= 'a' && out[0] <= 'z') out[0] -= 'a' - 'A';
}

static void plan_sources(PlanInfo& p, JsonVariantConst rows, const char* name_key, const char* share_key) {
  if (!rows.is<JsonArrayConst>()) return;
  p.src_n = 0;
  for (JsonObjectConst r : rows.as<JsonArrayConst>()) {
    const char* name = r[name_key].as<const char*>();
    float share = json_float(r[share_key], -1);
    if (!name || share < 0 || p.src_n >= PLAN_SRC_N) continue;
    PlanSource& s = p.src[p.src_n++];
    strlcpy(s.name, name, sizeof(s.name));
    s.share = share > 100 ? 100 : share;
  }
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
  filter["seven_day_breakdown"]["rows"][0]["display_name"] = true;
  filter["seven_day_breakdown"]["rows"][0]["percent"] = true;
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
  PlanInfo& plan = g_state.acc[slot].plan;
  plan_sources(plan, doc["seven_day_breakdown"]["rows"], "display_name", "percent");
  if (ex["is_enabled"].is<bool>()) plan.extra_usage = ex["is_enabled"].as<bool>();
  if (plan.src_n) plan.updated = stamp();
  q.ok = true;
  q.error[0] = 0;
  q.updated = stamp();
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
  g_state.acc[slot].rev++;
  log_i("codex ok: 5h=%.0f 7d=%.0f", p5, p7);
  return true;
}

// ---------------- Account details ----------------

static bool claude_profile_fetch(int slot,UsageRequest& request) {
  JsonDocument filter;   // organization only: the account object holds name and email
  for (const char* k : {"organization_type", "rate_limit_tier", "subscription_status", "billing_type",
                        "subscription_created_at", "has_extra_usage_enabled"}) filter["organization"][k] = true;
  JsonDocument doc;
  char err[48];
  int code = usage_get(slot,"https://api.anthropic.com/api/oauth/profile",doc,filter,err,sizeof(err),request);
  JsonVariantConst o = doc["organization"];
  const char* type = o["organization_type"].as<const char*>();
  if (code != 200 || !type) { log_w("claude profile: %d %s", code, err); return false; }
  StateGuard g;
  if (!usage_current(slot,request)) return false;
  PlanInfo& p = g_state.acc[slot].plan;
  plan_tier(type, o["rate_limit_tier"].as<const char*>(), p.tier, sizeof(p.tier));
  strlcpy(p.status, o["subscription_status"] | "", sizeof(p.status));
  strlcpy(p.billing, o["billing_type"] | "", sizeof(p.billing));
  p.since = parse_iso8601(o["subscription_created_at"].as<const char*>());
  if (o["has_extra_usage_enabled"].is<bool>()) p.extra_usage = o["has_extra_usage_enabled"].as<bool>();
  p.updated = stamp();
  QuotaData& q = g_state.acc[slot].quota;
  const char* badge = strncmp(type, "claude_", 7) ? type : type + 7;
  strlcpy(q.plan, badge, sizeof(q.plan));
  g_state.acc[slot].rev++;
  return true;
}

static bool codex_tokens_fetch(int slot,UsageRequest& request) {
  JsonDocument filter;   // stats only: the profile object holds the user's name
  for (const char* k : {"lifetime_tokens", "peak_daily_tokens", "current_streak_days"}) filter["stats"][k] = true;
  filter["stats"]["daily_usage_buckets"][0]["start_date"] = true;
  filter["stats"]["daily_usage_buckets"][0]["tokens"] = true;
  filter["metadata"]["stats_as_of"] = true;
  JsonDocument doc;
  char err[48];
  int code = usage_get(slot,"https://chatgpt.com/backend-api/wham/profiles/me",doc,filter,err,sizeof(err),request);
  JsonVariantConst s = doc["stats"];
  if (code != 200 || !s.is<JsonObjectConst>()) { log_w("codex tokens: %d %s", code, err); return false; }

  TokenStats t;
  t.lifetime = s["lifetime_tokens"] | (uint64_t)0;
  t.peak = json_u32(s["peak_daily_tokens"]);
  t.streak = (uint16_t)json_u32(s["current_streak_days"]);
  JsonArrayConst days = s["daily_usage_buckets"].as<JsonArrayConst>();
  uint32_t last = parse_iso8601(doc["metadata"]["stats_as_of"].as<const char*>()) / 86400;
  for (JsonObjectConst d : days) {
    uint32_t day = parse_iso8601(d["start_date"].as<const char*>()) / 86400;
    if (day > last) last = day;
  }
  if (last) {
    t.end = last * 86400;
    for (JsonObjectConst d : days) {
      uint32_t day = parse_iso8601(d["start_date"].as<const char*>()) / 86400;
      if (day && day <= last && last - day < USAGE_DAYS) t.daily[USAGE_DAYS - 1 - (last - day)] = json_u32(d["tokens"]);
    }
  }
  t.updated = stamp();

  StateGuard g;
  if (!usage_current(slot,request)) return false;
  g_state.acc[slot].tokens = t;
  g_state.acc[slot].rev++;
  log_i("codex tokens ok: %u days", (unsigned)days.size());
  return true;
}

// Details change slowly: read them after a successful quota fetch, only when due.
static void detail_fetch(int slot,UsageRequest& request) {
  struct Due { char id[ACC_ID_LEN]; uint32_t generation, at_ms; };
  static Due due[MAX_ACCOUNTS];   // net_task only
  Due& d = due[slot];
  if (!strcmp(d.id,request.id) && d.generation==request.generation && (int32_t)(millis()-d.at_ms)<0) return;
  const bool claude = request.provider==PROV_CLAUDE;
  auto fetch = [&] { return claude ? claude_profile_fetch(slot,request) : codex_tokens_fetch(slot,request); };
  const bool ok = fetch() || fetch();   // a truncated body is usually transient: try twice
  const uint32_t wait_s = !ok ? 60 : claude ? 6*3600 : 1800;   // failed: again at the next quota poll
  strlcpy(d.id,request.id,sizeof(d.id));
  d.generation=request.generation;
  d.at_ms=millis()+wait_s*1000;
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
  if(!(r.provider==PROV_CLAUDE?claude_fetch(slot,r):codex_fetch(slot,r))) return false;
  detail_fetch(slot,r);
  return true;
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
  JsonVariantConst tk = b["tokens"];
  if (tk.is<JsonObjectConst>()) {
    TokenStats t;
    t.lifetime = tk["lifetime"] | (uint64_t)0;
    t.peak = json_u32(tk["peak"]);
    t.streak = (uint16_t)json_u32(tk["streak"]);
    t.end = json_u32(tk["end"]);
    JsonArrayConst days = tk["daily"].as<JsonArrayConst>();
    int at = USAGE_DAYS - (int)days.size();          // right-aligned: the last entry is `end`
    for (JsonVariantConst v : days) { if (at >= 0 && at < USAGE_DAYS) t.daily[at] = json_u32(v); ++at; }
    t.updated = stamp();
    g_state.acc[slot].tokens = t;
  }
  JsonVariantConst pi = b["plan_info"];
  if (pi.is<JsonObjectConst>()) {
    PlanInfo& p = g_state.acc[slot].plan;
    if (pi["tier"].is<const char*>()) strlcpy(p.tier, pi["tier"].as<const char*>(), sizeof(p.tier));
    if (pi["status"].is<const char*>()) strlcpy(p.status, pi["status"].as<const char*>(), sizeof(p.status));
    if (pi["billing"].is<const char*>()) strlcpy(p.billing, pi["billing"].as<const char*>(), sizeof(p.billing));
    if (!pi["since"].isNull()) p.since = json_u32(pi["since"]);
    if (pi["extra_usage"].is<bool>()) p.extra_usage = pi["extra_usage"].as<bool>();
    plan_sources(p, pi["sources"], "name", "share");
    p.updated = stamp();
  }

  q.ok = perr[0] == 0;
  strlcpy(q.error, perr, sizeof(q.error));
  q.updated = stamp();
  g_state.acc[slot].rev++;
  return true;
}
