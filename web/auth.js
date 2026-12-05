/* Device-managed sessions. Secrets are submitted once and never stored by the browser. */
'use strict';
let AUTH = {accounts:{},login:{}}, authLoading = false, loginAccount = null, loginReturn = null;
function authLabels() {
  Object.assign(L, {
    accounts: ['Tài khoản', 'Accounts'], add_account: ['Thêm tài khoản', 'Add account'],
    account_label: ['Nhãn (ASCII, tối đa 16 ký tự)', 'Label (ASCII, max 16 characters)'], provider: ['Nhà cung cấp', 'Provider'],
    new_account: ['Mới', 'New'], no_accounts: ['Chưa có tài khoản. Thêm trong Cài đặt.', 'No accounts. Add one in Settings.'],
    move_up: ['Lên', 'Up'], move_down: ['Xuống', 'Down'], delete_account: ['Xóa tài khoản', 'Delete account'],
    delete_account_q: ['Xóa tài khoản {0} khi lưu cài đặt?', 'Delete account {0} when settings are saved?'],
    save_account: ['Lưu tài khoản trước khi đăng nhập.', 'Save the account before logging in.'],
    bad_label: ['Nhãn chỉ dùng ASCII in được, tối đa 16 ký tự.', 'Use up to 16 printable ASCII characters for the label.'],
    acc_slide: ['Luân phiên tài khoản trên tổng quan', 'Slide accounts on overview'],
    acc_slide_sec: ['Thời gian mỗi cặp tài khoản (giây)', 'Seconds per account pair'],
    credential_path: ['DUONG_DAN', 'PATH'], close: ['Đóng', 'Close'],
    login_conflict: ['Một tài khoản khác đang đăng nhập (another login is in progress). Hủy phiên đang chờ để bắt đầu lại.', 'Another login is in progress. Cancel the pending login to start again.'],
    cancel_login: ['Hủy đăng nhập đang chờ', 'Cancel pending login'],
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
function authPanel(k,provider) {
  const btn = (action,key,cls='') => `<button type="button" class="btn ${cls}" data-auth="${k}/${action}" data-i="${key}"></button>`;
  const link = key => `<a class="btn pri auth-link" target="_blank" rel="noopener noreferrer" data-i="${key}" hidden></a>`;
  return `<div class="auth-panel"><div class="auth-status" role="status" aria-live="polite"><span class="pill auth-badge"></span><small class="auth-expiry"></small></div><p class="auth-error" role="alert" hidden></p>` +
    (provider === 'codex' ? `${btn('start','login_codex','pri')}<div class="device-code" hidden><span data-i="login_code" class="muted"></span><div class="code-row"><strong class="user-code"></strong>${btn('copy','copy')}</div>${link('login_open_codex')}<div class="auth-qr"></div><small data-i="login_scan" class="muted"></small><p class="code-countdown"></p></div>` :
      `<div class="seg auth-tabs" role="tablist" data-ia="login_t"><label><input type="radio" name="accountAuthMethod" value="oauth" checked role="tab"><span data-i="login_oauth"></span></label><label><input type="radio" name="accountAuthMethod" value="setup_token" role="tab"><span data-i="login_token"></span></label></div><div class="oauth-method">${btn('start','login_begin','pri')}<div class="oauth-steps" hidden>${link('login_open_claude')}<ol class="steps"><li data-i="login_step1"></li><li data-i="login_step2"></li><li data-i="login_step3"></li></ol><label class="f"><span data-i="login_code_label"></span><input class="oauth-code" autocomplete="off" spellcheck="false" placeholder="code#state"></label>${btn('finish','login_confirm','pri')}</div></div><div class="token-method" hidden><p class="hint" data-i="login_token_help"></p><code class="kbd">claude setup-token</code><label class="f"><span data-i="login_token"></span><input type="password" class="setup-token" autocomplete="new-password" spellcheck="false" placeholder="sk-ant-oat01-…"></label>${btn('token','login_use_token','pri')}</div>`) +
    `${btn('logout','login_logout','danger')}<p class="hint" data-i="login_note"></p></div>`;
}
function authUrl(value) {
  try { const u = new URL(value); return u.protocol === 'https:' ? u.href : ''; } catch (_) { return ''; }
}
function renderAuth() {
  const el = $('#accountLoginPanel'), d = accountById(loginAccount);
  $('#cancelLogin').hidden = !AUTH.login?.account;
  if (!d || !el.firstChild) return;
  $('#accountLoginTitle').textContent = `${d.label || PROV[d.provider].name} · ${t('login_t')}`;
  const a = AUTH.accounts?.[d.id] || {state:'none'}, state = a.state || 'none';
  const badge = $('.auth-badge',el), expiry = $('.auth-expiry',el), error = $('.auth-error',el);
  badge.className = 'pill auth-badge ' + (state === 'ok' || state === 'refreshing' ? 'ok' : state === 'error' ? 'err' : 'stale');
  badge.textContent = t(state === 'error' ? 'st_err' : 'login_' + state);
  expiry.textContent = a.expires ? t('login_expiry',new Date(a.expires*1000).toLocaleString(loc())) : '';
  error.hidden = !a.error; error.textContent = a.error || '';
  $('[data-auth$="/logout"]',el).hidden = state === 'none';
  $('[data-auth$="/start"]',el).hidden = state === 'pending';
  const pending = AUTH.login?.account === d.id ? AUTH.login : {};
  const url = authUrl(d.provider === 'codex' ? pending.verification_uri : pending.authorize_url), link = $('.auth-link',el);
  link.hidden = !url; if (url) link.href = url; else link.removeAttribute('href');
  if (d.provider === 'codex') {
    $('.device-code',el).hidden = state !== 'pending' || !pending.user_code;
    $('.user-code',el).textContent = pending.user_code || '';
    const qr = $('.auth-qr',el);
    if (qr.dataset.url !== url) {
      qr.dataset.url = url;
      try { qr.innerHTML = url ? qrSvg(url,t('login_scan')) : ''; } catch (_) { qr.innerHTML = ''; }
    }
  } else $('.oauth-steps',el).hidden = state !== 'pending' || a.method !== 'oauth';
  tickAuth();
}
function tickAuth() {
  const a = AUTH.login || {}, el = $('#accountLoginPanel .code-countdown');
  if (el) el.textContent = a.account === loginAccount && a.code_expires ? a.code_expires > now() ? t('login_count',fmtDur(a.code_expires-now())) : t('login_expired') : '';
}
async function loadAuth() {
  if (authLoading || !loggedIn) return;
  authLoading = true;
  try {
    AUTH = await get('/api/auth/status'); renderAuth();
    accounts().forEach(d => {
      const a = AUTH.accounts?.[d.id];
      if (d.mode === 'device' && a) { d.auth = a.state; renderProv(d.id); }
    });
  } catch (_) {
    if (loggedIn) $$('.auth-error').forEach(e => { e.hidden = false; e.textContent = t('login_unavailable'); });
  } finally { authLoading = false; }
}
async function openLogin(id,trigger) {
  if (!loggedIn) { go('settings'); return; }
  const d = accountById(id);
  if (!d) return;
  loginAccount = id; loginReturn = trigger;
  $('#accountLoginPanel').innerHTML = authPanel(id,d.provider);
  translate($('#accountLoginPanel'));
  $('#loginConflict').hidden = true;
  $('#accountLogin').hidden = false;
  renderAuth(); $('#closeLogin').focus();
  await loadAuth();
}
function closeLogin() {
  $('#accountLogin').hidden = true;
  $('#accountLoginPanel').replaceChildren();
  loginAccount = null;
  if (loginReturn?.isConnected) loginReturn.focus();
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
async function authAction(button, target = button.dataset.auth) {
  const [id,action] = target.split('/'), d = accountById(id), panel = $('#accountLoginPanel');
  if (!d) return;
  if (action === 'copy') return copyText(AUTH.login?.account === id ? AUTH.login.user_code || '' : '');
  if (action === 'logout' && !await modal({title:t('login_logout'),body:t('login_logout_q',d.label || PROV[d.provider].name),ok:t('login_logout'),danger:1})) return;
  let body = {}, input;
  if (action === 'finish' || action === 'token') {
    input = $(action === 'finish' ? '.oauth-code' : '.setup-token',panel);
    body[action === 'finish' ? 'code' : 'token'] = input.value.trim();
    if (!input.value.trim()) { input.focus(); return; }
  }
  busy(button,1);
  try {
    const result = await post(`/api/auth/${action}?account=${encodeURIComponent(id)}`,body);
    if (result.ok === false) throw new Error(result.error || 'login');
    if (action === 'start' || action === 'token') {
      // The API persists device mode; update only this saved field and preserve form edits.
      const cfg = CFG?.accounts.find(a=>a.id === id); if (cfg) cfg.mode = 'device';
      const i = draftAccounts.findIndex(a=>a.id === id);
      const select = $(`[data-k="accounts.${i}.mode"]`); if (select) select.value = 'device';
      if (snap) { const saved = JSON.parse(snap); const a = saved.accounts.find(a=>a.id === id); if (a) a.mode = 'device'; snap = JSON.stringify(saved); }
      formChanged();
    }
    if (input) input.value = '';
    $('#loginConflict').hidden = true;
    await loadAuth(); await loadStatus();
  } catch (e) {
    if (e.status === 409) { await loadAuth(); $('#loginConflict').hidden = false; $('#cancelLogin').hidden = false; }
    else toast(t('fail',e.message),1);
  } finally { busy(button,0); renderAuth(); }
}
function initAuth() {
  document.addEventListener('click',e => {
    const b = e.target.closest('[data-auth]'); if (b) authAction(b);
    const cta = e.target.closest('[data-login]'); if (cta) openLogin(cta.dataset.login,cta);
  });
  // Logout uses the same request/confirmation handler as the modal buttons.
  $('#provSet').addEventListener('click',e => {
    const b = e.target.closest('[data-signout]');
    if (b) authAction(b,b.dataset.signout+'/logout');
  });
  $('#accountLoginPanel').addEventListener('change',e => {
    if (e.target.name !== 'accountAuthMethod') return;
    const token = e.target.value === 'setup_token';
    $('#accountLoginPanel .oauth-method').hidden = token; $('#accountLoginPanel .token-method').hidden = !token;
  });
  $('#accountLoginPanel').addEventListener('keydown',e => {
    if (e.key === 'Enter' && e.target.matches('.oauth-code,.setup-token')) {
      e.preventDefault(); $(`[data-auth$="/${e.target.matches('.oauth-code') ? 'finish' : 'token'}"]`,$('#accountLoginPanel')).click();
    }
  });
  $('#closeLogin').onclick = closeLogin;
  $('#accountLogin').onclick = e => { if (e.target === $('#accountLogin')) closeLogin(); };
  document.addEventListener('keydown',e => {
    if ($('#accountLogin').hidden || !$('#modal').hidden) return;
    if (e.key === 'Escape') closeLogin();
    if (e.key === 'Tab') {
      const buttons = $$('button:not(:disabled),input,a[href]',$('#accountLogin')).filter(el=>el.getClientRects().length);
      const first = buttons[0], last = buttons[buttons.length-1];
      if (e.shiftKey && document.activeElement === first) { e.preventDefault(); last.focus(); }
      else if (!e.shiftKey && document.activeElement === last) { e.preventDefault(); first.focus(); }
    }
  });
  $('#cancelLogin').onclick = async () => {
    try { await post('/api/auth/cancel'); $('#loginConflict').hidden = true; await loadAuth(); await loadStatus(); }
    catch (e) { toast(t('fail',e.message),1); }
  };
  let authTick = 0;   // 2 s while a login is pending, otherwise 10 s (each poll costs device heap)
  setInterval(() => { if (!document.hidden && loggedIn && (loginAccount || (++authTick % 5 === 0 && accounts().some(a=>a.mode === 'device')))) loadAuth(); },2000);
}
