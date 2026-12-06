/* AIQ Dash WebUI — plain JS, no dependencies. Talks to the device REST API (docs/CONTRACT.md §7/§8). */
'use strict';
const $ = (s, r = document) => r.querySelector(s), $$ = (s, r = document) => [...r.querySelectorAll(s)];
const LS = {
  get(k, d) { try { const v = localStorage.getItem(k); return v === null ? d : v; } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem(k, v); } catch (e) {} }
};
const MASK = '********';
const PROV = {
  claude: { name: 'Claude', c: '#D97757', c2: '#F4B8A1', ico: '<svg viewBox="0 0 24 24"><path d="M12 3v18M3 12h18M5.6 5.6l12.8 12.8M18.4 5.6 5.6 18.4"/></svg>' },
  codex: { name: 'Codex', c: '#10A37F', c2: '#86E5C8', ico: '<svg viewBox="0 0 24 24"><rect x="3" y="4" width="18" height="16" rx="3"/><path d="m7 9 3 3-3 3M12 15h5"/></svg>' }
};
const IC = {
  clock: '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/></svg>',
  drop: '<svg viewBox="0 0 24 24"><path d="M12 3s6 6.5 6 11a6 6 0 0 1-12 0c0-4.5 6-11 6-11z"/></svg>',
  therm: '<svg viewBox="0 0 24 24"><path d="M14 14.8V5a2 2 0 0 0-4 0v9.8a4 4 0 1 0 4 0z"/></svg>',
  wind: '<svg viewBox="0 0 24 24"><path d="M3 8h10a3 3 0 1 0-3-3M3 12h15a3 3 0 1 1-3 3M3 16h7"/></svg>',
  uv: '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M2 12h2M20 12h2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/></svg>',
  gauge: '<svg viewBox="0 0 24 24"><path d="M4 17a8 8 0 0 1 16 0"/><path d="M12 17l4-5"/></svg>',
  sun: '<svg viewBox="0 0 24 24"><path d="M4 18h16M7 18a5 5 0 0 1 10 0M12 6v3M5 10l2 2M19 10l-2 2"/></svg>',
  moon: '<svg viewBox="0 0 24 24"><path d="M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"/></svg>',
  sunny: '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M2 12h2M20 12h2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/></svg>',
  lock: '<svg class="lock" viewBox="0 0 24 24"><rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V8a4 4 0 0 1 8 0v3"/></svg>',
  pin: '<svg viewBox="0 0 24 24"><path d="M12 21s-7-6.2-7-11.5a7 7 0 0 1 14 0C19 14.8 12 21 12 21z"/><circle cx="12" cy="9.5" r="2.5"/></svg>'
};

/* ---------------- i18n ---------------- */
const L = {
  tab_dash: ['Tổng quan', 'Dashboard'], tab_set: ['Cài đặt', 'Settings'], tab_bridge: ['Bridge', 'Bridge'], tab_sys: ['Hệ thống', 'System'],
  w5h: ['5 giờ', '5 hours'], w7d: ['7 ngày', '7 days'],
  resets_in: ['Reset sau {0}', 'Resets in {0}'], resetting: ['Đang reset…', 'Resetting…'], reset_unknown: ['Chưa rõ giờ reset', 'Reset time unknown'],
  updated: ['Cập nhật {0}', 'Updated {0}'], ago: ['{0} trước', '{0} ago'], just_now: ['vừa xong', 'just now'], never: ['Chưa có dữ liệu', 'No data yet'],
  st_ok: ['Hoạt động', 'Live'], st_err: ['Lỗi', 'Error'], st_off: ['Đã tắt', 'Disabled'], st_wait: ['Chờ dữ liệu', 'Waiting'], st_stale: ['Dữ liệu cũ', 'Stale'],
  mode_push: ['Push từ PC (bridge)', 'Pushed from PC (bridge)'], mode_direct: ['Thiết bị tự lấy (direct)', 'Device polling (direct)'],
  tok30: ['Token 30 ngày', 'Tokens, 30 days'], tok_day: ['Ngày {0}', 'Day {0}'], tok_30: ['30 ngày', '30 days'], tok_all: ['Tổng cộng', 'All time'], tok_streak: ['Chuỗi ngày', 'Streak'],
  tok_none: ['Chưa có dữ liệu token', 'No token data yet'], sub_t: ['Gói cước', 'Subscription'], sub_plan: ['Gói', 'Plan'], sub_status: ['Trạng thái', 'Status'], sub_active: ['Đang hoạt động', 'Active'],
  sub_since: ['Đăng ký từ', 'Since'], sub_billing: ['Thanh toán', 'Billing'], sub_extra: ['Dùng thêm', 'Extra usage'], on: ['Bật', 'On'], off: ['Tắt', 'Off'],
  sub_src: ['7 ngày theo nguồn', '7-day usage by source'], sub_none: ['Chưa có dữ liệu gói cước', 'No subscription data yet'],
  no_hist: ['Chưa có dữ liệu', 'No data yet'], extra: ['Giới hạn khác', 'Other limits'],
  next24: ['24 giờ tới', 'Next 24 hours'], forecast5: ['Dự báo 5 ngày', '5-day forecast'], temp: ['Nhiệt độ', 'Temperature'], pop: ['Khả năng mưa', 'Rain chance'],
  today: ['Hôm nay', 'Today'], feels: ['Cảm giác', 'Feels like'], hum: ['Độ ẩm', 'Humidity'], wind: ['Gió', 'Wind'], uv: ['Chỉ số UV', 'UV index'],
  pressure: ['Áp suất', 'Pressure'], sun: ['Mọc / Lặn', 'Rise / Set'], hl: ['Cao {0} · Thấp {1}', 'H {0} · L {1}'], wx_wait: ['Đang chờ dữ liệu thời tiết…', 'Waiting for weather data…'],
  online: ['Trực tuyến · {0}', 'Online · {0}'], offline: ['Mất kết nối thiết bị', 'Device unreachable'],
  ap_banner: ['Thiết bị đang ở chế độ cài đặt (điểm phát WiFi). Vào Cài đặt → WiFi để kết nối mạng nhà bạn.', 'Device is in setup mode (access point). Open Settings → WiFi to join your network.'],
  sec_dev: ['Thiết bị', 'Device'], dev_name: ['Tên thiết bị', 'Device name'], api_key: ['Khóa API cho bridge', 'Bridge API key'],
  api_key_h: ['Bảo vệ POST /api/push. Để trống = không cần khóa.', 'Protects POST /api/push. Empty = no key required.'],
  ssid: ['Tên mạng (SSID)', 'Network name (SSID)'], pass: ['Mật khẩu', 'Password'], scan: ['Quét', 'Scan'], scanning: ['Đang quét…', 'Scanning…'], no_nets: ['Không tìm thấy mạng nào', 'No networks found'],
  mask_h: ['"********" = giữ giá trị đã lưu. Xóa trống để gỡ bỏ.', '"********" = keep the saved value. Clear to remove it.'],
  sec_time: ['Thời gian & đơn vị', 'Time & units'], tz: ['Múi giờ', 'Time zone'], tz_custom: ['Tùy chỉnh (POSIX)…', 'Custom (POSIX)…'], posix: ['Chuỗi TZ POSIX', 'POSIX TZ string'],
  posix_h: ['Ví dụ: ICT-7, CET-1CEST,M3.5.0,M10.5.0/3', 'e.g. ICT-7, CET-1CEST,M3.5.0,M10.5.0/3'], units: ['Đơn vị', 'Units'], metric: ['Hệ mét (°C, km/h)', 'Metric (°C, km/h)'], imperial: ['Hệ Anh (°F, mph)', 'Imperial (°F, mph)'],
  sec_loc: ['Vị trí thời tiết', 'Weather location'], loc_search: ['Tìm thành phố', 'Search city'], loc_ph: ['VD: Hà Nội, Đà Nẵng…', 'e.g. Hanoi, London…'], search: ['Tìm', 'Search'],
  city: ['Tên hiển thị', 'Display name'], lat: ['Vĩ độ', 'Latitude'], lon: ['Kinh độ', 'Longitude'], wx_int: ['Chu kỳ cập nhật thời tiết (phút)', 'Weather refresh (minutes)'],
  geo_fail: ['Không tra cứu được (đang offline?). Hãy nhập vĩ độ/kinh độ thủ công.', 'Lookup failed (offline?). Enter latitude/longitude manually.'], geo_none: ['Không có kết quả', 'No results'],
  enabled: ['Bật theo dõi', 'Enable tracking'], mode: ['Chế độ lấy dữ liệu', 'Data source'], m_push: ['Push (bridge PC)', 'Push (PC bridge)'], m_direct: ['Direct (token)', 'Direct (token)'],
  push_h: ['Script bridge trên máy tính gửi dữ liệu về thiết bị — không cần token ở đây. Xem tab Bridge.', 'The PC bridge script sends data to the device — no token needed here. See the Bridge tab.'],
  direct_claude: ['Token OAuth (sk-ant-oat01-…) hết hạn sau vài giờ và thiết bị KHÔNG tự làm mới. Nên dùng chế độ Push.', 'OAuth tokens (sk-ant-oat01-…) expire within hours and the device does NOT refresh them. Push mode is recommended.'],
  direct_codex: ['chatgpt.com có thể chặn thiết bị (Cloudflare) và token sẽ hết hạn. Nên dùng chế độ Push.', 'chatgpt.com may block the device (Cloudflare) and tokens expire. Push mode is recommended.'],
  token: ['Access token', 'Access token'], account_id: ['ChatGPT Account ID', 'ChatGPT account ID'], interval: ['Chu kỳ lấy dữ liệu (phút)', 'Poll interval (minutes)'],
  sec_disp: ['Màn hình', 'Display'], brightness: ['Độ sáng', 'Brightness'], auto_dim: ['Tự giảm sáng ban đêm', 'Auto-dim at night'], night_b: ['Độ sáng ban đêm', 'Night brightness'],
  night_from: ['Từ', 'From'], night_to: ['Đến', 'To'], rotate: ['Tự động chuyển màn hình', 'Auto-rotate screens'], rotate_sec: ['Thời gian mỗi màn hình (giây)', 'Seconds per screen'],
  flip: ['Lật màn hình 180°', 'Flip screen 180°'], tft_lang: ['Ngôn ngữ màn hình LCD', 'LCD language'], tft_theme: ['Giao diện màn hình', 'Screen theme'], dark: ['Tối', 'Dark'], light: ['Sáng', 'Light'], theme_auto: ['Tự động (sáng ban ngày)', 'Auto (light by day)'],
  sec_alert: ['Cảnh báo', 'Alerts'], warn: ['Ngưỡng cảnh báo', 'Warning at'], crit: ['Ngưỡng nguy hiểm', 'Critical at'], led: ['Báo bằng đèn LED RGB', 'RGB LED alerts'],
  save: ['Lưu cài đặt', 'Save settings'], revert: ['Hoàn tác', 'Revert'], unsaved: ['Có thay đổi chưa lưu', 'Unsaved changes'], saved: ['Đã lưu cài đặt ✓', 'Settings saved ✓'],
  save_fail: ['Lưu thất bại: {0}', 'Save failed: {0}'], cfg_fail: ['Không tải được cấu hình', 'Could not load configuration'],
  reboot_q_t: ['Cần khởi động lại', 'Reboot required'], reboot_q: ['Cài đặt WiFi đã thay đổi. Khởi động lại thiết bị ngay để áp dụng?', 'WiFi settings changed. Reboot the device now to apply them?'],
  reboot_now: ['Khởi động lại', 'Reboot now'], later: ['Để sau', 'Later'], cancel: ['Hủy', 'Cancel'], ok: ['OK', 'OK'],
  auth_t: ['Cần khóa API', 'API key required'], auth_b: ['Thiết bị đang đặt khóa API. Nhập khóa để tạo mật khẩu đăng nhập.', 'The device has an API key. Enter it to create the login password.'],
  bad_thr: ['Ngưỡng nguy hiểm phải lớn hơn ngưỡng cảnh báo', 'Critical must be greater than warning'], bad_ll: ['Vĩ độ/kinh độ không hợp lệ', 'Invalid latitude/longitude'], bad_name: ['Tên thiết bị không được trống', 'Device name is required'],
  br_title: ['Chế độ Push qua bridge trên máy tính', 'Push mode via the PC bridge'],
  br_p1: ['aiq-bridge chạy trên Windows, macOS và Linux, đọc thông tin đăng nhập cục bộ của Claude Code (~/.claude/.credentials.json) và Codex CLI (~/.codex/auth.json), gọi API giới hạn sử dụng rồi gửi kết quả về thiết bị. Token không rời khỏi máy tính và không bị làm mới; Claude Code / Codex vẫn đăng nhập.', 'aiq-bridge runs on Windows, macOS and Linux. It reads the local Claude Code (~/.claude/.credentials.json) and Codex CLI (~/.codex/auth.json) credentials, calls the usage-limit APIs and posts the results to the device. Tokens never leave your computer and are never refreshed; Claude Code / Codex stay logged in.'],
  br_how: ['Cách chạy', 'How to run'], br_s1: ['Chạy cargo build --release trong bridge/rust trên máy đang dùng Claude Code / Codex CLI.', 'Run cargo build --release in bridge/rust on the computer that runs Claude Code / Codex CLI.'],
  br_s2: ['Ghi device (và api_key) vào config.toml trong %APPDATA%/aiq-bridge (Windows), ~/Library/Application Support/aiq-bridge (macOS) hoặc ~/.config/aiq-bridge (Linux), rồi chạy lệnh bên dưới. Windows/macOS có biểu tượng khay/thanh menu với “Run at login”; Linux chạy nền bằng aiq-bridge --install-service.', 'Put device (and api_key) in config.toml under %APPDATA%/aiq-bridge (Windows), ~/Library/Application Support/aiq-bridge (macOS) or ~/.config/aiq-bridge (Linux), then run the command below. Windows/macOS have a tray/menu-bar icon with “Run at login”; Linux runs headless with aiq-bridge --install-service.'],
  br_s3: ['Kiểm tra “Lần push gần nhất” bên cạnh cập nhật sau vài giây.', 'Check that “Last push” updates within a few seconds.'],
  br_url: ['Địa chỉ thiết bị', 'Device address'], br_cmd: ['Lệnh chạy', 'Command'], copy: ['Sao chép', 'Copy'], copied: ['Đã sao chép', 'Copied'],
  br_key: ['Tham số --api-key chỉ cần khi bạn đã đặt khóa API.', '--api-key is only needed when an API key is set.'], br_last: ['Lần push gần nhất', 'Last push'],
  br_direct: ['Đang dùng chế độ direct — không nhận push', 'Direct mode — push not used'], br_off: ['Đã tắt theo dõi', 'Tracking disabled'],
  br_note: ['Mặc định bridge gửi dữ liệu mỗi 5 phút. Token theo ngày (Codex) và gói cước (Claude) được đọc từ tài khoản nên khởi động lại không mất.', 'The bridge pushes every 5 minutes by default. Daily tokens (Codex) and the subscription (Claude) are read from the account, so a reboot loses nothing.'],
  sys_info: ['Thông tin thiết bị', 'Device information'], name: ['Tên', 'Name'], fw: ['Firmware', 'Firmware'], ip: ['Địa chỉ IP', 'IP address'], rssi: ['Sóng WiFi', 'WiFi signal'],
  uptime: ['Thời gian chạy', 'Uptime'], heap: ['RAM trống', 'Free heap'], dtime: ['Giờ thiết bị', 'Device time'], netmode: ['Chế độ mạng', 'Network mode'], sta: ['WiFi (trạm)', 'WiFi (station)'], ap: ['Điểm phát (AP)', 'Access point'],
  actions: ['Thao tác', 'Actions'], refresh: ['Làm mới dữ liệu ngay', 'Refresh data now'], reboot: ['Khởi động lại', 'Reboot'], factory: ['Khôi phục cài đặt gốc', 'Factory reset'],
  reboot_c: ['Khởi động lại thiết bị? Trang sẽ mất kết nối khoảng 10–20 giây.', 'Reboot the device? The page will lose connection for about 10–20 seconds.'],
  factory_c: ['Xóa TOÀN BỘ cài đặt (WiFi, token, vị trí…) và khởi động lại. Thiết bị sẽ phát WiFi “AIQ-Setup-…” để cài đặt lại.\nKhông thể hoàn tác! Gõ RESET để xác nhận.', 'Erase ALL settings (WiFi, tokens, location…) and reboot. The device will start the “AIQ-Setup-…” access point for setup.\nThis cannot be undone! Type RESET to confirm.'],
  refreshed: ['Đã yêu cầu làm mới dữ liệu', 'Refresh requested'], rebooting: ['Thiết bị đang khởi động lại…', 'Device is rebooting…'], factory_done: ['Đã khôi phục cài đặt gốc. Hãy kết nối WiFi AIQ-Setup-….', 'Factory reset done. Connect to the AIQ-Setup-… WiFi.'],
  fail: ['Thất bại: {0}', 'Failed: {0}'],
  lang: ['Ngôn ngữ', 'Language'],
  acct: ['Tài khoản', 'Account'], login_t: ['Đăng nhập', 'Log in'], logout: ['Đăng xuất', 'Log out'],
  login_h: ['Chỉ trang Tổng quan xem được khi chưa đăng nhập.', 'Only the dashboard is visible without logging in.'],
  setup_t: ['Tạo mật khẩu đăng nhập', 'Create a login password'],
  setup_h: ['Cần mật khẩu để cấu hình thiết bị. Nếu quên: màn hình thiết bị → System → Reset pwd.', 'A password is needed to configure the device. If forgotten: device screen → System → Reset pwd.'],
  pw: ['Mật khẩu', 'Password'], pw_cur: ['Mật khẩu hiện tại', 'Current password'], pw_new: ['Mật khẩu mới (6–64 ký tự, không dấu, không khoảng trắng)', 'New password (6–64 characters, no spaces or accents)'], pw_new2: ['Nhập lại mật khẩu mới', 'Repeat new password'],
  pw_create: ['Tạo mật khẩu', 'Create password'], pw_change: ['Đổi mật khẩu', 'Change password'], pw_saved: ['Đã lưu mật khẩu', 'Password saved'],
  pw_rule: ['Mật khẩu cần 6–64 ký tự, không dấu, không khoảng trắng', 'Password needs 6–64 characters, no spaces or accents'], pw_diff: ['Hai mật khẩu không khớp', 'Passwords do not match'], pw_need: ['Nhập mật khẩu', 'Enter the password'],
  pw_wrong: ['Sai mật khẩu', 'Wrong password'], pw_lock: ['Sai quá nhiều lần, đợi 30 giây', 'Too many attempts, wait 30 seconds'], expired: ['Phiên đã hết hạn, hãy đăng nhập lại', 'Session expired, log in again'],
  ota_t: ['Cập nhật firmware (OTA)', 'Firmware update (OTA)'], ota_file: ['File firmware.bin', 'firmware.bin file'], ota_go: ['Tải lên & cập nhật', 'Upload & update'],
  ota_h: ['Chọn .pio/build/<env>/firmware.bin đúng loại cảm ứng của mạch (cyd35r / cyd35c).', 'Pick .pio/build/<env>/firmware.bin matching your touch variant (cyd35r / cyd35c).'],
  ota_bad: ['Không phải firmware.bin hợp lệ (hoặc quá 1,9 MB)', 'Not a valid firmware.bin (or larger than 1.9 MB)'],
  ota_c: ['Nạp "{0}" vào thiết bị? Không tắt nguồn trong khi cập nhật.', 'Flash "{0}" to the device? Do not power off during the update.'],
  ota_up: ['Đang tải lên… {0}%', 'Uploading… {0}%'], ota_boot: ['Đã nạp xong, đang khởi động lại…', 'Flashed, rebooting…'], ota_lost: ['Chưa thấy thiết bị trở lại — hãy tải lại trang sau.', 'Device not back yet — reload the page later.'],
  wx0: ['Trời quang', 'Clear sky'], wx1: ['Ít mây', 'Mainly clear'], wx2: ['Mây rải rác', 'Partly cloudy'], wx3: ['Nhiều mây', 'Overcast'], wx45: ['Sương mù', 'Fog'],
  wx51: ['Mưa phùn', 'Drizzle'], wx56: ['Mưa phùn lạnh', 'Freezing drizzle'], wx61: ['Mưa', 'Rain'], wx65: ['Mưa to', 'Heavy rain'], wx66: ['Mưa băng', 'Freezing rain'],
  wx71: ['Tuyết', 'Snow'], wx80: ['Mưa rào', 'Rain showers'], wx85: ['Mưa tuyết', 'Snow showers'], wx95: ['Dông', 'Thunderstorm'], wx96: ['Dông kèm mưa đá', 'Thunderstorm, hail']
};
let lang = LS.get('aiq_lang', 'vi') === 'en' ? 'en' : 'vi';
const t = (k, ...a) => ((L[k] || [k, k])[lang === 'vi' ? 0 : 1]).replace(/\{(\d)\}/g, (_, i) => a[i]);
const loc = () => lang === 'vi' ? 'vi-VN' : 'en-GB';

/* ---------------- state ---------------- */
let S = null, CFG = null, skew = 0, snap = '', firstStatus = true;
const D = Object.create(null);
const MAX_ACC = 2;                 // MAX_ACCOUNTS in src/app_state.h
const accounts = () => S?.accounts || [];
const accountById = id => accounts().find(a => a.id === id);
const now = () => Date.now() / 1000 + skew;
const esc = s => String(s == null ? '' : s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const thr = () => { const a = (S && S.alerts) || {}; return { w: a.warn_pct || 75, c: a.crit_pct || 90 }; };
const gcol = (p, base) => { const h = thr(); return p == null || p < 0 ? base : p >= h.c ? '#EF4444' : p >= h.w ? '#F59E0B' : base; };
const imperial = () => { const u = S && S.weather && S.weather.units; return u ? u === 'imperial' : !!(CFG && CFG.units === 'imperial'); };
const sleep = ms => new Promise(r => setTimeout(r, ms));

function fmtDur(s) {
  s = Math.max(0, Math.round(s));
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60), sec = s % 60;
  if (d) return lang === 'vi' ? `${d} ngày ${h}h` : `${d}d ${h}h`;
  if (h) return `${h}h ${String(m).padStart(2, '0')}m`;
  if (m) return `${m}m ${String(sec).padStart(2, '0')}s`;
  return `${sec}s`;
}
function ago(ts) {
  if (ts < 1.7e9) return '--';   // stamped before the device clock synced
  const d = now() - ts;
  if (d < 45) return t('just_now');
  const m = Math.round(d / 60);
  if (m < 60) return t('ago', lang === 'vi' ? `${m} phút` : `${m} min`);
  return t('ago', fmtDur(d).replace(/ \d+s$/, ''));
}
const hm = ts => new Date(ts * 1000).toLocaleTimeString(loc(), { hour: '2-digit', minute: '2-digit' });
const hourLbl = ts => { const h = new Date(ts * 1000).getHours(); return lang === 'vi' ? h + 'h' : String(h).padStart(2, '0') + ':00'; };

/* ---------------- network ---------------- */
let session = LS.get('aiq_session', '');
const authHeaders = () => session ? { 'X-Session': session } : {};
async function req(path, opt = {}) {
  const ac = new AbortController(), to = setTimeout(() => ac.abort(), opt.timeout || 9000);
  try {
    const r = await fetch(path, Object.assign({ signal: ac.signal, cache: 'no-store' }, opt));
    const tx = await r.text();
    if (!r.ok) {
      let j = {}; try { j = JSON.parse(tx); } catch (_) {}
      const e = new Error(j.error || 'HTTP ' + r.status); e.status = r.status;
      if (e.message === 'login required') sessionLost();
      throw e;
    }
    return tx ? JSON.parse(tx) : {};
  } catch (e) {
    if (e.name === 'AbortError') e.message = 'timeout';
    throw e;
  } finally { clearTimeout(to); }
}
// Device requests carry the session; the headers are not CORS-safe, so never add them to other hosts.
const get = p => req(p, { headers: authHeaders() });
const post = (path, body, headers) => req(path, { method: 'POST', headers: Object.assign({ 'Content-Type': 'application/json' }, authHeaders(), headers), body: JSON.stringify(body || {}) });

/* ---------------- UI helpers ---------------- */
function toast(msg, err) {
  const el = document.createElement('div');
  el.className = 'toast' + (err ? ' err' : '');
  el.textContent = msg;
  $('#toasts').appendChild(el);
  setTimeout(() => { el.classList.add('out'); setTimeout(() => el.remove(), 350); }, err ? 5000 : 2800);
}
function modal(o) {
  return new Promise(res => {
    const m = $('#modal'), inp = $('#mInput'), ok = $('#mOk'), cn = $('#mCancel');
    $('#mTitle').textContent = o.title; $('#mBody').textContent = o.body || '';
    inp.hidden = !o.input; inp.value = '';
    if (o.input) { inp.type = o.input.type || 'text'; inp.placeholder = o.input.ph || ''; }
    ok.textContent = o.ok || t('ok'); cn.textContent = o.cancel || t('cancel');
    ok.className = 'btn ' + (o.danger ? 'danger fill' : 'pri');
    const chk = () => { ok.disabled = !!(o.input && (o.input.match ? inp.value.trim() !== o.input.match : !inp.value)); };
    inp.oninput = chk; chk();
    m.hidden = false;
    setTimeout(() => (o.input ? inp : ok).focus(), 50);
    const kd = e => { if (e.key === 'Escape') done(false); else if (e.key === 'Enter' && !ok.disabled) { e.preventDefault(); ok.click(); } };
    const done = v => { m.hidden = true; document.removeEventListener('keydown', kd); res(v); };
    document.addEventListener('keydown', kd);
    ok.onclick = () => done(o.input ? inp.value : true);
    cn.onclick = () => done(false);
    m.onclick = e => { if (e.target === m) done(false); };
  });
}
function busy(btn, on) {
  if (on) { btn._h = btn.innerHTML; btn.disabled = true; btn.innerHTML = '<i class="spin"></i>' + (btn.querySelector('span') ? btn.querySelector('span').outerHTML : ''); }
  else if (btn._h != null) { btn.disabled = false; btn.innerHTML = btn._h; btn._h = null; }
}
function animNum(el, to, dec) {
  const from = el._v == null ? 0 : el._v; el._v = to;
  const t0 = performance.now(), D = 900;
  const step = ts => {
    const k = Math.min(1, (ts - t0) / D), e = 1 - Math.pow(1 - k, 3), v = from + (to - from) * e;
    el.firstChild.nodeValue = v.toFixed(dec);
    if (k < 1) requestAnimationFrame(step);
  };
  requestAnimationFrame(step);
}

/* ---------------- weather icons ---------------- */
function sunG(cx, cy, r) {
  let s = `<circle cx="${cx}" cy="${cy}" r="${r}" fill="#FBBF24"/>`, rays = '';
  for (let i = 0; i < 8; i++) {
    const a = i * Math.PI / 4, c = Math.cos(a), n = Math.sin(a);
    rays += `M${(cx + c * r * 1.4).toFixed(1)} ${(cy + n * r * 1.4).toFixed(1)}L${(cx + c * r * 1.85).toFixed(1)} ${(cy + n * r * 1.85).toFixed(1)}`;
  }
  return s + `<path d="${rays}" stroke="#FBBF24" stroke-width="${(r / 4.5).toFixed(1)}" stroke-linecap="round"/>`;
}
const moonG = (x, y, s) => `<path transform="translate(${x} ${y}) scale(${s})" d="M20 3a13 13 0 1 0 11 19A11 11 0 0 1 20 3z" fill="#E2E8F0"/>`;
const CLOUD = 'M17 50h30a11 11 0 0 0 1.5-21.9A15 15 0 0 0 19.4 31 9.5 9.5 0 0 0 17 50z';
const cloudG = (tr, cls) => `<path transform="${tr}" d="${CLOUD}" class="${cls || 'cl'}"/>`;
function wxKey(c) {
  if (c <= 3) return 'wx' + c;
  if (c <= 48) return 'wx45';
  if (c <= 55) return 'wx51';
  if (c <= 57) return 'wx56';
  if (c <= 63) return 'wx61';
  if (c <= 65) return 'wx65';
  if (c <= 67) return 'wx66';
  if (c <= 77) return 'wx71';
  if (c <= 82) return 'wx80';
  if (c <= 86) return 'wx85';
  if (c <= 95) return 'wx95';
  return 'wx96';
}
function wxIcon(c, day) {
  const k = wxKey(c), up = 'translate(0 -6)';
  const orb = (x, y, r) => day ? sunG(x, y, r) : moonG(x - r - 2, y - r - 3, r / 11);
  let s;
  if (k === 'wx0') s = day ? sunG(32, 32, 12) : moonG(14, 12, 1.4);
  else if (k === 'wx1' || k === 'wx2') s = orb(23, 22, k === 'wx1' ? 10 : 9) + cloudG(k === 'wx1' ? 'translate(14 12) scale(.75)' : 'translate(4 6)');
  else if (k === 'wx3') s = cloudG('translate(14 -4) scale(.8)', 'cl2') + cloudG('translate(-2 4)');
  else if (k === 'wx45') s = cloudG(up) + '<path d="M12 52h40M18 59h30" stroke="#94A3B8" stroke-width="3.5" stroke-linecap="round"/>';
  else if (k === 'wx71' || k === 'wx85') s = cloudG(up) + '<g fill="#E0F2FE"><circle cx="22" cy="54" r="3"/><circle cx="33" cy="58" r="3"/><circle cx="44" cy="54" r="3"/></g>';
  else if (k === 'wx95' || k === 'wx96') s = cloudG(up, 'cl2') + '<path d="M34 40l-8 13h7l-4 10 12-15h-7l4-8z" fill="#FACC15"/>';
  else {
    const heavy = k === 'wx65' || k === 'wx80', drz = k === 'wx51' || k === 'wx56';
    s = (k === 'wx80' ? orb(48, 16, 7) : '') + cloudG(up) +
      `<path d="M23 50l-3 ${drz ? 4 : 8}M33 50l-3 ${drz ? 4 : 8}M43 50l-3 ${drz ? 4 : 8}${heavy ? 'M28 57l-2 5M38 57l-2 5' : ''}" stroke="#4FC3F7" stroke-width="3" stroke-linecap="round"/>`;
  }
  return `<svg viewBox="0 0 64 64" aria-hidden="true">${s}</svg>`;
}

/* ---------------- charts (hand-written SVG) ---------------- */
let uid = 0;
function chart(el, o) {
  el._o = o;
  const W = el.clientWidth, Ht = el.clientHeight;
  if (!W || !Ht) return;
  const pts = o.pts || [];
  if (!pts.some(p => p.v.some(v => v != null))) { el.innerHTML = `<div class="empty">${o.empty || t('no_hist')}</div>`; return; }
  const P = { l: 34, r: o.padR || 12, t: 12, b: 22 }, pw = W - P.l - P.r, ph = Ht - P.t - P.b;
  const t0 = o.t0 != null ? o.t0 : pts[0].t, t1 = o.t1 != null ? o.t1 : pts[pts.length - 1].t, span = Math.max(1, t1 - t0);
  const [y0, y1] = o.y;
  const X = tt => P.l + (tt - t0) / span * pw, Y = v => P.t + (1 - (v - y0) / (y1 - y0)) * ph;
  const id = 'c' + (++uid);
  let s = `<svg width="${W}" height="${Ht}" viewBox="0 0 ${W} ${Ht}"><defs>`;
  o.series.forEach((se, i) => { if (se.area) s += `<linearGradient id="${id}g${i}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${se.c}" stop-opacity=".45"/><stop offset="1" stop-color="${se.c}" stop-opacity="0"/></linearGradient>`; });
  s += '</defs>';
  o.ticks.forEach(v => { const y = Y(v).toFixed(1); s += `<line class="gl" x1="${P.l}" x2="${W - P.r}" y1="${y}" y2="${y}"/><text class="ax" x="${P.l - 7}" y="${+y + 3.5}" text-anchor="end">${o.fy(v)}</text>`; });
  for (let h = Math.ceil(t0 / 3600) * 3600; h <= t1; h += 3600) {
    if (new Date(h * 1000).getHours() % o.xStep) continue;
    const x = X(h); if (x < P.l + 12 || x > W - P.r - 8) continue;
    s += `<text class="ax" x="${x.toFixed(1)}" y="${Ht - 5}" text-anchor="middle">${hourLbl(h)}</text>`;
  }
  if (o.bar) {
    const bw = Math.max(2, pw / pts.length * .5);
    s += '<g class="bar">';
    pts.forEach(p => { if (p.b > 0) { const bh = p.b / 100 * ph; s += `<rect x="${(X(p.t) - bw / 2).toFixed(1)}" y="${(P.t + ph - bh).toFixed(1)}" width="${bw.toFixed(1)}" height="${bh.toFixed(1)}" rx="2" fill="${o.bar}" fill-opacity=".28"/>`; } });
    s += '</g>';
  }
  (o.guides || []).forEach(g => {
    if (g.v <= y0 || g.v >= y1) return;
    const y = Y(g.v).toFixed(1);
    s += `<line class="gd" x1="${P.l}" x2="${W - P.r}" y1="${y}" y2="${y}" stroke="${g.c}" stroke-opacity=".7"/><text class="gdt" x="${W - P.r}" y="${y - 4}" text-anchor="end" fill="${g.c}">${g.v}%</text>`;
  });
  o.series.forEach((se, i) => {
    const segs = []; let cur = null;
    pts.forEach(p => { const v = p.v[i]; if (v == null) { cur = null; return; } if (!cur) segs.push(cur = []); cur.push([X(p.t), Y(Math.max(y0, Math.min(y1, v)))]); });
    segs.forEach(sg => {
      const d = path(sg, o.smooth);
      if (se.area && sg.length > 1) s += `<path class="ar" d="${d}L${sg[sg.length - 1][0].toFixed(1)} ${P.t + ph}L${sg[0][0].toFixed(1)} ${P.t + ph}Z" fill="url(#${id}g${i})"/>`;
      s += sg.length > 1 ? `<path class="ln${se.dash ? ' d' : ''}" d="${d}" stroke="${se.c}" pathLength="1"/>` : `<circle cx="${sg[0][0]}" cy="${sg[0][1]}" r="2.5" fill="${se.c}"/>`;
    });
  });
  s += `<line class="cur" y1="${P.t}" y2="${P.t + ph}" visibility="hidden"/>` + o.series.map(se => `<circle class="dot" r="4.5" fill="${se.c}" visibility="hidden"/>`).join('') + '</svg><div class="tip" hidden></div>';
  if (!el._drawn) { el.classList.add('anim'); setTimeout(() => el.classList.remove('anim'), 2000); el._drawn = 1; }
  el.innerHTML = s;
  el._st = { P, X, Y, t0, span, pw, pts, o };
  if (!el._bound) {
    el._bound = 1;
    const move = e => hover(el, e.clientX - el.getBoundingClientRect().left);
    el.addEventListener('pointermove', move);
    el.addEventListener('pointerdown', move);
    el.addEventListener('pointerleave', () => hover(el, null));
  }
}
function path(pts, smooth) {
  let d = `M${pts[0][0].toFixed(1)} ${pts[0][1].toFixed(1)}`;
  for (let i = 1; i < pts.length; i++) {
    const p = pts[i];
    if (smooth) {
      const a = pts[i - 2] || pts[i - 1], b = pts[i - 1], c = pts[i + 1] || p, k = .18;
      d += `C${(b[0] + (p[0] - a[0]) * k).toFixed(1)} ${(b[1] + (p[1] - a[1]) * k).toFixed(1)} ${(p[0] - (c[0] - b[0]) * k).toFixed(1)} ${(p[1] - (c[1] - b[1]) * k).toFixed(1)} ${p[0].toFixed(1)} ${p[1].toFixed(1)}`;
    } else d += `L${p[0].toFixed(1)} ${p[1].toFixed(1)}`;
  }
  return d;
}
function hover(el, x) {
  const st = el._st; if (!st) return;
  const svg = el.querySelector('svg'), tip = el.querySelector('.tip'); if (!svg) return;
  const cur = svg.querySelector('.cur'), dots = svg.querySelectorAll('.dot');
  if (x == null) { cur.setAttribute('visibility', 'hidden'); dots.forEach(d => d.setAttribute('visibility', 'hidden')); tip.hidden = true; return; }
  const tt = st.t0 + (x - st.P.l) / st.pw * st.span;
  let best = null, bd = 1e18;
  st.pts.forEach(p => { const d = Math.abs(p.t - tt); if (d < bd) { bd = d; best = p; } });
  if (!best) return;
  const px = st.X(best.t);
  cur.setAttribute('x1', px); cur.setAttribute('x2', px); cur.setAttribute('visibility', 'visible');
  let top = 1e9;
  st.o.series.forEach((se, i) => {
    const v = best.v[i], d = dots[i];
    if (v == null) { d.setAttribute('visibility', 'hidden'); return; }
    const y = st.Y(v); top = Math.min(top, y);
    d.setAttribute('cx', px); d.setAttribute('cy', y); d.setAttribute('visibility', 'visible');
  });
  tip.innerHTML = st.o.tip(best);
  tip.hidden = false;
  const tw = tip.offsetWidth / 2 + 4;
  tip.style.left = Math.max(tw, Math.min(el.clientWidth - tw, px)) + 'px';
  tip.style.top = Math.max(tip.offsetHeight + 12, top === 1e9 ? st.P.t + 40 : top) + 'px';
}
const tipRow = (c, n, v) => `<div><i style="background:${c}"></i>${n}<em>${v}</em></div>`;
function niceTicks(lo, hi) {
  const r = hi - lo, st = r <= 4 ? 1 : r <= 10 ? 2 : r <= 25 ? 5 : 10;
  const a = Math.floor(lo / st) * st - (lo % st === 0 ? st : 0), b = Math.ceil(hi / st) * st + (hi % st === 0 ? st : 0), tk = [];
  for (let v = a; v <= b + 1e-9; v += st) tk.push(v);
  return { y: [a, b], tk };
}
const ro = window.ResizeObserver ? new ResizeObserver(es => es.forEach(e => { const el = e.target; clearTimeout(el._rt); el._rt = setTimeout(() => el._o && chart(el, el._o), 60); })) : null;

/* ---------------- dashboard ---------------- */
const C = 2 * Math.PI * 52;
function ringSvg(key) {
  return `<div class="ring" data-w="${key}"><div class="gw"><svg viewBox="0 0 120 120"><circle class="tr" cx="60" cy="60" r="52"/><g class="tks"></g><circle class="vl" cx="60" cy="60" r="52" stroke-dasharray="${C.toFixed(2)}" stroke-dashoffset="${C.toFixed(2)}"/></svg>` +
    `<div class="gc"><b>--<small>%</small></b><span data-i="${key === 'five_hour' ? 'w5h' : 'w7d'}"></span></div></div><div class="rr">${IC.clock}<span data-reset="0"></span></div></div>`;
}
function buildDash() {
  const root = $('#accountCards'), signature = JSON.stringify(accounts().map(a => [a.id,a.provider]));
  if (root.dataset.accounts === signature) return;
  root.dataset.accounts = signature;
  root.innerHTML = accounts().map(a => {
    const k = a.id, p = PROV[a.provider];
    return `<article class="card prov" id="card-${k}" style="--c:${p.c};--c2:${p.c2}"><div class="ph"><span class="pi">${p.ico}</span><div class="pn"><h2></h2><small class="md"></small></div><span class="badge" hidden></span><span class="pill"></span></div>` +
      `<div class="login-cta" hidden><p></p><strong class="pending-code"></strong><button type="button" class="btn pri" data-login="${k}"></button></div><div class="rings">${ringSvg('five_hour')}${ringSvg('seven_day')}</div><div class="extra"></div>` +
      `<div class="det" id="det-${k}"></div>` +
      `<div class="pf"><span data-ago="0"></span><span class="err"></span></div></article>`;
  }).join('') || `<p class="muted" data-i="no_accounts">${t('no_accounts')}</p>`;
  translate(root);
  Object.keys(D).forEach(id => { if (!accountById(id)) delete D[id]; });
}
function setRing(r, w, base) {
  const p = w && w.pct != null && w.pct >= 0 ? Math.min(100, w.pct) : null, vl = r.querySelector('.vl'), b = r.querySelector('.gc b');
  const col = gcol(p, base);
  r.style.setProperty('--gc', col);
  vl.style.strokeDashoffset = (C * (1 - (p || 0) / 100)).toFixed(2);
  vl.style.opacity = p == null ? 0 : 1;
  if (p == null) { b.firstChild.nodeValue = '--'; b._v = null; } else if (b._v !== p) animNum(b, p, p < 10 && p % 1 ? 1 : 0);
  const h = thr(), tk = r.querySelector('.tks');
  const key = h.w + ',' + h.c;
  if (tk._k !== key) {
    tk._k = key;
    tk.innerHTML = [h.w, h.c].map(v => { const a = v / 100 * 2 * Math.PI, c = Math.cos(a), s = Math.sin(a); return `<line class="tk" x1="${60 + c * 45}" y1="${60 + s * 45}" x2="${60 + c * 59}" y2="${60 + s * 59}"/>`; }).join('');
  }
  r.querySelector('[data-reset]').dataset.reset = (w && w.reset) || 0;
}
function provState(d, k) {
  if (!d || d.enabled === false) return ['', 'st_off'];
  if (d.mode === 'device' && ['none','error','pending','refreshing'].includes(d.auth)) return [d.auth === 'error' ? 'err' : 'stale', d.auth === 'none' ? 'login_required' : d.auth === 'error' ? 'st_err' : 'login_' + d.auth];
  if (d.error) return ['err', 'st_err'];
  if (!d.updated) return ['', 'st_wait'];
  const iv = d.mode === 'direct' ? (d.interval_min || 5) * 180 : 1200;
  if (now() - d.updated > Math.max(iv, 900)) return ['stale', 'st_stale'];
  return ['ok', 'st_ok'];
}
function renderProv(k) {
  const d = accountById(k), el = $('#card-' + k);
  if (!d || !el) return;
  const p = PROV[d.provider];
  $('h2',el).textContent = d.label || p.name;
  el.classList.toggle('off', d.enabled === false);
  el.querySelector('.md').textContent = t('mode_' + (d.mode || 'push'));
  const needsLogin = d.enabled !== false && d.mode === 'device' && ['none','error','pending'].includes(d.auth);
  el.classList.toggle('needs-login',needsLogin);
  const cta = $('.login-cta',el); cta.hidden = !needsLogin;
  $('p',cta).textContent = t(d.auth === 'pending' ? 'login_pending' : 'login_required');
  $('button',cta).textContent = t('login_required');
  $('.pending-code',cta).textContent = d.auth === 'pending' && AUTH.login?.account === k ? (AUTH.login.user_code || '') : '';
  const bd = el.querySelector('.badge'); bd.hidden = !d.plan; bd.textContent = d.plan || '';
  const [cls, key] = provState(d, k), pill = el.querySelector('.pill');
  pill.className = 'pill ' + cls; pill.textContent = t(key); pill.title = d.error || '';
  setRing(el.querySelector('[data-w=five_hour]'), d.five_hour, p.c);
  setRing(el.querySelector('[data-w=seven_day]'), d.seven_day, p.c);
  const ex = el.querySelector('.extra'), list = d.extra || [];
  ex.innerHTML = list.map(e => {
    if (e.pct == null || e.pct < 0) return `<div class="xb txt"><span class="lb">${esc(e.label)}</span><span class="v">${esc(e.text || '—')}</span></div>`;
    const c = gcol(e.pct, p.c);
    return `<div class="xb" style="--gc:${c}" title="${e.reset ? esc(t('resets_in', fmtDur(e.reset - now()))) : ''}"><span class="lb">${esc(e.label)}</span><span></span><span class="v">${Math.round(e.pct)}%</span><div class="bar"><i style="width:0"></i></div></div>`;
  }).join('');
  requestAnimationFrame(() => ex.querySelectorAll('.xb').forEach((x, i) => { const b = x.querySelector('.bar i'); if (b) b.style.width = Math.min(100, list[i].pct) + '%'; }));
  el.querySelector('[data-ago]').dataset.ago = d.updated || 0;
  el.querySelector('.pf .err').textContent = d.error || '';
}
const fmtTok = v => v >= 1e9 ? (v / 1e9).toFixed(2) + 'B' : v >= 1e6 ? (v / 1e6).toFixed(1) + 'M' : v >= 1e3 ? Math.round(v / 1e3) + 'K' : String(v || 0);
const dayLbl = ts => new Date(ts * 1000).toLocaleDateString(loc(), { day: '2-digit', month: '2-digit', timeZone: 'UTC' });
const BILLING = { stripe_subscription: 'Stripe', apple_subscription: 'App Store', google_play_subscription: 'Google Play' };
function tokensHtml(tk) {
  const head = `<div class="sec-h"><span>${t('tok30')}</span><span class="rd"></span></div>`;
  if (!tk) return head + `<p class="muted">${t('tok_none')}</p>`;
  const days = tk.daily || [], n = days.length, top = Math.max(1, ...days), sum = days.reduce((a, b) => a + b, 0);
  const at = i => tk.end ? dayLbl(tk.end - (n - 1 - i) * 86400) : '--';
  const tile = (lb, v) => `<div class="st"><small>${lb}</small><b>${v}</b></div>`;
  let last = n - 1; while (last > 0 && !days[last]) last--;   // the "as of" date may have no bucket yet
  return head + `<div class="tstats">${tile(t('tok_day', at(last)), fmtTok(days[last]))}${tile(t('tok_30'), fmtTok(sum))}${tile(t('tok_all'), fmtTok(tk.lifetime))}${tile(t('tok_streak'), tk.streak || 0)}</div>` +
    `<div class="days">${days.map((v, i) => `<i data-v="${at(i)} · ${fmtTok(v)}" title="${at(i)} · ${fmtTok(v)}"><b style="height:${v ? Math.max(3, v / top * 100).toFixed(1) : 0}%"></b></i>`).join('')}</div>` +
    `<div class="dx"><span>${at(0)}</span><span>${at(n - 1)}</span></div>`;
}
function planHtml(p) {
  const head = `<div class="sec-h"><span>${t('sub_t')}</span></div>`;
  if (!p) return head + `<p class="muted">${t('sub_none')}</p>`;
  const row = (lb, v) => `<div><span>${lb}</span><b>${esc(v || '—')}</b></div>`;
  const src = p.sources || [];
  return head + `<div class="plan">${row(t('sub_plan'), p.tier)}${row(t('sub_status'), p.status === 'active' ? t('sub_active') : p.status)}` +
    `${row(t('sub_since'), p.since ? new Date(p.since * 1000).toLocaleDateString(loc()) : '')}${row(t('sub_billing'), BILLING[p.billing] || p.billing)}` +
    `${row(t('sub_extra'), p.extra_usage == null ? '' : t(p.extra_usage ? 'on' : 'off'))}</div>` +
    (src.length ? `<div class="sec-h"><span>${t('sub_src')}</span></div><div class="extra">${src.map(s => `<div class="xb"><span class="lb">${esc(s.name)}</span><span></span><span class="v">${Math.round(s.share)}%</span><div class="bar"><i style="width:${Math.min(100, Math.max(0, +s.share || 0))}%"></i></div></div>`).join('')}</div>` : '');
}
function renderDetail(k) {
  const x = D[k], el = $('#det-' + k), d = accountById(k);
  if (!d || !el) return;
  const html = d.provider === 'claude' ? planHtml(x && x.plan) : tokensHtml(x && x.tokens);
  if (el._h === html) return;                  // keep the tapped-day readout between polls
  el.innerHTML = el._h = html;
  if (!el._bound && el.addEventListener) {
    el._bound = 1;
    const pick = e => { const b = e.target.closest('.days i'); if (b) el.querySelector('.rd').textContent = b.dataset.v; };
    el.addEventListener('pointerover', pick);
    el.addEventListener('pointerdown', pick);
  }
}
const DIRS = { vi: ['B', 'ĐB', 'Đ', 'ĐN', 'N', 'TN', 'T', 'TB'], en: ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'] };
const uvCol = u => u < 3 ? '#22C55E' : u < 6 ? '#EAB308' : u < 8 ? '#F97316' : u < 11 ? '#EF4444' : '#A855F7';
const fx = (v, d) => v == null || isNaN(v) ? '--' : (+v).toFixed(d || 0);
function renderWx() {
  const w = S && S.weather;
  if (!w) return;
  const U = imperial() ? '°F' : '°C', ws = imperial() ? 'mph' : 'km/h', dy = (w.daily || [])[0];
  const has = w.ok || w.updated;
  $('#wxIco').innerHTML = wxIcon(w.code || 0, w.is_day !== false);
  $('#wxCity').textContent = w.city || (CFG && CFG.location && CFG.location.city) || '—';
  $('#wxTemp').textContent = has ? fx(w.temp) : '--';
  $('#wxUnit').textContent = U;
  $('#wxDesc').textContent = has ? t(wxKey(w.code || 0)) : t('wx_wait');
  $('#wxHL').textContent = dy ? t('hl', fx(dy.tmax) + '°', fx(dy.tmin) + '°') : '';
  const tile = (ic, lb, v) => `<div class="st"><small>${ic}${lb}</small><b>${v}</b></div>`;
  const wd = w.wind_dir || 0;
  $('#wxStats').innerHTML = tile(IC.therm, t('feels'), fx(w.feels) + '°') + tile(IC.drop, t('hum'), fx(w.hum) + '%') +
    tile(IC.wind, t('wind'), `<svg viewBox="0 0 24 24" style="transform:rotate(${wd}deg)"><path d="M12 4v16M6 14l6 6 6-6"/></svg>${fx(w.wind)} <small>${ws} ${DIRS[lang][Math.round(wd / 45) % 8]}</small>`) +
    tile(IC.uv, t('uv'), `<span style="color:${uvCol(w.uv || 0)}">●</span> ${fx(w.uv, 1)}`) + tile(IC.gauge, t('pressure'), fx(w.pressure) + ' <small>hPa</small>') +
    tile(IC.sun, t('sun'), dy && dy.sunrise ? `${hm(dy.sunrise)} · ${hm(dy.sunset)}` : '--');
  const hr = w.hourly || [];
  if (hr.length) {
    const temps = hr.map(h => h.temp), nt = niceTicks(Math.min(...temps), Math.max(...temps));
    chart($('#ch-wx'), {
      pts: hr.map(h => ({ t: h.t, v: [h.temp], b: h.pop })), y: nt.y, ticks: nt.tk, fy: v => v + '°', xStep: 3, smooth: 1, bar: '#4FC3F7',
      series: [{ c: '#4FC3F7', area: 1 }],
      tip: q => `<b>${hm(q.t)}</b>` + tipRow('#4FC3F7', t('temp'), fx(q.v[0], 1) + U) + tipRow('rgba(79,195,247,.45)', t('pop'), (q.b || 0) + '%')
    });
  } else chart($('#ch-wx'), { pts: [], empty: t('wx_wait') });
  const dl = w.daily || [];
  if (dl.length) {
    const lo = Math.min(...dl.map(d => d.tmin)), hi = Math.max(...dl.map(d => d.tmax)), sp = Math.max(1, hi - lo);
    $('#wxDaily').innerHTML = dl.map((d, i) => `<div class="fd${i ? '' : ' today'}"><span>${i ? new Date((d.t + 43200) * 1000).toLocaleDateString(loc(), { weekday: 'short' }) : t('today')}</span>${wxIcon(d.code, true)}` +
      `<small class="p">${IC.drop.replace('<svg', '<svg style="width:11px;height:11px;vertical-align:-1px;stroke:currentColor;fill:none"')} ${d.pop || 0}%</small>` +
      `<div class="rg"><i style="left:${(d.tmin - lo) / sp * 100}%;width:${Math.max(6, (d.tmax - d.tmin) / sp * 100)}%"></i></div><div class="t"><b>${fx(d.tmax)}°</b> <span>${fx(d.tmin)}°</span></div></div>`).join('');
  } else $('#wxDaily').innerHTML = '';
  $('#wxUpd').dataset.ago = w.updated || 0;
  $('#wxErr').textContent = w.error ? '⚠ ' + w.error : '';
}

/* ---------------- bridge / system ---------------- */
function devUrl() { const d = S && S.device; return d && d.ip && !d.ap_mode ? 'http://' + d.ip : location.origin; }
function renderBridge() {
  const u = devUrl(), keyed = CFG && CFG.api_key;
  $('#brUrl').textContent = u + (S && S.device && !S.device.ap_mode ? '  ·  http://aiq.local' : '');
  $('#brCmd').textContent = `aiq-bridge --device ${u}` + (keyed ? ' --api-key <KEY>' : '');
  $('#brPush').innerHTML = accounts().filter(a => a.mode === 'push').map(d => {
    const p = PROV[d.provider], [cls, key] = provState(d,d.id);
    const file = d.provider === 'claude' ? '.credentials.json' : 'auth.json';
    const line = `account = '${d.provider}|${d.id}|${t('credential_path')}/${file}'`;
    const sub = d.enabled === false ? t('br_off') : d.mode === 'device' ? t('br_device') : d.mode === 'direct' ? t('br_direct') : d.updated ? `${new Date(d.updated * 1000).toLocaleString(loc(), { hour: '2-digit', minute: '2-digit', day: '2-digit', month: '2-digit' })} · <span data-ago2="${d.updated}">${ago(d.updated)}</span>` : t('never');
    return `<div class="pr" style="--c:${p.c}"><span class="pi">${p.ico}</span><div><b>${esc(d.label || p.name)} · ${esc(d.id)}</b><small>${sub}</small><code class="account-line">${esc(line)}</code></div><span class="pill ${cls}">${t(key)}</span></div>`;
  }).join('');
}
function renderSys() {
  const d = (S && S.device) || {};
  const r = d.rssi || -100, bars = r >= -55 ? 4 : r >= -65 ? 3 : r >= -75 ? 2 : 1;
  const sig = `<span class="sig">${[1, 2, 3, 4].map(i => `<i class="${i <= bars ? 'on' : ''}"></i>`).join('')}</span>`;
  const tile = (lb, v) => `<div class="st"><small>${lb}</small><b>${v}</b></div>`;
  $('#sysInfo').innerHTML = tile(t('name'), esc(d.name || '--')) + tile(t('fw'), esc(d.fw || '--')) + tile(t('ip'), esc(d.ip || '--')) + tile('SSID', esc(d.ssid || '--')) +
    tile(t('rssi'), d.ap_mode ? '--' : `${sig} ${d.rssi || '--'} dBm`) + tile(t('uptime'), `<span data-up="${d.uptime || 0}">${fmtDur(d.uptime || 0)}</span>`) +
    tile(t('heap'), d.heap ? (d.heap / 1024).toFixed(1) + ' KB' : '--') + tile(t('dtime'), d.time > 1e9 ? `<span data-clock>${new Date(now() * 1000).toLocaleTimeString(loc())}</span>` : '--') +
    tile(t('netmode'), t(d.ap_mode ? 'ap' : 'sta'));
  sysT0 = performance.now();
}
let sysT0 = 0;
function setConn(ok) {
  const c = $('#conn');
  c.className = 'conn ' + (ok ? 'on' : 'off');
  c.lastChild.textContent = ok ? t('online', new Date().toLocaleTimeString(loc())) : t('offline');
}
function renderAll() {
  if (!S) return;
  const d = S.device || {};
  $('#devName').textContent = d.name || 'AIQ Dash';
  document.title = (d.name || 'AIQ') + ' · Dash';
  $('#apBanner').hidden = !d.ap_mode;
  buildDash(); accounts().forEach(a => { renderProv(a.id); renderDetail(a.id); }); renderWx(); renderBridge(); renderSys(); tick();
}
function tick() {
  tickAuth();
  $$('[data-reset]').forEach(el => {
    const r = +el.dataset.reset;
    el.textContent = !r ? t('reset_unknown') : r - now() > 0 ? t('resets_in', fmtDur(r - now())) : t('resetting');
  });
  $$('[data-ago]').forEach(el => { const a = +el.dataset.ago; el.textContent = a ? t('updated', ago(a)) : t('never'); });
  $$('[data-ago2]').forEach(el => { el.textContent = ago(+el.dataset.ago2); });
  const up = $('[data-up]'); if (up) up.textContent = fmtDur(+up.dataset.up + (performance.now() - sysT0) / 1000);
  const ck = $('[data-clock]'); if (ck) ck.textContent = new Date(now() * 1000).toLocaleTimeString(loc());
}

/* ---------------- settings form ---------------- */
const TZ = [
  ['Asia/Ho_Chi_Minh', 'ICT-7', '+7'], ['Asia/Bangkok', 'ICT-7', '+7'], ['Asia/Jakarta', 'WIB-7', '+7'], ['Asia/Singapore', '<+08>-8', '+8'],
  ['Asia/Kuala_Lumpur', '<+08>-8', '+8'], ['Asia/Manila', 'PST-8', '+8'], ['Asia/Shanghai', 'CST-8', '+8'], ['Asia/Hong_Kong', 'HKT-8', '+8'], ['Asia/Taipei', 'CST-8', '+8'],
  ['Asia/Tokyo', 'JST-9', '+9'], ['Asia/Seoul', 'KST-9', '+9'], ['Asia/Kolkata', 'IST-5:30', '+5:30'], ['Asia/Dubai', '<+04>-4', '+4'],
  ['Australia/Sydney', 'AEST-10AEDT,M10.1.0,M4.1.0/3', '+10'], ['Europe/London', 'GMT0BST,M3.5.0/1,M10.5.0', '+0'], ['Europe/Berlin', 'CET-1CEST,M3.5.0,M10.5.0/3', '+1'],
  ['Europe/Paris', 'CET-1CEST,M3.5.0,M10.5.0/3', '+1'], ['Europe/Moscow', 'MSK-3', '+3'], ['America/New_York', 'EST5EDT,M3.2.0,M11.1.0', '-5'],
  ['America/Chicago', 'CST6CDT,M3.2.0,M11.1.0', '-6'], ['America/Denver', 'MST7MDT,M3.2.0,M11.1.0', '-7'], ['America/Los_Angeles', 'PST8PDT,M3.2.0,M11.1.0', '-8'],
  ['America/Sao_Paulo', '<-03>3', '-3'], ['UTC', 'UTC0', '+0']
];
const form = () => $('#cfgForm');
function translate(root) {
  $$('[data-i]',root).forEach(e => { e.textContent = t(e.dataset.i); });
  $$('[data-ia]',root).forEach(e => { e.setAttribute('aria-label',t(e.dataset.ia)); });
}
function buildSettings(list = []) {
  $('#provSet').innerHTML = list.map((a,i) => {
    const p = PROV[a.provider], k = `accounts.${i}`, field = (name,key,type='text',attrs='') => `<label class="f"><span data-i="${key}"></span><input type="${type}" data-k="${k}.${name}" ${attrs}></label>`;
    return `<fieldset class="card provset" data-index="${i}" style="--c:${p.c}"><legend><span class="pi">${p.ico}</span>${p.name} · ${a.id ? esc(a.id) : '<span data-i="new_account"></span>'}</legend>` +
      `<div class="row account-actions"><button type="button" class="btn" data-move="-1" ${i === 0 ? 'disabled' : ''} data-i="move_up"></button><button type="button" class="btn" data-move="1" ${i === list.length-1 ? 'disabled' : ''} data-i="move_down"></button><button type="button" class="btn danger" data-delete data-i="delete_account"></button></div>` +
      `<label class="sw"><input type="checkbox" data-k="${k}.enabled"><i></i><span data-i="enabled"></span></label>` +
      field('label','account_label','text','maxlength="16" pattern="[ -~]{0,16}"') +
      `<label class="f"><span data-i="provider"></span><input value="${p.name}" readonly></label>` +
      `<label class="f"><span data-i="mode"></span><select data-k="${k}.mode">${['device','push','direct'].map(m=>`<option value="${m}" data-i="m_${m}"></option>`).join('')}</select></label>` +
      field('interval_min','interval','number','min="1" max="1440" required') +
      `<div class="device-only"><button type="button" class="btn pri" data-login="${a.id || ''}" ${a.id ? '' : 'disabled'} data-i="login_t"></button><button type="button" class="btn danger" data-signout="${a.id || ''}" ${a.id ? '' : 'disabled'} data-i="login_logout"></button>${a.id ? '' : `<p class="hint" data-i="save_account"></p>`}</div>` +
      `<p class="hint push-only" data-i="push_h"></p><div class="direct-only"><p class="hint" data-i="direct_${a.provider}"></p>` + field('token','token','password','autocomplete="new-password" spellcheck="false" maxlength="8192"') + `<small data-i="mask_h"></small>` +
      (a.provider === 'codex' ? field('account_id','account_id','text','maxlength="128" spellcheck="false"') : '') + '</div></fieldset>';
  }).join('');
  $('#addAccount').disabled = list.length >= MAX_ACC;
  $('#addProvider').disabled = list.length >= MAX_ACC;
  translate($('#provSet'));
  $$('select.hours').forEach(s => { if (!s.options.length) s.innerHTML = Array.from({ length: 24 }, (_, h) => `<option value="${h}">${String(h).padStart(2, '0')}:00</option>`).join(''); });
}
let draftAccounts = [];
function fillAccounts(list) {
  draftAccounts = list.map(a => ({...a}));
  buildSettings(draftAccounts);
  $$('[data-k^="accounts."]',form()).forEach(el => {
    const a = draftAccounts[+el.dataset.k.split('.')[1]], value = a[el.dataset.k.split('.')[2]];
    if (el.type === 'checkbox') el.checked = !!value; else el.value = value ?? '';
  });
}
async function editAccounts(button) {
  const list = collect().accounts, i = +button.closest('[data-index]').dataset.index;
  if (button.hasAttribute('data-delete')) {
    if (!await modal({title:t('delete_account'),body:t('delete_account_q',list[i].label || list[i].id || PROV[list[i].provider].name),danger:1})) return;
    list.splice(i,1);
  } else {
    const j = i + Number(button.dataset.move);
    if (j < 0 || j >= list.length) return;
    [list[i],list[j]] = [list[j],list[i]];
  }
  fillAccounts(list); formChanged();
}
function buildTz() {
  const s = $('#tzSel'), v = s.value;
  s.innerHTML = TZ.map(z => `<option value="${z[0]}">${z[0].replace(/_/g, ' ')} (UTC${z[2]})</option>`).join('') + `<option value="custom">${t('tz_custom')}</option>`;
  if (v) s.value = v;
}
const getPath = (o, k) => k.split('.').reduce((a, b) => a == null ? undefined : a[b], o);
function setPath(o, k, v) { const ks = k.split('.'), last = ks.pop(); ks.reduce((a, b) => a[b] = a[b] || {}, o)[last] = v; }
function rangeFill(r) {
  r.style.setProperty('--p', ((r.value - r.min) / (r.max - r.min) * 100) + '%');
  const o = $(`output[data-for="${r.dataset.k}"]`); if (o) o.textContent = r.value;
}
function fillForm(cfg) {
  fillAccounts(cfg.accounts || []);
  $$('[data-k]', form()).forEach(el => {
    const v = getPath(cfg, el.dataset.k);
    if (v === undefined) return;
    if (el.type === 'radio') el.checked = el.value === String(v);
    else if (el.type === 'checkbox') el.checked = !!v;
    else el.value = v;
    if (el.type === 'range') rangeFill(el);
  });
  const s = $('#tzSel'), z = TZ.find(z => z[0] === cfg.tz_label) || TZ.find(z => z[1] === cfg.timezone);
  s.value = z ? z[0] : 'custom';
  $('#tzPosix').readOnly = !!z;
  formChanged(true);
}
function collect() {
  const o = {accounts:draftAccounts.map(a => ({...(a.id ? {id:a.id} : {}),provider:a.provider}))};
  $$('[data-k]', form()).forEach(el => {
    const k = el.dataset.k; let v;
    if (el.type === 'radio') { if (!el.checked) return; v = el.value; }
    else if (el.type === 'checkbox') v = el.checked;
    else if (el.dataset.t === 'n' || el.type === 'number' || el.type === 'range') { if (el.value === '') return; v = Number(el.value); }
    else v = el.type === 'password' || k === 'wifi.ssid' ? el.value : el.value.trim();
    setPath(o, k, v);
  });
  o.tz_label = $('#tzSel').value === 'custom' ? 'Custom' : $('#tzSel').value;
  return o;
}
function formChanged(reset) {
  const f = form();
  $$('.provset').forEach(ps => {
    const en = $('[data-k$=".enabled"]',ps).checked, mode = $('[data-k$=".mode"]',ps).value;
    ps.classList.toggle('dis', !en);
    $('.direct-only',ps).hidden = mode !== 'direct'; $('.push-only',ps).hidden = mode !== 'push'; $('.device-only',ps).hidden = mode !== 'device';
  });
  $('.slide-only',f).hidden = !$('[data-k="display.acc_slide"]',f).checked;
  $('.dim-only', f).hidden = !$('[data-k="display.auto_dim"]', f).checked;
  $('.rot-only', f).hidden = !$('[data-k="display.rotate_screens"]', f).checked;
  const w = +$('.r-warn').value, c = +$('.r-crit').value, tb = $$('#thrPrev i');
  tb[0].style.flex = w; tb[1].style.flex = Math.max(0, c - w); tb[2].style.flex = 100 - c;
  const cur = JSON.stringify(collect());
  if (reset) snap = cur;
  $('#saveBar').classList.toggle('dirty', cur !== snap);
}
function validate(c) {
  const bad = (sel, msg) => { const el = $(sel); el.classList.add('bad'); el.focus(); toast(msg, 1); setTimeout(() => el.classList.remove('bad'), 2500); return false; };
  if (!c.device_name) return bad('[data-k="device_name"]', t('bad_name'));
  const la = c.location && c.location.lat, lo = c.location && c.location.lon;
  if (!(la >= -90 && la <= 90)) return bad('[data-k="location.lat"]', t('bad_ll'));
  if (!(lo >= -180 && lo <= 180)) return bad('[data-k="location.lon"]', t('bad_ll'));
  if (!(c.alerts.crit_pct > c.alerts.warn_pct)) return bad('.r-crit', t('bad_thr'));
  for (let i=0;i<c.accounts.length;i++) {
    if (!/^[ -~]{0,16}$/.test(c.accounts[i].label)) return bad(`[data-k="accounts.${i}.label"]`,t('bad_label'));
  }
  return true;
}
async function loadCfg() {
  if (!loggedIn) return;
  try { CFG = await get('/api/config'); fillForm(CFG); } catch (e) { toast(t('cfg_fail'), 1); }
}
async function save(e) {
  e.preventDefault();
  const c = collect(), btn = $('#saveBtn');
  if (!validate(c)) return;
  busy(btn, 1);
  try {
    const r = await post('/api/config', c);
    toast(t('saved'));
    await loadCfg();
    loadStatus();
    if (r && r.reboot && await modal({ title: t('reboot_q_t'), body: t('reboot_q'), ok: t('reboot_now'), cancel: t('later') })) doReboot(true);
  } catch (err) { toast(t('save_fail', err.message), 1); }
  busy(btn, 0);
}
async function scanWifi() {
  const btn = $('#scanBtn'), ul = $('#nets');
  busy(btn, 1); ul.hidden = false; ul.innerHTML = `<li class="msg"><i class="spin"></i>&nbsp;${t('scanning')}</li>`;
  try {
    let r = {};
    for (let i = 0; i < 20; i++) { r = await get('/api/wifi/scan'); if (r.networks) break; await sleep(1500); }
    const m = {};
    (r.networks || []).forEach(n => { if (n.ssid && (!m[n.ssid] || m[n.ssid].rssi < n.rssi)) m[n.ssid] = n; });
    const ns = Object.values(m).sort((a, b) => b.rssi - a.rssi);
    ul.innerHTML = ns.length ? ns.map(n => {
      const b = n.rssi >= -55 ? 4 : n.rssi >= -65 ? 3 : n.rssi >= -75 ? 2 : 1;
      return `<li tabindex="0" data-ssid="${esc(n.ssid)}"><span class="sig">${[1, 2, 3, 4].map(i => `<i class="${i <= b ? 'on' : ''}"></i>`).join('')}</span><span>${esc(n.ssid)}</span><small>${n.rssi} dBm</small>${n.secure ? IC.lock : ''}</li>`;
    }).join('') : `<li class="msg">${t('no_nets')}</li>`;
  } catch (e) { ul.innerHTML = `<li class="msg">${esc(t('fail', e.message))}</li>`; }
  busy(btn, 0);
}
async function geoSearch() {
  const q = $('#locQ').value.trim(), ul = $('#locRes'), btn = $('#locBtn');
  if (!q) return;
  busy(btn, 1); ul.hidden = false; ul.innerHTML = `<li class="msg"><i class="spin"></i></li>`;
  try {
    const r = await req(`https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(q)}&count=6&language=${lang}&format=json`, { timeout: 7000 });
    const rs = r.results || [];
    ul.innerHTML = rs.length ? rs.map(g => `<li tabindex="0" data-city="${esc(g.name)}" data-lat="${g.latitude}" data-lon="${g.longitude}">${IC.pin.replace('<svg', '<svg style="width:16px;height:16px;flex:none;color:var(--wx)"')}<span>${esc(g.name)}<small> · ${esc([g.admin1, g.country].filter(Boolean).join(', '))}</small></span><small>${(+g.latitude).toFixed(2)}, ${(+g.longitude).toFixed(2)}</small></li>`).join('') : `<li class="msg">${t('geo_none')}</li>`;
  } catch (e) { ul.innerHTML = `<li class="msg">${t('geo_fail')}</li>`; }
  busy(btn, 0);
}

/* ---------------- system actions ---------------- */
async function doReboot(skipConfirm) {
  if (!skipConfirm && !await modal({ title: t('reboot'), body: t('reboot_c'), ok: t('reboot') })) return;
  try { await post('/api/reboot'); toast(t('rebooting')); setTimeout(loadStatus, 12000); } catch (e) { toast(t('fail', e.message), 1); }
}
async function doFactory() {
  if (!await modal({ title: t('factory'), body: t('factory_c'), ok: t('factory'), danger: 1, input: { match: 'RESET', ph: 'RESET' } })) return;
  try { await post('/api/factory-reset'); toast(t('factory_done')); pwSet = false; setSession(''); go('dash'); } catch (e) { toast(t('fail', e.message), 1); }
}
async function doRefresh() {
  const b = $('#refreshBtn'); busy(b, 1);
  try { await post('/api/refresh'); toast(t('refreshed')); setTimeout(loadStatus, 3000); setTimeout(() => { loadStatus(); loadDetail(); }, 8000); } catch (e) { toast(t('fail', e.message), 1); }
  busy(b, 0);
}
function copyCmd() {
  const tx = $('#brCmd').textContent, ok = () => toast(t('copied'));
  if (navigator.clipboard && window.isSecureContext) return navigator.clipboard.writeText(tx).then(ok);
  const ta = document.createElement('textarea'); ta.value = tx; ta.style.position = 'fixed'; ta.style.opacity = 0;
  document.body.appendChild(ta); ta.select();
  try { document.execCommand('copy'); ok(); } catch (e) {}
  ta.remove();
}

/* ---------------- login ---------------- */
const PW = /^[\x21-\x7e]{6,64}$/, PROTECTED = ['settings', 'bridge', 'system'];
let loggedIn = false, pwSet = true, wanted = 'settings';
function renderLogin() {
  const setup = !pwSet;
  $('#loginTitle').textContent = t(setup ? 'setup_t' : 'login_t');
  $('#loginHint').textContent = t(setup ? 'setup_h' : 'login_h');
  $('#loginLbl').textContent = t(setup ? 'pw_new' : 'pw');
  $('#loginBtn').textContent = t(setup ? 'pw_create' : 'login_t');
  $('#loginForm .setup-only').hidden = !setup;
  $('#acctBtn').classList.toggle('on', loggedIn);
  $('#acctBtn').title = t(loggedIn ? 'logout' : 'login_t');
}
function setSession(token) {
  session = token || ''; LS.set('aiq_session', session);
  loggedIn = !!session;
  if (!loggedIn) { CFG = null; AUTH = {accounts:{},login:{}}; closeLogin(); fillAccounts([]); form().reset(); snap = ''; $('#saveBar').classList.remove('dirty'); renderAuth(); }
  renderLogin();
}
function sessionLost() {
  if (!loggedIn) return;
  setSession(''); toast(t('expired'), 1); go(location.hash.slice(1));
}
async function loadPrivate() { await Promise.all([loadCfg(), loadAuth()]); if (S) renderAll(); }
async function loadSession() {
  try {
    const r = await get('/api/session');
    pwSet = !!r.password_set;
    if (!r.logged_in) setSession(''); else { loggedIn = true; renderLogin(); }
  } catch (e) { renderLogin(); }
  go(location.hash.slice(1) || 'dash');
  if (loggedIn) await loadPrivate();
}
function pwError(e) {
  if (e.status === 429) return t('pw_lock');
  if (e.message === 'wrong password') return t('pw_wrong');
  return t('fail', e.message);
}
// Create (first run) or change the password; the device answers with a fresh session token.
async function sendPassword(headers) {
  try { return await post('/api/password', {}, headers); }
  catch (e) {
    if (e.message !== 'invalid api key') throw e;
    const v = await modal({ title: t('auth_t'), body: t('auth_b'), ok: t('ok'), input: { type: 'password', ph: 'API key' } });
    if (!v) throw e;
    return post('/api/password', {}, Object.assign({ 'X-API-Key': v }, headers));
  }
}
async function doLogin(ev) {
  ev.preventDefault();
  const a = $('#loginPass'), b = $('#loginPass2'), btn = $('#loginBtn'), setup = !pwSet;
  if (!a.value) { a.focus(); return toast(t('pw_need'), 1); }
  if (setup && !PW.test(a.value)) return toast(t('pw_rule'), 1);
  if (setup && a.value !== b.value) return toast(t('pw_diff'), 1);
  if (!setup && !PW.test(a.value)) return toast(t('pw_wrong'), 1);
  busy(btn, 1);
  try {
    const r = setup ? await sendPassword({ 'X-New-Password': a.value }) : await post('/api/login', {}, { 'X-Password': a.value });
    a.value = b.value = ''; pwSet = true;
    busy(btn, 0);
    setSession(r.token); go(wanted);
    await loadPrivate();
    return;
  } catch (e) {
    toast(pwError(e), 1);
    if (e.status === 403) pwSet = false;
  }
  busy(btn, 0); renderLogin();
}
async function changePassword(ev) {
  ev.preventDefault();
  const cur = $('#pwCur'), a = $('#pwNew'), b = $('#pwNew2'), btn = $('#pwBtn');
  if (!PW.test(cur.value)) { cur.focus(); return toast(t(cur.value ? 'pw_wrong' : 'pw_need'), 1); }
  if (!PW.test(a.value)) return toast(t('pw_rule'), 1);
  if (a.value !== b.value) return toast(t('pw_diff'), 1);
  busy(btn, 1);
  try {
    const r = await sendPassword({ 'X-Password': cur.value, 'X-New-Password': a.value });
    cur.value = a.value = b.value = '';
    setSession(r.token); toast(t('pw_saved'));
  } catch (e) { toast(pwError(e), 1); }
  busy(btn, 0);
}
async function doLogout() {
  try { await post('/api/logout'); } catch (e) {}
  setSession(''); go('dash');
}

/* ---------------- OTA ---------------- */
const OTA_MAX = 0x1E0000;
let otaBusy = false;
function renderOta() {
  $('#otaFile').disabled = otaBusy;
  $('#otaBtn').disabled = otaBusy || !$('#otaFile').files.length;
}
function otaSend(file, onPct) {
  return new Promise((ok, no) => {
    const x = new XMLHttpRequest(), fd = new FormData();
    fd.append('firmware', file, 'firmware.bin');
    x.open('POST', '/api/ota');
    x.setRequestHeader('X-Session', session);
    x.timeout = 180000;
    x.upload.onprogress = e => { if (e.lengthComputable) onPct(Math.round(e.loaded / e.total * 100)); };
    x.onload = () => {
      let r = {}; try { r = JSON.parse(x.responseText); } catch (e) {}
      if (x.status === 200 && r.ok) return ok();
      const e = new Error(r.error || 'HTTP ' + x.status); e.status = x.status; no(e);
    };
    x.onerror = () => no(new Error('network'));
    x.ontimeout = () => no(new Error('timeout'));
    x.send(fd);
  });
}
async function doOta() {
  const file = $('#otaFile').files[0];
  if (!file) return;
  const head = new Uint8Array(await file.slice(0, 1).arrayBuffer());
  if (head[0] !== 0xE9 || file.size > OTA_MAX) return toast(t('ota_bad'), 1);
  const bar = $('#otaBar'), msg = $('#otaMsg');
  const pct = n => { bar.firstElementChild.style.width = n + '%'; msg.textContent = t('ota_up', n); };
  try {                                                      // fail before uploading 1.6 MB
    if (!(await get('/api/session')).logged_in) return sessionLost();
  } catch (e) { return toast(t('fail', e.message), 1); }
  if (!await modal({ title: t('ota_t'), body: t('ota_c', file.name), ok: t('ota_go') })) return;
  otaBusy = true; renderOta(); bar.hidden = false; pct(0);
  try {
    await otaSend(file, pct);
    msg.textContent = t('ota_boot');
    await sleep(8000);
    for (let i = 0; i < 20; i++) {
      try { await req('/api/status', { timeout: 3000 }); return location.reload(); } catch (e) { await sleep(2000); }
    }
    msg.textContent = t('ota_lost');
  } catch (e) {
    bar.hidden = true; msg.textContent = '';
    if (e.message === 'login required') sessionLost(); else toast(t('fail', e.message), 1);
  }
  otaBusy = false; renderOta();
}

/* ---------------- data loading ---------------- */
async function loadStatus() {
  try {
    S = await get('/api/status');
    if (S.device && S.device.time > 1e9) skew = S.device.time - Date.now() / 1000;
    setConn(true);
    renderAll();
    if (firstStatus) { firstStatus = false; if (S.device && S.device.ap_mode && (!location.hash || location.hash === '#dash')) go('settings'); }
  } catch (e) { setConn(false); }
}
async function loadDetail() {
  // Sequential requests keep the ESP32 response heap bounded.
  for (const a of accounts()) {
    try { D[a.id] = await get('/api/detail?account=' + encodeURIComponent(a.id)); } catch (_) { delete D[a.id]; }
    renderDetail(a.id);
  }
}

/* ---------------- shell: tabs, theme, language ---------------- */
function go(tab) {
  if (tab === 'login' && loggedIn) tab = wanted;
  if (!$('#tab-' + tab)) tab = 'dash';
  if (PROTECTED.includes(tab)) wanted = tab;
  const view = !loggedIn && PROTECTED.includes(tab) ? 'login' : tab;
  $$('.tab').forEach(s => s.classList.toggle('on', s.id === 'tab-' + view));
  $$('#tabs button').forEach(b => { const on = b.dataset.tab === tab; b.classList.toggle('on', on); b.setAttribute('aria-selected', on); });
  if (location.hash.slice(1) !== tab) history.replaceState(null, '', '#' + tab);
  window.scrollTo({ top: 0 });
}
function applyTheme(th) {
  document.documentElement.dataset.theme = th;
  $('#themeBtn').innerHTML = th === 'light' ? IC.moon : IC.sunny;
  const m = $('meta[name=theme-color]'); if (m) m.content = th === 'light' ? '#EEF2F8' : '#0B1020';
  LS.set('aiq_theme', th);
}
function applyLang() {
  document.documentElement.lang = lang;
  $$('[data-i]').forEach(e => { e.textContent = t(e.dataset.i); });
  $$('[data-ip]').forEach(e => { e.placeholder = t(e.dataset.ip); });
  $$('[data-ia]').forEach(e => { e.setAttribute('aria-label',t(e.dataset.ia)); });
  $('#langBtn').textContent = lang === 'vi' ? 'EN' : 'VI';
  $('#langSel').value = lang;
  buildTz();
  renderAuth();
  renderLogin();
  if (S) renderAll();
  translate($('#accountCards'));
}
function setLang(l) { lang = l === 'en' ? 'en' : 'vi'; LS.set('aiq_lang', lang); applyLang(); if (S) setConn(true); }

function init() {
  authLabels();
  buildDash(); buildSettings();
  initAuth();
  applyTheme(LS.get('aiq_theme', 'dark'));
  applyLang();
  go(location.hash.slice(1) || 'dash');

  $('#tabs').addEventListener('click', e => { const b = e.target.closest('button'); if (b) go(b.dataset.tab); });
  window.addEventListener('hashchange', () => go(location.hash.slice(1)));
  $('#langBtn').onclick = () => setLang(lang === 'vi' ? 'en' : 'vi');
  $('#langSel').onchange = e => setLang(e.target.value);
  $('#themeBtn').onclick = () => applyTheme(document.documentElement.dataset.theme === 'light' ? 'dark' : 'light');
  document.addEventListener('click', e => {
    const eye = e.target.closest('.eye');
    if (eye) { const i = eye.previousElementSibling; i.type = i.type === 'password' ? 'text' : 'password'; eye.classList.toggle('on', i.type === 'text'); }
  });

  const f = form();
  f.addEventListener('input', e => { if (e.target.type === 'range') rangeFill(e.target); if (e.target.classList.contains('r-warn') || e.target.classList.contains('r-crit')) fixThr(e.target); formChanged(); });
  f.addEventListener('change', () => formChanged());
  f.addEventListener('submit', save);
  $('#addAccount').onclick = () => {
    const list = collect().accounts;
    if (list.length >= MAX_ACC) return;
    list.push({provider:$('#addProvider').value,label:'',enabled:true,mode:'push',interval_min:5,token:'',account_id:''});
    fillAccounts(list); formChanged();
  };
  $('#provSet').addEventListener('click',e => { const b=e.target.closest('[data-move],[data-delete]'); if (b) editAccounts(b); });
  $('#revertBtn').onclick = () => CFG && fillForm(CFG);
  $('#tzSel').onchange = e => {
    const z = TZ.find(z => z[0] === e.target.value), p = $('#tzPosix');
    p.readOnly = !!z; if (z) p.value = z[1]; else p.focus();
    formChanged();
  };
  $('#scanBtn').onclick = scanWifi;
  $('#locBtn').onclick = geoSearch;
  $('#locQ').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); geoSearch(); } });
  const pick = (ul, fn) => {
    const h = e => { const li = e.target.closest('li[tabindex]'); if (li && (e.type === 'click' || e.key === 'Enter')) { e.preventDefault(); fn(li); ul.hidden = true; formChanged(); } };
    ul.addEventListener('click', h); ul.addEventListener('keydown', h);
  };
  pick($('#nets'), li => { $('#ssid').value = li.dataset.ssid; const p = $('[data-k="wifi.pass"]'); p.value = ''; p.focus(); });
  pick($('#locRes'), li => {
    $('[data-k="location.city"]').value = li.dataset.city;
    $('[data-k="location.lat"]').value = (+li.dataset.lat).toFixed(4);
    $('[data-k="location.lon"]').value = (+li.dataset.lon).toFixed(4);
  });

  $('#copyBtn').onclick = copyCmd;
  $('#refreshBtn').onclick = doRefresh;
  $('#rebootBtn').onclick = () => doReboot(false);
  $('#factoryBtn').onclick = doFactory;
  $('#otaFile').onchange = renderOta;
  $('#otaBtn').onclick = doOta;
  $('#loginForm').onsubmit = doLogin;
  $('#pwForm').onsubmit = changePassword;
  $('#logoutBtn').onclick = doLogout;
  $('#acctBtn').onclick = () => loggedIn ? doLogout() : go('settings');

  Promise.all([loadSession(), loadStatus()]).then(() => { renderAll(); loadDetail(); });
  let n = 0;
  setInterval(() => { if (document.hidden || otaBusy) return; loadStatus(); if (++n % 6 === 0) loadDetail(); }, 10000);
  setInterval(tick, 1000);
  document.addEventListener('visibilitychange', () => { if (!document.hidden) { loadStatus(); loadDetail(); } });
}
function fixThr(el) {
  const w = $('.r-warn'), c = $('.r-crit');
  if (+w.value >= +c.value) {
    if (el === w) c.value = Math.min(100, +w.value + 1); else w.value = Math.max(10, +c.value - 1);
    rangeFill(w); rangeFill(c);
  }
}
init();
