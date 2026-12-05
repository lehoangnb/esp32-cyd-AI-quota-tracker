// Device-owned OAuth. Only net_task opens TLS; callbacks enqueue or create local PKCE state.
// Every operation carries a generation, so logout/restart/factory-reset cannot resurrect a grant.
#include "auth.h"
#include "oauth_consts.h"
#include "oauth_helpers.h"
#include "config.h"
#include "net.h"
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>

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
Tokens s_tokens[PROV_COUNT];
Login s_login[PROV_COUNT];
Command s_command[PROV_COUNT] = {};
String s_input[PROV_COUNT];
uint32_t s_gen[PROV_COUNT] = {}, s_retry[PROV_COUNT] = {};
bool s_blocked[PROV_COUNT] = {};
const char* key(Provider p) { return p == PROV_CLAUDE ? "claude" : "codex"; }
void wipe(String& s) {
  if (s.length()) { volatile char* b = const_cast<char*>(s.c_str()); for (size_t i=0; i<s.length(); ++i) b[i]=0; }
  s = "";
}
void clear_tokens(Tokens& t) { wipe(t.access); wipe(t.refresh); wipe(t.account); t.expires=0; t.method=AUTH_METHOD_NONE; }
void clear_login(Login& l) { wipe(l.verifier); wipe(l.state); wipe(l.device_id); l.deadline=0; l.next_poll=0; }
bool current(Provider p, uint32_t gen) { return s_gen[p] == gen; } // caller holds StateGuard
void changed(Provider p) { ++g_state.rev_quota[p]; }
void fail(Provider p, uint32_t gen, const char* msg, bool terminal = false) {
  StateGuard g;
  if (!current(p, gen)) return;
  AuthInfo& a = g_state.auth[p];
  a.state = AUTH_S_ERROR;
  a.authorize_url[0]=a.user_code[0]=a.verification_uri[0]=0;
  a.code_expires=0;
  strlcpy(a.error, msg, sizeof(a.error));
  clear_login(s_login[p]);
  wipe(s_input[p]); s_command[p]=CMD_NONE;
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
bool persist(Provider p, const Tokens& t) { // guarded commit; NVS blob is atomic, may exceed 4KB
  JsonDocument d;
  d["access"]=t.access; d["refresh"]=t.refresh; d["account"]=t.account;
  d["expires"]=t.expires; d["method"]=uint8_t(t.method);
  String blob; serializeJson(d,blob);
  Preferences prefs;
  bool ok=prefs.begin("aiqauth",false);
  if(ok) { ok=prefs.putBytes(key(p),blob.c_str(),blob.length())==blob.length(); prefs.end(); }
  wipe(blob);
  return ok;
}
bool erase(Provider p) {
  Preferences prefs;
  if(!prefs.begin("aiqauth",false)) return false;
  bool ok=!prefs.isKey(key(p)) || prefs.remove(key(p)); prefs.end(); return ok;
}
// HTTP/1.0 avoids chunk framing; whitelist response fields and never log response bodies.
int post(const char* url, String& body, bool form, JsonDocument& doc) {
  if(ESP.getMaxAllocHeap()<36000) return -100;
  WiFiClientSecure client;
  client.setInsecure(); // existing project TLS policy; see USAGE_APIS §7 security limitation
  HTTPClient http; http.useHTTP10(true); http.setReuse(false);
  http.setConnectTimeout(10000); http.setTimeout(15000);
  if(!http.begin(client,url)) return -1;
  http.addHeader("Content-Type",form?"application/x-www-form-urlencoded":"application/json");
  http.addHeader("Accept","application/json");
  int status=http.POST(body);
  if(status>0) {
    JsonDocument filter;
    for(const char* k : {"access_token","refresh_token","id_token","expires_in","device_auth_id",
         "user_code","usercode","interval","authorization_code","code_verifier","error"}) filter[k]=true;
    auto e=deserializeJson(doc,http.getStream(),DeserializationOption::Filter(filter));
    if(e && status>=200 && status<300) status=-101;
  }
  http.end(); return status;
}
int post_json(const char* url, JsonDocument& request, JsonDocument& response) {
  String body; serializeJson(request,body); request.clear();
  int status=post(url,body,false,response); wipe(body); return status;
}
bool save_response(Provider p,uint32_t gen,JsonDocument& d,bool refresh) {
  Tokens t;
  {
    StateGuard g;
    if(!current(p,gen)) return false;
    if(refresh) t=s_tokens[p];
  }
  String access=d["access_token"] | "";
  if(access.isEmpty() || access.length()>8192) { fail(p,gen,"invalid token response"); return false; }
  t.access=access; wipe(access);
  const char* rt=d["refresh_token"] | "";
  if(*rt) t.refresh=rt;
  uint32_t now=net_now(), ttl=d["expires_in"].as<uint32_t>();
  t.expires=now && ttl && ttl<315360000UL ? now+ttl : 0;
  t.method=p==PROV_CODEX?AUTH_DEVICE_CODE:AUTH_OAUTH;
  if(p==PROV_CODEX) {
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
  AuthInfo& a=g_state.auth[p]; a=AuthInfo();
  a.method=s_tokens[p].method; a.expires=s_tokens[p].expires;
  a.state=saved?AUTH_S_OK:AUTH_S_ERROR;
  if(!saved) strlcpy(a.error,"auth save failed",sizeof(a.error));
  s_blocked[p]=!saved; s_retry[p]=0; clear_login(s_login[p]);
  g_state.req_refresh=true; changed(p); return saved;
}
bool token_result(Provider p,uint32_t gen,int status,JsonDocument& d,bool refresh) {
  if(status>=200 && status<300) return save_response(p,gen,d,refresh);
  const char* error=d["error"].is<const char*>()? d["error"].as<const char*>() : (d["error"]["code"] | "");
  bool invalid=!strcmp(error,"invalid_grant") || !strcmp(error,"refresh_token_reused") ||
               !strcmp(error,"refresh_token_expired") || !strcmp(error,"refresh_token_invalid");
  if(invalid) fail(p,gen,"login again",true);
  else { char e[48]; snprintf(e,sizeof(e),"OAuth HTTP %d",status); fail(p,gen,e); }
  return false;
}
void codex_start(uint32_t gen) {
  JsonDocument req,d; req["client_id"]=oauth::CODEX_CLIENT_ID;
  int status=post_json(oauth::CODEX_USERCODE,req,d);
  if(status!=200) { token_result(PROV_CODEX,gen,status,d,false); return; }
  String id=d["device_auth_id"] | "", code=d["user_code"] | "";
  if(code.isEmpty()) code=d["usercode"] | "";
  uint32_t interval=d["interval"].as<uint32_t>();
  if(id.isEmpty() || code.isEmpty() || code.length()>=sizeof(AuthInfo().user_code)) { fail(PROV_CODEX,gen,"invalid device-code response"); return; }
  StateGuard g;
  if(!current(PROV_CODEX,gen)) return;
  Login& l=s_login[PROV_CODEX]; l.device_id=id;
  l.interval=max(1UL,min((unsigned long)interval,(unsigned long)oauth::LOGIN_TTL_S))*1000UL;
  l.deadline=millis()+oauth::LOGIN_TTL_S*1000UL; l.next_poll=millis()+l.interval;
  AuthInfo& a=g_state.auth[PROV_CODEX];
  strlcpy(a.user_code,code.c_str(),sizeof(a.user_code));
  strlcpy(a.verification_uri,oauth::CODEX_VERIFY,sizeof(a.verification_uri));
  a.code_expires=net_now()?net_now()+oauth::LOGIN_TTL_S:0;
  changed(PROV_CODEX);
}
void codex_poll(uint32_t gen, const String& id, const String& code) {
  JsonDocument req,d; req["device_auth_id"]=id; req["user_code"]=code;
  int status=post_json(oauth::CODEX_POLL,req,d);
  if(status==403 || status==404 || status==429) {
    StateGuard g;
    if(current(PROV_CODEX,gen)) {
      if(status==429) s_login[PROV_CODEX].interval=min(oauth::LOGIN_TTL_S*1000UL,(unsigned long)s_login[PROV_CODEX].interval+5000UL);
      s_login[PROV_CODEX].next_poll=millis()+s_login[PROV_CODEX].interval;
    }
    return;
  }
  if(status!=200) { token_result(PROV_CODEX,gen,status,d,false); return; }
  String code_value=d["authorization_code"] | "", verifier=d["code_verifier"] | "";
  d.clear();
  if(code_value.isEmpty() || verifier.isEmpty()) { fail(PROV_CODEX,gen,"invalid poll response"); return; }
  { StateGuard g; if(!current(PROV_CODEX,gen)) return; }
  // Poll connection has closed before token exchange starts (only one TLS allocation).
  String body="grant_type=authorization_code&client_id="+encode(oauth::CODEX_CLIENT_ID)+
      "&redirect_uri="+encode(oauth::CODEX_REDIRECT)+"&code="+encode(code_value)+"&code_verifier="+encode(verifier);
  wipe(code_value); wipe(verifier);
  status=post(oauth::CODEX_TOKEN,body,true,d); wipe(body);
  token_result(PROV_CODEX,gen,status,d,false);
}
void claude_finish(uint32_t gen,const String& code) {
  JsonDocument req,d;
  {
    StateGuard g;
    if(!current(PROV_CLAUDE,gen)) return;
    if(s_login[PROV_CLAUDE].verifier.isEmpty() || !s_login[PROV_CLAUDE].deadline ||
       (int32_t)(millis()-s_login[PROV_CLAUDE].deadline)>=0) {
      fail(PROV_CLAUDE,gen,"login code expired",true); return;
    }
    req["state"]=s_login[PROV_CLAUDE].state; req["code_verifier"]=s_login[PROV_CLAUDE].verifier;
  }
  req["grant_type"]="authorization_code"; req["client_id"]=oauth::CLAUDE_CLIENT_ID;
  req["code"]=code; req["redirect_uri"]=oauth::CLAUDE_REDIRECT;
  int status=post_json(oauth::CLAUDE_TOKEN,req,d);
  token_result(PROV_CLAUDE,gen,status,d,false);
}
}

const char* auth_state_name(AuthState s) {
  switch(s) { case AUTH_S_PENDING:return "pending"; case AUTH_S_OK:return "ok";
    case AUTH_S_REFRESHING:return "refreshing"; case AUTH_S_ERROR:return "error"; default:return "none"; }
}
void auth_init() {
  Preferences prefs; if(!prefs.begin("aiqauth",false)) return;
  for(uint8_t i=0;i<PROV_COUNT;++i) {
    Provider p=(Provider)i; size_t n=prefs.isKey(key(p))?prefs.getBytesLength(key(p)):0;
    if(!n || n>20000) continue;
    char* buf=(char*)malloc(n+1); if(!buf) continue;
    size_t got=prefs.getBytes(key(p),buf,n); buf[n]=0;
    JsonDocument d; auto e=deserializeJson(d,buf,got);
    memset(buf,0,n); free(buf); if(e) continue;
    Tokens& t=s_tokens[p]; t.access=d["access"] | ""; t.refresh=d["refresh"] | "";
    t.account=d["account"] | ""; t.expires=d["expires"] | uint32_t(0);
    t.method=(AuthMethod)(d["method"] | 0);
    bool valid=!t.access.isEmpty() && (p==PROV_CLAUDE?
      (t.method==AUTH_SETUP_TOKEN || (t.method==AUTH_OAUTH && !t.refresh.isEmpty() && t.expires)):
      (t.method==AUTH_DEVICE_CODE && !t.refresh.isEmpty() && !t.account.isEmpty() && t.expires));
    if(!valid) { clear_tokens(t); continue; }
    StateGuard g; AuthInfo& a=g_state.auth[p];
    a.state=AUTH_S_OK; a.method=t.method; a.expires=t.expires; changed(p);
  }
  prefs.end();
}

bool auth_start_codex() {
  StateGuard g; Provider p=PROV_CODEX;
  ++s_gen[p]; clear_login(s_login[p]); wipe(s_input[p]); s_blocked[p]=true;
  s_command[p]=CMD_CODEX_START;
  g_state.auth[p]=AuthInfo(); g_state.auth[p].state=AUTH_S_PENDING; g_state.auth[p].method=AUTH_DEVICE_CODE;
  changed(p); return true;
}
bool auth_start_claude(String& url) {
  String verifier=random_b64(), state=random_b64();
  std::string challenge=oauth::pkce_s256(verifier.c_str());
  if(challenge.empty()) return false;
  url=String(oauth::CLAUDE_AUTHORIZE)+"?code=true&response_type=code&client_id="+oauth::CLAUDE_CLIENT_ID+
      "&redirect_uri="+encode(oauth::CLAUDE_REDIRECT)+"&scope="+encode(oauth::CLAUDE_SCOPE)+
      "&code_challenge="+challenge.c_str()+"&code_challenge_method=S256&state="+state;
  StateGuard g; Provider p=PROV_CLAUDE;
  ++s_gen[p]; clear_login(s_login[p]); wipe(s_input[p]); s_command[p]=CMD_NONE; s_blocked[p]=true;
  s_login[p].verifier=verifier; s_login[p].state=state;
  s_login[p].deadline=millis()+oauth::LOGIN_TTL_S*1000UL;
  wipe(verifier); wipe(state);
  g_state.auth[p]=AuthInfo(); AuthInfo& a=g_state.auth[p]; a.state=AUTH_S_PENDING; a.method=AUTH_OAUTH;
  strlcpy(a.authorize_url,url.c_str(),sizeof(a.authorize_url)); changed(p); return true;
}
bool auth_finish_claude(const String& input,String& error) {
  StateGuard g; Provider p=PROV_CLAUDE;
  if(g_state.auth[p].state!=AUTH_S_PENDING || s_login[p].verifier.isEmpty() || s_command[p]!=CMD_NONE ||
     (int32_t)(millis()-s_login[p].deadline)>=0) { error="start login first"; return false; }
  std::string code;
  if(!oauth::split_code(input.c_str(),s_login[p].state.c_str(),code)) { error="invalid code or state"; return false; }
  s_input[p]=code.c_str(); s_command[p]=CMD_CLAUDE_FINISH; return true;
}
bool auth_setup_claude(const String& token) {
  if(!token.startsWith("sk-ant-oat01-") || token.length()>4096 || token.indexOf(' ')>=0 || token.indexOf('\n')>=0 || token.indexOf('\r')>=0) return false;
  StateGuard g; Provider p=PROV_CLAUDE;
  ++s_gen[p]; clear_login(s_login[p]); wipe(s_input[p]); s_command[p]=CMD_NONE;
  clear_tokens(s_tokens[p]); Tokens& t=s_tokens[p]; t.access=token; t.method=AUTH_SETUP_TOKEN;
  bool saved=persist(p,t);
  g_state.auth[p]=AuthInfo(); AuthInfo& a=g_state.auth[p]; a.method=AUTH_SETUP_TOKEN;
  a.state=saved?AUTH_S_OK:AUTH_S_ERROR;
  if(!saved) strlcpy(a.error,"auth save failed",sizeof(a.error));
  s_blocked[p]=!saved; s_retry[p]=0; g_state.req_refresh=true;
  changed(p); return saved;
}
void auth_logout(Provider p) {
  StateGuard g; ++s_gen[p]; wipe(s_input[p]); clear_login(s_login[p]); s_command[p]=CMD_NONE;
  clear_tokens(s_tokens[p]); s_blocked[p]=false; s_retry[p]=0;
  g_state.auth[p]=AuthInfo(); g_state.quota[p]=QuotaData(); g_state.history[p]=HistoryRing(); changed(p);
  if(!erase(p)) fail(p,s_gen[p],"auth erase failed",true);
}
void auth_factory_reset() {
  StateGuard g;
  for(uint8_t i=0;i<PROV_COUNT;++i) { auth_logout((Provider)i); erase((Provider)i); }
}
void auth_status_json(JsonDocument& doc) {
  StateGuard g;
  for(uint8_t i=0;i<PROV_COUNT;++i) {
    Provider p=(Provider)i; const AuthInfo& a=g_state.auth[p];
    JsonObject o=doc[key(p)].to<JsonObject>();
    o["mode"]=prov_mode_name((p==PROV_CLAUDE?config_get().claude:config_get().codex).mode);
    o["state"]=auth_state_name(a.state); o["expires"]=a.expires; o["error"]=a.error;
    o["method"]=a.method==AUTH_OAUTH?"oauth":a.method==AUTH_SETUP_TOKEN?"setup_token":a.method==AUTH_DEVICE_CODE?"device_code":"none";
    o["authorize_url"]=a.authorize_url; o["user_code"]=a.user_code; o["verification_uri"]=a.verification_uri;
    o["code_expires"]=a.code_expires;
  }
}
bool auth_credentials(Provider p,String& access,String& account) {
  StateGuard g;
  if(g_state.auth[p].state!=AUTH_S_OK) return false;
  access=s_tokens[p].access; account=s_tokens[p].account; return !access.isEmpty();
}
bool auth_refresh(Provider p,bool force) {
  String refresh; uint32_t gen;
  {
    StateGuard g; Tokens& t=s_tokens[p]; AuthInfo& a=g_state.auth[p]; uint32_t now=net_now();
    if(a.state==AUTH_S_PENDING || a.state==AUTH_S_NONE || s_blocked[p] || t.method==AUTH_SETUP_TOKEN || t.refresh.isEmpty()) return false;
    if(!force && (!now || !t.expires || t.expires>now+oauth::REFRESH_LEAD_S || (int32_t)(millis()-s_retry[p])<0)) return false;
    if(!now) return false; // expiry persistence requires a real clock
    gen=s_gen[p]; refresh=t.refresh; a.state=AUTH_S_REFRESHING; changed(p);
  }
  JsonDocument req,d; req["grant_type"]="refresh_token"; req["refresh_token"]=refresh;
  req["client_id"]=p==PROV_CODEX?oauth::CODEX_CLIENT_ID:oauth::CLAUDE_CLIENT_ID;
  wipe(refresh); // no scope: current CLI preserves the complete original grant
  int status=post_json(p==PROV_CODEX?oauth::CODEX_TOKEN:oauth::CLAUDE_TOKEN,req,d);
  return token_result(p,gen,status,d,true);
}
void auth_usage_error(Provider p,int code) {
  StateGuard g; AuthInfo& a=g_state.auth[p];
  if(a.state!=AUTH_S_OK) return;
  if(code==401) { a.state=AUTH_S_ERROR; strlcpy(a.error,"login again",sizeof(a.error)); s_blocked[p]=true; changed(p); }
  if(code==403 && p==PROV_CLAUDE && a.method==AUTH_SETUP_TOKEN) {
    a.state=AUTH_S_ERROR; strlcpy(a.error,"setup-token lacks profile; use OAuth",sizeof(a.error)); s_blocked[p]=true; changed(p);
  }
}
void auth_tick(bool connected) {
  for(uint8_t i=0;i<PROV_COUNT;++i) {
    Provider p=(Provider)i; Command cmd; String input; uint32_t gen; bool device;
    {
      StateGuard g; gen=s_gen[p]; cmd=s_command[p];
      device=(p==PROV_CLAUDE?config_get().claude:config_get().codex).mode==MODE_DEVICE;
      if(connected && device && net_now()) {
        input=s_input[p]; wipe(s_input[p]); s_command[p]=CMD_NONE;
      } else cmd=CMD_NONE;
    }
    if(cmd==CMD_CODEX_START) { codex_start(gen); return; }
    if(cmd==CMD_CLAUDE_FINISH) { claude_finish(gen,input); wipe(input); return; }
    bool expired=false, poll=false; String id,code;
    {
      StateGuard g;
      Login& l=s_login[p];
      if(g_state.auth[p].state==AUTH_S_PENDING && l.deadline) {
        expired=(int32_t)(millis()-l.deadline)>=0;
        poll=p==PROV_CODEX && !l.device_id.isEmpty() && (int32_t)(millis()-l.next_poll)>=0;
        if(poll) { id=l.device_id; code=g_state.auth[p].user_code; }
      }
    }
    if(expired) { fail(p,gen,"login code expired",true); return; }
    if(connected && device && net_now() && poll) { codex_poll(gen,id,code); return; }
    if(connected && device && auth_refresh(p)) return;
  }
}
