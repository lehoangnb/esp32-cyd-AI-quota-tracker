// Device-owned OAuth. Only net_task opens TLS; callbacks enqueue or create local PKCE state.
// Every operation carries a generation, so logout/restart/factory-reset cannot resurrect a grant.
#include "auth.h"
#include "oauth_consts.h"
#include "oauth_helpers.h"
#include "config.h"
#include "net.h"
#include "http_util.h"
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <utility>

namespace {
struct Tokens {
  String access, refresh, account;
  uint32_t expires = 0;
  AuthMethod method = AUTH_METHOD_NONE;
};
enum Command : uint8_t { CMD_NONE, CMD_CODEX_START, CMD_CLAUDE_FINISH };
struct Login {
  String verifier, state, device_id;
  uint32_t deadline = 0, next_poll = 0, interval = 5000;
};
Tokens s_tokens[MAX_ACCOUNTS];
Login s_login;
char s_login_id[ACC_ID_LEN] = "";
Command s_command = CMD_NONE;
String s_input;
uint32_t s_gen[MAX_ACCOUNTS] = {}, s_retry[MAX_ACCOUNTS] = {};
bool s_blocked[MAX_ACCOUNTS] = {};
uint32_t s_epoch = 0;
void invalidate(int p) { s_gen[p]=++s_epoch; }
const char* key(int p) { return config_get().accounts[p].id; } // caller holds lock
Provider provider(int p) { return config_get().accounts[p].provider; }
bool valid(int p) { return p>=0 && p<config_get().account_n; }

void wipe(String& s) {
  if (s.length()) { volatile char* b = const_cast<char*>(s.c_str()); for (size_t i=0; i<s.length(); ++i) b[i]=0; }
  s = "";
}
void clear_tokens(Tokens& t) { wipe(t.access); wipe(t.refresh); wipe(t.account); t.expires=0; t.method=AUTH_METHOD_NONE; }
void clear_login(Login& l) { wipe(l.verifier); wipe(l.state); wipe(l.device_id); l.deadline=0; l.next_poll=0; }
// Generations follow credentials when slots move. An OAuth refresh that already rotated a
// token can still commit to that same account after reorder; logout/removal invalidate it.
bool current(int& p, uint32_t gen) {
  if(!gen) return false;
  if(!valid(p) || s_gen[p]!=gen) {
    p=-1;
    for(int i=0;i<config_get().account_n;++i) if(s_gen[i]==gen) { p=i; break; }
  }
  return valid(p) && (g_state.login.slot!=p || !strcmp(s_login_id,key(p)));
} // caller holds StateGuard
void changed(int p) { ++g_state.acc[p].rev; }
void fail(int p, uint32_t gen, const char* msg, bool terminal = false) {
  StateGuard g;
  if (!current(p, gen)) return;
  AuthInfoLite& a = g_state.acc[p].auth;
  a.state = AUTH_S_ERROR;
  if(g_state.login.slot==p) { g_state.login=PendingLogin(); clear_login(s_login); wipe(s_input); s_command=CMD_NONE; }
  strlcpy(a.error, msg, sizeof(a.error));
  if (terminal) s_blocked[p]=true;
  s_retry[p]=millis()+60000;
  changed(p);
}
String encode(const String& in) {
  static const char hex[]="0123456789ABCDEF";
  String out; out.reserve(in.length()*2);
  for (size_t i=0;i<in.length();++i) {
    uint8_t c=in[i];
    if ((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~') out+=char(c);
    else { out+='%'; out+=hex[c>>4]; out+=hex[c&15]; }
  }
  return out;
}
String random_b64() {
  uint8_t b[32]; esp_fill_random(b,sizeof(b));
  std::string s=oauth::base64url(b,sizeof(b));
  memset(b,0,sizeof(b));
  return String(s.c_str());
}
bool persist(int p, const Tokens& t) { // guarded commit; NVS blob is atomic, may exceed 4KB
  JsonDocument d;
  d["access"]=t.access; d["refresh"]=t.refresh; d["account"]=t.account;
  d["expires"]=t.expires; d["method"]=uint8_t(t.method);
  if(d.overflowed()) return false;
  String blob; size_t expected=measureJson(d);
  if(serializeJson(d,blob)!=expected || blob.length()!=expected) { wipe(blob); return false; }
  Preferences prefs;
  bool ok=prefs.begin("aiqauth",false);
  if(ok) { ok=prefs.putBytes(key(p),blob.c_str(),blob.length())==blob.length(); prefs.end(); }
  wipe(blob);
  return ok;
}
bool erase(int p) {
  Preferences prefs;
  if(!prefs.begin("aiqauth",false)) return false;
  bool ok=!prefs.isKey(key(p)) || prefs.remove(key(p)); prefs.end(); return ok;
}
// HTTP/1.0 avoids chunk framing; whitelist response fields and never log response bodies.
// Diagnostics for the last failed transport (shown in the WebUI error, never secrets).
int s_tls_err = 0; uint32_t s_heap_free = 0, s_heap_blk = 0;
int post_once(const char* url, String& body, bool form, JsonDocument& doc, bool rsa) {
  bool ready=tls_heap_ready(5000);
  s_tls_err=0; s_heap_free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
  s_heap_blk=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
  if(!ready) return -100;
  WiFiClientSecure client;
  tls_pin(client,rsa);   // tokens travel here: verified against the pinned roots
  HTTPClient http; http.useHTTP10(true); http.setReuse(false);
  http.setConnectTimeout(10000); http.setTimeout(15000);
  if(!http.begin(client,url)) return -1;
  http.addHeader("Content-Type",form?"application/x-www-form-urlencoded":"application/json");
  http.addHeader("Accept","application/json");
  int status=http.POST(body);
  if(status<0) { char b[8]; s_tls_err=client.lastError(b,sizeof(b)); }
  if(status>0) {
    JsonDocument filter;
    for(const char* k : {"access_token","refresh_token","id_token","expires_in","device_auth_id",
         "user_code","usercode","interval","authorization_code","code_verifier","error"}) filter[k]=true;
    auto e=deserializeJson(doc,http.getStream(),DeserializationOption::Filter(filter));
    if(e && status>=200 && status<300) status=-101;
  }
  http.end(); return status;
}
// Status -1 means the connection (TCP or handshake) failed before anything was sent, so repeating it
// is safe even for single-use codes and rotating refresh tokens. Other errors are never repeated.
int post(const char* url, String& body, bool form, JsonDocument& doc) {
  bool rsa=false;
  for(int attempt=1;;) {
    int status=post_once(url,body,form,doc,rsa);
    if(status!=-1) return status;
    if(s_tls_err==TLS_ERR_CERT) { if(rsa) return status; rsa=true; continue; }
    if(attempt++>=3) return status;
    vTaskDelay(pdMS_TO_TICKS(1500));
  }
}
int post_json(const char* url, JsonDocument& request, JsonDocument& response) {
  String body; serializeJson(request,body); request.clear();
  int status=post(url,body,false,response); wipe(body); return status;
}
bool save_response(int p,uint32_t gen,JsonDocument& d,bool refresh) {
  Tokens t; Provider prov;
  {
    StateGuard g;
    if(!current(p,gen)) return false;
    prov=provider(p);
    if(refresh) t=s_tokens[p];
  }
  String access=d["access_token"] | "";
  if(access.isEmpty() || access.length()>8192) { fail(p,gen,"invalid token response"); return false; }
  t.access=access; wipe(access);
  const char* rt=d["refresh_token"] | "";
  if(*rt) t.refresh=rt;
  uint32_t now=net_now(), ttl=d["expires_in"].as<uint32_t>();
  t.expires=now && ttl && ttl<315360000UL ? now+ttl : 0;
  t.method=prov==PROV_CODEX?AUTH_DEVICE_CODE:AUTH_OAUTH;
  if(prov==PROV_CODEX) {
    oauth::JwtClaims c;
    if(oauth::jwt_claims(t.access.c_str(),c)) {
      if(c.expires) t.expires=c.expires;
      if(!c.account_id.empty()) t.account=c.account_id.c_str();
    }
    const char* id=d["id_token"] | "";
    if(*id && oauth::jwt_claims(id,c) && !c.account_id.empty()) t.account=c.account_id.c_str();
    // id_token is deliberately discarded; its ~1-hour exp is NOT the access expiry.
    if(t.account.isEmpty()) { fail(p,gen,"missing account id"); return false; }
  }
  if(t.refresh.isEmpty() || !t.expires) { fail(p,gen,"missing refresh/expiry"); return false; }
  d.clear();
  StateGuard g;
  if(!current(p,gen)) { clear_tokens(t); return false; }
  clear_tokens(s_tokens[p]); s_tokens[p]=t; clear_tokens(t);
  // Commit rotation before exposing success. Guard serializes logout/reset with NVS commit.
  bool saved=persist(p,s_tokens[p]);
  AuthInfoLite& a=g_state.acc[p].auth; a=AuthInfoLite();
  a.method=s_tokens[p].method; a.expires=s_tokens[p].expires;
  a.state=saved?AUTH_S_OK:AUTH_S_ERROR;
  if(!saved) strlcpy(a.error,"auth save failed",sizeof(a.error));
  s_blocked[p]=!saved; s_retry[p]=0;
  if(g_state.login.slot==p) { clear_login(s_login); wipe(s_input); s_command=CMD_NONE; g_state.login=PendingLogin(); }
  g_state.req_refresh=true; changed(p); return saved;
}
bool token_result(int p,uint32_t gen,int status,JsonDocument& d,bool refresh) {
  if(status>=200 && status<300) return save_response(p,gen,d,refresh);
  const char* error=d["error"].is<const char*>()? d["error"].as<const char*>() : (d["error"]["code"] | "");
  bool invalid=!strcmp(error,"invalid_grant") || !strcmp(error,"refresh_token_reused") ||
               !strcmp(error,"refresh_token_expired") || !strcmp(error,"refresh_token_invalid");
  if(invalid) fail(p,gen,"login again",true);
  else {
    char e[48];
    if(status==-100) snprintf(e,sizeof(e),"low memory %uk/%uk, retry",(unsigned)(s_heap_free/1024),(unsigned)(s_heap_blk/1024));
    else if(status<0 && s_tls_err==TLS_ERR_CERT) strlcpy(e,"TLS cert not trusted",sizeof(e));
    else if(status<0) snprintf(e,sizeof(e),"OAuth net %d tls -0x%04X heap %uk/%uk",status,
                          (unsigned)(-s_tls_err),(unsigned)(s_heap_free/1024),(unsigned)(s_heap_blk/1024));
    else snprintf(e,sizeof(e),"OAuth HTTP %d",status);
    log_e("%s", e); fail(p,gen,e);
  }
  return false;
}
void codex_start(int p,uint32_t gen) {
  JsonDocument req,d; req["client_id"]=oauth::CODEX_CLIENT_ID;
  int status=post_json(oauth::CODEX_USERCODE,req,d);
  if(status!=200) { token_result(p,gen,status,d,false); return; }
  String id=d["device_auth_id"] | "", code=d["user_code"] | "";
  if(code.isEmpty()) code=d["usercode"] | "";
  uint32_t interval=d["interval"].as<uint32_t>();
  if(id.isEmpty() || code.isEmpty() || code.length()>=sizeof(g_state.login.user_code)) { fail(p,gen,"invalid device-code response"); return; }
  StateGuard g;
  if(!current(p,gen)) return;
  Login& l=s_login; l.device_id=id;
  l.interval=max(1UL,min((unsigned long)interval,(unsigned long)oauth::LOGIN_TTL_S))*1000UL;
  l.deadline=millis()+oauth::LOGIN_TTL_S*1000UL; l.next_poll=millis()+l.interval;
  PendingLogin& a=g_state.login;
  strlcpy(a.user_code,code.c_str(),sizeof(a.user_code));
  strlcpy(a.verification_uri,oauth::CODEX_VERIFY,sizeof(a.verification_uri));
  a.code_expires=net_now()?net_now()+oauth::LOGIN_TTL_S:0;
  changed(p);
}
void codex_poll(int p,uint32_t gen, const String& id, const String& code) {
  JsonDocument req,d; req["device_auth_id"]=id; req["user_code"]=code;
  int status=post_json(oauth::CODEX_POLL,req,d);
  // Transport / low-memory failures keep the code on screen and poll again until it expires.
  if(status==403 || status==404 || status==429 || (status<0 && status!=-101 && s_tls_err!=TLS_ERR_CERT)) {
    StateGuard g;
    if(current(p,gen)) {
      if(status==429) s_login.interval=min(oauth::LOGIN_TTL_S*1000UL,(unsigned long)s_login.interval+5000UL);
      s_login.next_poll=millis()+s_login.interval;
    }
    return;
  }
  if(status!=200) { token_result(p,gen,status,d,false); return; }
  String code_value=d["authorization_code"] | "", verifier=d["code_verifier"] | "";
  d.clear();
  if(code_value.isEmpty() || verifier.isEmpty()) { fail(p,gen,"invalid poll response"); return; }
  { StateGuard g; if(!current(p,gen)) return; }
  // Poll connection has closed before token exchange starts (only one TLS allocation).
  String body="grant_type=authorization_code&client_id="+encode(oauth::CODEX_CLIENT_ID)+
      "&redirect_uri="+encode(oauth::CODEX_REDIRECT)+"&code="+encode(code_value)+"&code_verifier="+encode(verifier);
  wipe(code_value); wipe(verifier);
  status=post(oauth::CODEX_TOKEN,body,true,d); wipe(body);
  token_result(p,gen,status,d,false);
}
void claude_finish(int p,uint32_t gen,const String& code) {
  JsonDocument req,d;
  {
    StateGuard g;
    if(!current(p,gen)) return;
    if(s_login.verifier.isEmpty() || !s_login.deadline ||
       (int32_t)(millis()-s_login.deadline)>=0) {
      fail(p,gen,"login code expired",true); return;
    }
    req["state"]=s_login.state; req["code_verifier"]=s_login.verifier;
  }
  req["grant_type"]="authorization_code"; req["client_id"]=oauth::CLAUDE_CLIENT_ID;
  req["code"]=code; req["redirect_uri"]=oauth::CLAUDE_REDIRECT;
  int status=post_json(oauth::CLAUDE_TOKEN,req,d);
  token_result(p,gen,status,d,false);
}
}

const char* auth_state_name(AuthState s) {
  switch(s) { case AUTH_S_PENDING:return "pending"; case AUTH_S_OK:return "ok";
    case AUTH_S_REFRESHING:return "refreshing"; case AUTH_S_ERROR:return "error"; default:return "none"; }
}
void auth_init() {
  StateGuard guard;
  Preferences prefs; if(!prefs.begin("aiqauth",false)) return;
  for(uint8_t i=0;i<config_get().account_n;++i) {
    int p=i; invalidate(p); size_t n=prefs.isKey(key(p))?prefs.getBytesLength(key(p)):0;
    if(!n || n>20000) continue;
    char* buf=(char*)malloc(n+1); if(!buf) continue;
    size_t got=prefs.getBytes(key(p),buf,n); buf[n]=0;
    JsonDocument d; auto e=deserializeJson(d,(const char*)buf,got);
    memset(buf,0,n); free(buf); if(e) continue;
    Tokens& t=s_tokens[p]; t.access=d["access"] | ""; t.refresh=d["refresh"] | "";
    t.account=d["account"] | ""; t.expires=d["expires"] | uint32_t(0);
    t.method=(AuthMethod)(d["method"] | 0);
    bool valid=!t.access.isEmpty() && (provider(p)==PROV_CLAUDE?
      (t.method==AUTH_SETUP_TOKEN || (t.method==AUTH_OAUTH && !t.refresh.isEmpty() && t.expires)):
      (t.method==AUTH_DEVICE_CODE && !t.refresh.isEmpty() && !t.account.isEmpty() && t.expires));
    if(!valid) { clear_tokens(t); continue; }
    StateGuard g; AuthInfoLite& a=g_state.acc[p].auth;
    a.state=AUTH_S_OK; a.method=t.method; a.expires=t.expires; changed(p);
  }
  prefs.end();
}

bool auth_start_codex(int p) {
  StateGuard g;
  if(!valid(p) || provider(p)!=PROV_CODEX || g_state.login.slot>=0) return false;
  invalidate(p); clear_login(s_login); wipe(s_input); s_blocked[p]=true;
  strlcpy(s_login_id,key(p),sizeof(s_login_id));
  g_state.login=PendingLogin(); g_state.login.slot=p;
  s_login.deadline=millis()+oauth::LOGIN_TTL_S*1000UL;
  s_command=CMD_CODEX_START;
  g_state.acc[p].auth=AuthInfoLite(); g_state.acc[p].auth.state=AUTH_S_PENDING;
  g_state.acc[p].auth.method=AUTH_DEVICE_CODE;
  changed(p); return true;
}
bool auth_start_claude(int p,String& url) {
  StateGuard g;
  if(!valid(p) || provider(p)!=PROV_CLAUDE || g_state.login.slot>=0) return false;
  String verifier=random_b64(), state=random_b64();
  std::string challenge=oauth::pkce_s256(verifier.c_str());
  if(challenge.empty()) return false;
  url=String(oauth::CLAUDE_AUTHORIZE)+"?code=true&response_type=code&client_id="+oauth::CLAUDE_CLIENT_ID+
      "&redirect_uri="+encode(oauth::CLAUDE_REDIRECT)+"&scope="+encode(oauth::CLAUDE_SCOPE)+
      "&code_challenge="+challenge.c_str()+"&code_challenge_method=S256&state="+state;
  invalidate(p); clear_login(s_login); wipe(s_input); s_command=CMD_NONE; s_blocked[p]=true;
  strlcpy(s_login_id,key(p),sizeof(s_login_id));
  s_login.verifier=verifier; s_login.state=state;
  s_login.deadline=millis()+oauth::LOGIN_TTL_S*1000UL;
  wipe(verifier); wipe(state);
  g_state.login=PendingLogin(); g_state.login.slot=p;
  g_state.login.code_expires=net_now()?net_now()+oauth::LOGIN_TTL_S:0;
  strlcpy(g_state.login.authorize_url,url.c_str(),sizeof(g_state.login.authorize_url));
  g_state.acc[p].auth=AuthInfoLite();
  g_state.acc[p].auth.state=AUTH_S_PENDING; g_state.acc[p].auth.method=AUTH_OAUTH;
  changed(p); return true;
}
bool auth_finish_claude(int p,const String& input,String& error) {
  StateGuard g;
  if(!valid(p) || provider(p)!=PROV_CLAUDE || g_state.login.slot!=p || strcmp(s_login_id,key(p)) ||
     s_login.verifier.isEmpty() || s_command!=CMD_NONE ||
     (int32_t)(millis()-s_login.deadline)>=0) { error="start login first"; return false; }
  std::string code;
  if(!oauth::split_code(input.c_str(),s_login.state.c_str(),code)) { error="invalid code or state"; return false; }
  s_input=code.c_str(); s_command=CMD_CLAUDE_FINISH; return true;
}
bool auth_setup_claude(int p,const String& token) {
  if(!token.startsWith("sk-ant-oat01-") || token.length()>4096 || token.indexOf(' ')>=0 || token.indexOf('\n')>=0 || token.indexOf('\r')>=0) return false;
  StateGuard g;
  if(!valid(p) || provider(p)!=PROV_CLAUDE || (g_state.login.slot>=0 && g_state.login.slot!=p)) return false;
  if(g_state.login.slot==p) auth_cancel();
  invalidate(p);
  clear_tokens(s_tokens[p]); Tokens& t=s_tokens[p]; t.access=token; t.method=AUTH_SETUP_TOKEN;
  bool saved=persist(p,t);
  g_state.acc[p].auth=AuthInfoLite(); AuthInfoLite& a=g_state.acc[p].auth; a.method=AUTH_SETUP_TOKEN;
  a.state=saved?AUTH_S_OK:AUTH_S_ERROR;
  if(!saved) strlcpy(a.error,"auth save failed",sizeof(a.error));
  s_blocked[p]=!saved; s_retry[p]=0; g_state.req_refresh=true;
  changed(p); return saved;
}
void auth_cancel() {
  StateGuard g;
  int p=g_state.login.slot;
  if(valid(p)) {
    invalidate(p); s_blocked[p]=false;
    AuthInfoLite& a=g_state.acc[p].auth; a=AuthInfoLite();
    if(!s_tokens[p].access.isEmpty()) {
      a.state=AUTH_S_OK; a.method=s_tokens[p].method; a.expires=s_tokens[p].expires;
    }
    changed(p);
  }
  clear_login(s_login); s_login_id[0]=0; wipe(s_input); s_command=CMD_NONE;
  g_state.login=PendingLogin();
}
void auth_new_slot(int slot) {
  // Caller holds state_lock(); stale operations cannot bind to a reused slot.
  invalidate(slot); clear_tokens(s_tokens[slot]); s_retry[slot]=0; s_blocked[slot]=false;
}
void auth_swap_slots(int a,int b) {
  // Config and AccountState have already been swapped by the caller under the same lock.
  std::swap(s_tokens[a],s_tokens[b]); std::swap(s_retry[a],s_retry[b]); std::swap(s_blocked[a],s_blocked[b]);
  std::swap(s_gen[a],s_gen[b]);
  if(g_state.login.slot==a) g_state.login.slot=b;
  else if(g_state.login.slot==b) g_state.login.slot=a;
}
void auth_logout(int p) {
  StateGuard g; if(!valid(p)) return;
  if(g_state.login.slot==p) auth_cancel();
  invalidate(p); clear_tokens(s_tokens[p]); s_blocked[p]=false; s_retry[p]=0;
  uint32_t rev=g_state.acc[p].rev;
  g_state.acc[p]=AccountState(); g_state.acc[p].rev=rev+1;
  if(!erase(p)) fail(p,s_gen[p],"auth erase failed",true);
}
void auth_factory_reset() {
  StateGuard g; auth_cancel();
  for(int i=0;i<MAX_ACCOUNTS;++i) {
    invalidate(i); clear_tokens(s_tokens[i]); s_retry[i]=0; s_blocked[i]=false;
    g_state.acc[i]=AccountState();
  }
  Preferences prefs;
  if(prefs.begin("aiqauth",false)) { prefs.clear(); prefs.end(); }
}
void auth_status_json(JsonDocument& doc) {
  StateGuard g;
  JsonObject login=doc["login"].to<JsonObject>();
  const PendingLogin& l=g_state.login;
  if(valid(l.slot)) login["account"]=key(l.slot); else login["account"]=nullptr;
  login["authorize_url"]=l.authorize_url; login["user_code"]=l.user_code;
  login["verification_uri"]=l.verification_uri; login["code_expires"]=l.code_expires;
  JsonObject accounts=doc["accounts"].to<JsonObject>();
  for(int p=0;p<config_get().account_n;++p) {
    const AuthInfoLite& a=g_state.acc[p].auth;
    JsonObject o=accounts[key(p)].to<JsonObject>();
    o["mode"]=prov_mode_name(config_get().accounts[p].mode);
    o["state"]=auth_state_name(a.state); o["expires"]=a.expires; o["error"]=a.error;
    o["method"]=a.method==AUTH_OAUTH?"oauth":a.method==AUTH_SETUP_TOKEN?"setup_token":a.method==AUTH_DEVICE_CODE?"device_code":"none";
    if(account_first(provider(p))==p) {
      JsonObject legacy=doc[provider_name(provider(p))].to<JsonObject>(); legacy.set(o);
      legacy["authorize_url"]=l.slot==p?l.authorize_url:"";
      legacy["user_code"]=l.slot==p?l.user_code:"";
      legacy["verification_uri"]=l.slot==p?l.verification_uri:"";
      legacy["code_expires"]=l.slot==p?l.code_expires:0;
    }
  }
}
bool auth_credentials(int p,String& access,String& account) {
  StateGuard g;
  if(!valid(p) || g_state.acc[p].auth.state!=AUTH_S_OK) return false;
  access=s_tokens[p].access; account=s_tokens[p].account; return !access.isEmpty();
}
bool auth_refresh(int p,bool force) {
  String refresh; uint32_t gen; Provider prov;
  {
    StateGuard g; if(!valid(p)) return false; prov=provider(p); Tokens& t=s_tokens[p]; AuthInfoLite& a=g_state.acc[p].auth; uint32_t now=net_now();
    if(a.state==AUTH_S_PENDING || a.state==AUTH_S_NONE || s_blocked[p] || t.method==AUTH_SETUP_TOKEN || t.refresh.isEmpty()) return false;
    if(!force && (!now || !t.expires || t.expires>now+oauth::REFRESH_LEAD_S || (int32_t)(millis()-s_retry[p])<0)) return false;
    if(!now) return false; // expiry persistence requires a real clock
    gen=s_gen[p]; refresh=t.refresh; a.state=AUTH_S_REFRESHING; changed(p);
  }
  JsonDocument req,d; req["grant_type"]="refresh_token"; req["refresh_token"]=refresh;
  req["client_id"]=prov==PROV_CODEX?oauth::CODEX_CLIENT_ID:oauth::CLAUDE_CLIENT_ID;
  wipe(refresh); // no scope: current CLI preserves the complete original grant
  int status=post_json(prov==PROV_CODEX?oauth::CODEX_TOKEN:oauth::CLAUDE_TOKEN,req,d);
  return token_result(p,gen,status,d,true);
}
void auth_usage_error(int p,int code) {
  StateGuard g; AuthInfoLite& a=g_state.acc[p].auth;
  if(a.state!=AUTH_S_OK) return;
  if(code==401) { a.state=AUTH_S_ERROR; strlcpy(a.error,"login again",sizeof(a.error)); s_blocked[p]=true; changed(p); }
  if(code==403 && provider(p)==PROV_CLAUDE && a.method==AUTH_SETUP_TOKEN) {
    a.state=AUTH_S_ERROR; strlcpy(a.error,"setup-token lacks profile; use OAuth",sizeof(a.error)); s_blocked[p]=true; changed(p);
  }
}
void auth_tick(bool connected) {
  int n; { StateGuard g; n=config_get().account_n; }
  for(int p=0;p<n;++p) {
    Command cmd=CMD_NONE; String input,id,code; uint32_t gen; bool device,expired=false,poll=false;
    {
      StateGuard g; if(!valid(p)) continue;
      gen=s_gen[p]; device=config_get().accounts[p].enabled && config_get().accounts[p].mode==MODE_DEVICE;
      if(g_state.login.slot==p && !strcmp(s_login_id,key(p))) {
        expired=s_login.deadline && (int32_t)(millis()-s_login.deadline)>=0;
        if(connected && device && net_now()) {
          cmd=s_command; input=s_input; wipe(s_input); s_command=CMD_NONE;
          poll=provider(p)==PROV_CODEX && !s_login.device_id.isEmpty() && (int32_t)(millis()-s_login.next_poll)>=0;
          if(poll) { id=s_login.device_id; code=g_state.login.user_code; }
        }
      }
    }
    if(expired) { fail(p,gen,"login code expired",true); return; }
    if(cmd==CMD_CODEX_START) { codex_start(p,gen); return; }
    if(cmd==CMD_CLAUDE_FINISH) { claude_finish(p,gen,input); wipe(input); return; }
    if(poll) { codex_poll(p,gen,id,code); return; }
    if(connected && device && auth_refresh(p)) return;
  }
}

uint32_t auth_generation(int slot) { StateGuard g; return valid(slot)?s_gen[slot]:0; }
