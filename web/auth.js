/* Device-managed sessions. Secrets are submitted once and never stored by the browser. */
'use strict';
let AUTH = {}, authLoading = false;
function authLabels() {
  Object.assign(L, {
    m_device: ['Thiết bị tự đăng nhập (khuyên dùng)', 'Device login (recommended)'],
    m_push: ['Bridge trên PC', 'PC bridge'], m_direct: ['Dán token', 'Paste token'],
    mode_device: ['Phiên đăng nhập trên thiết bị', 'Device session'],
    login_none: ['Chưa đăng nhập', 'Not logged in'], login_pending: ['Đang chờ đăng nhập…', 'Waiting for login…'],
    login_ok: ['Đã đăng nhập', 'Logged in'], login_refreshing: ['Đang làm mới phiên…', 'Refreshing session…'],
    login_expiry: ['Hết hạn lúc {0}', 'Expires {0}'], login_required: ['Cần đăng nhập', 'Login required'],
    login_unavailable: ['Không đọc được trạng thái đăng nhập. Đang thử lại…', 'Cannot read login status. Retrying…'],
    login_note: ['Sử dụng endpoint không chính thức. Thiết bị giữ phiên riêng, độc lập với CLI trên PC; PC không bị đăng xuất.', 'Uses unofficial endpoints. The device holds its own session, separate from the PC CLIs; your PC stays logged in.'],
    login_codex: ['Đăng nhập bằng mã thiết bị', 'Sign in with a device code'],
    login_open_codex: ['Mở trang đăng nhập OpenAI ↗', 'Open OpenAI sign-in ↗'],
    login_open_claude: ['Mở trang đăng nhập Claude ↗', 'Open Claude sign-in ↗'],
    login_scan: ['Quét mã để mở trang đăng nhập', 'Scan to open the sign-in page'],
    login_code: ['Mã thiết bị', 'Device code'], login_count: ['Mã còn hiệu lực {0}', 'Code expires in {0}'],
    login_expired: ['Mã đã hết hạn. Hãy đăng nhập lại.', 'Code expired. Start sign-in again.'],
    login_oauth: ['OAuth (khuyên dùng)', 'OAuth (recommended)'], login_token: ['Token dài hạn · thử nghiệm', 'Long-lived token · may not work'],
    login_begin: ['Bắt đầu đăng nhập Claude', 'Start Claude sign-in'],
    login_step1: ['Mở trang và đăng nhập tài khoản Claude.', 'Open the page and sign in to Claude.'],
    login_step2: ['Anthropic hiển thị một mã xác nhận.', 'Anthropic displays an authorization code.'],
    login_step3: ['Dán toàn bộ mã vào ô dưới đây rồi xác nhận.', 'Paste the entire code below and confirm.'],
    login_code_label: ['Mã xác nhận từ Anthropic', 'Authorization code from Anthropic'],
    login_confirm: ['Xác nhận', 'Confirm'], login_use_token: ['Lưu token & đăng nhập', 'Save token & sign in'],
    login_token_help: ['Thử nghiệm: token thường thiếu quyền user:profile nên có thể không đọc được giới hạn sử dụng. Nên dùng OAuth. Chạy claude setup-token trên PC có Claude Code rồi dán token bên dưới; hiệu lực khoảng 1 năm và không tự làm mới.', 'Experimental: setup tokens commonly lack user:profile and may not read usage limits. OAuth is recommended. Run claude setup-token on a PC with Claude Code and paste the token below; valid for about one year, without refresh.'],
    login_logout: ['Đăng xuất', 'Sign out'], login_logout_q: ['Xóa phiên đăng nhập {0} trên thiết bị?', 'Remove the device’s {0} session?'],
    br_optional: ['Bridge là tùy chọn khi dùng chế độ thiết bị tự đăng nhập.', 'The bridge is optional when using device login.'],
    br_device: ['Thiết bị tự đăng nhập — không cần bridge', 'Device session — no bridge required'],
    direct_claude: ['Token dán thủ công hết hạn sau vài giờ và không tự làm mới. Có thể dùng chế độ thiết bị tự đăng nhập để giữ phiên riêng.', 'Pasted tokens expire within hours and are not refreshed. Device login can maintain a separate session.'],
    direct_codex: ['Token dán thủ công sẽ hết hạn; chatgpt.com cũng có thể chặn thiết bị. Có thể dùng chế độ thiết bị tự đăng nhập.', 'Pasted tokens expire; chatgpt.com may also block the device. Device login is available.']
  });
}
function authPanel(k) {
  const btn = (action,key,cls='') => `<button type="button" class="btn ${cls}" data-auth="${k}/${action}" data-i="${key}"></button>`;
  const link = key => `<a class="btn pri auth-link" target="_blank" rel="noopener noreferrer" data-i="${key}" hidden></a>`;
  return `<div class="device-only auth-panel" hidden><div class="auth-status" role="status" aria-live="polite"><span class="pill auth-badge"></span><small class="auth-expiry"></small></div><p class="auth-error" role="alert" hidden></p>` +
    (k === 'codex' ? `${btn('start','login_codex','pri')}<div class="device-code" hidden><span data-i="login_code" class="muted"></span><div class="code-row"><strong class="user-code"></strong>${btn('copy','copy')}</div>${link('login_open_codex')}<div class="auth-qr"></div><small data-i="login_scan" class="muted"></small><p class="code-countdown"></p></div>` :
      `<div class="seg auth-tabs" role="tablist" aria-label="Claude login"><label><input type="radio" name="claudeAuthMethod" value="oauth" checked role="tab"><span data-i="login_oauth"></span></label><label><input type="radio" name="claudeAuthMethod" value="setup_token" role="tab"><span data-i="login_token"></span></label></div><div class="oauth-method">${btn('start','login_begin','pri')}<div class="oauth-steps" hidden>${link('login_open_claude')}<ol class="steps"><li data-i="login_step1"></li><li data-i="login_step2"></li><li data-i="login_step3"></li></ol><label class="f"><span data-i="login_code_label"></span><input class="oauth-code" autocomplete="off" spellcheck="false" placeholder="code#state"></label>${btn('finish','login_confirm','pri')}</div></div><div class="token-method" hidden><p class="hint" data-i="login_token_help"></p><code class="kbd">claude setup-token</code><label class="f"><span data-i="login_token"></span><input type="password" class="setup-token" autocomplete="new-password" spellcheck="false" placeholder="sk-ant-oat01-…"></label>${btn('token','login_use_token','pri')}</div>`) +
    `${btn('logout','login_logout','danger')}<p class="hint" data-i="login_note"></p></div>`;
}
function authUrl(value) {
  try { const u = new URL(value); return u.protocol === 'https:' ? u.href : ''; } catch (_) { return ''; }
}
function renderAuth() {
  Object.keys(PROV).forEach(k => {
    const el = $('#ps-' + k), a = AUTH[k] || {state:'none'}, state = a.state || 'none';
    const badge = $('.auth-badge',el), expiry = $('.auth-expiry',el), error = $('.auth-error',el);
    badge.className = 'pill auth-badge ' + (state === 'refreshing' ? 'ok refreshing' : state === 'ok' ? 'ok' : state === 'error' ? 'err' : state === 'pending' ? 'stale' : '');
    badge.textContent = t(state === 'error' ? 'st_err' : state === 'refreshing' ? 'login_ok' : 'login_' + state);
    badge.title = state === 'refreshing' ? t('login_refreshing') : '';
    expiry.textContent = a.expires ? t('login_expiry',new Date(a.expires*1000).toLocaleString(loc())) : '';
    error.hidden = !a.error; error.textContent = a.error || '';
    $(`[data-auth="${k}/logout"]`,el).hidden = state === 'none';
    $(`[data-auth="${k}/start"]`,el).hidden = state === 'ok' || state === 'refreshing' || state === 'pending';
    $(`[data-auth="${k}/start"]`,el).disabled = state === 'pending';
    const url = authUrl(k === 'codex' ? a.verification_uri : a.authorize_url), link = $('.auth-link',el);
    link.hidden = !url; if (url) link.href = url; else link.removeAttribute('href');
    if (k === 'codex') {
      $('.device-code',el).hidden = state !== 'pending' || !a.user_code;
      $('.user-code',el).textContent = a.user_code || '';
      const qr = $('.auth-qr',el);
      if (qr.dataset.url !== url) {
        qr.dataset.url = url;
        try { qr.innerHTML = url ? qrSvg(url,t('login_scan')) : ''; } catch (_) { qr.innerHTML = ''; }
      }
      if (qr.firstChild) qr.firstChild.setAttribute('aria-label',t('login_scan'));
    } else {
      $('.oauth-steps',el).hidden = state !== 'pending' || a.method !== 'oauth';
    }
  });
  tickAuth();
}
function tickAuth() {
  const a = AUTH.codex || {}, el = $('#ps-codex .code-countdown');
  if (el) el.textContent = a.code_expires ? a.code_expires > now() ? t('login_count',fmtDur(a.code_expires-now())) : t('login_expired') : '';
}
async function loadAuth() {
  if (authLoading || !loggedIn) return;
  authLoading = true;
  try {
    const next = await get('/api/auth/status');
    AUTH = next; renderAuth();
    Object.keys(PROV).forEach(k => { if (S && S[k] && S[k].mode === 'device' && next[k]) { S[k].auth = next[k].state === 'refreshing' ? 'ok' : next[k].state; renderProv(k); } });
  } catch (_) {
    if (!loggedIn) return;
    $$('.auth-error').forEach(e => { e.hidden = false; e.textContent = t('login_unavailable'); });
  } finally { authLoading = false; }
}
async function copyText(value) {
  try {
    if (navigator.clipboard && window.isSecureContext) await navigator.clipboard.writeText(value);
    else {
      const el = document.createElement('textarea'); el.value = value; el.style.cssText = 'position:fixed;opacity:0'; document.body.append(el); el.select();
      const ok = document.execCommand('copy'); el.remove(); if (!ok) throw new Error('copy');
    }
    toast(t('copied'));
  } catch (_) { toast(t('fail',t('copy')),1); }
}
async function authAction(button) {
  const [k,action] = button.dataset.auth.split('/'), panel = $('#ps-'+k);
  if (action === 'copy') return copyText((AUTH[k] || {}).user_code || '');
  if (action === 'logout' && !await modal({title:t('login_logout'),body:t('login_logout_q',PROV[k].name),ok:t('login_logout'),danger:1})) return;
  let body = {};
  if (action === 'finish') { body.code = $('.oauth-code',panel).value.trim(); if (!body.code) { $('.oauth-code',panel).focus(); return; } }
  if (action === 'token') { body.token = $('.setup-token',panel).value.trim(); if (!body.token) { $('.setup-token',panel).focus(); return; } }
  busy(button,1);
  try {
    const result = await post(`/api/auth/${k}/${action}`,body);
    if (result.ok === false) throw new Error(result.error || 'login');
    // Firmware start/token endpoints persist mode=device; preserve other unsaved settings.
    if (action === 'start' || action === 'token') {
      if (CFG) CFG[k].mode = 'device';
      $(`[data-k="${k}.mode"]`,panel).value = 'device';
      if (snap) { const saved = JSON.parse(snap); saved[k].mode = 'device'; snap = JSON.stringify(saved); }
      formChanged();
    }
    if (action === 'token') $('.setup-token',panel).value = '';
    if (action === 'finish') $('.oauth-code',panel).value = '';
    if (action === 'logout' && k === 'claude') $('.oauth-code',panel).value = '';
    if (result.authorize_url) AUTH[k] = {state:'pending',method:'oauth',authorize_url:result.authorize_url};
    await loadAuth(); await loadStatus();
  } catch (e) { toast(t('fail',e.message),1); }
  finally { busy(button,0); renderAuth(); }
}
function initAuth() {
  document.addEventListener('click',e => {
    const b = e.target.closest('[data-auth]'); if (b) authAction(b);
    const cta = e.target.closest('[data-login]'); if (cta) { go('settings'); const section = $('#ps-'+cta.dataset.login); section.scrollIntoView({block:'start'}); $('select',section).focus({preventScroll:true}); }
  });
  $$('#ps-claude [name="claudeAuthMethod"]').forEach(el => el.addEventListener('change',() => {
    const token = el.value === 'setup_token'; $('#ps-claude .oauth-method').hidden = token; $('#ps-claude .token-method').hidden = !token;
  }));
  $$('#ps-claude .oauth-code, #ps-claude .setup-token').forEach(el => el.addEventListener('keydown',e => {
    if (e.key === 'Enter') { e.preventDefault(); $(`[data-auth="claude/${el.classList.contains('oauth-code') ? 'finish' : 'token'}"]`).click(); }
  }));
  setInterval(() => { if (!document.hidden && (Object.values(AUTH).some(a=>a.state === 'pending' || a.state === 'refreshing') || $('#tab-settings').classList.contains('on') || Object.keys(PROV).some(k=>S && S[k]?.mode === 'device'))) loadAuth(); },2000);
}
