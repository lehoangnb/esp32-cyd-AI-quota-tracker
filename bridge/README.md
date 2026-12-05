# AIQ Usage Bridge (PC → ESP32): `aiq-bridge`

Ứng dụng native (Rust) cho **Windows, macOS và Linux**. Nó đọc thông tin đăng nhập có sẵn của
**Claude Code** và **OpenAI Codex CLI**, lấy mức dùng giới hạn 5 giờ / 7 ngày, rồi đẩy
(`POST /api/push`) sang màn hình ESP32. Mỗi hệ điều hành chỉ cần một file chạy (~1.7–2 MB), không
cần Python, OpenSSL hay runtime nào khác.

| OS | Giao diện | Tự chạy khi đăng nhập |
|---|---|---|
| Windows | Icon khay hệ thống | Menu *Run at login* (HKCU Run) hoặc `install_task_windows.ps1` |
| macOS | Icon trên thanh menu (không có icon Dock) | Menu *Run at login* (LaunchAgent) hoặc `--install-service` |
| Linux | Bản mặc định: headless, chạy trong console/systemd. Bản `--features tray`: icon AppIndicator | Bản tray: menu *Run at login* (`~/.config/autostart`). Headless: `--install-service` (systemd user unit) |

*English: native tray / menu-bar / headless app (Rust) for Windows, macOS and Linux. It reads the
local Claude Code / Codex CLI credentials, fetches the 5-hour and 7-day usage limits and pushes them to
the ESP32 dashboard every 2 minutes. Endpoint details: [`docs/USAGE_APIS.md`](../docs/USAGE_APIS.md).
Short English per-OS notes are at the end of this file.*

## Bảo mật / Security
- Token chỉ được đọc (file hoặc macOS Keychain) và chỉ gửi tới máy chủ chính chủ: `api.anthropic.com`
  (Claude) và `chatgpt.com` (Codex). Bridge không in, không ghi log, không lưu token và không gửi token
  sang ESP32. Dữ liệu gửi sang ESP32 chỉ là phần trăm, thời điểm reset và tên gói.
- Bridge **không tự làm mới (refresh) token** và không sửa file đăng nhập. Nếu refresh, refresh token
  sẽ bị xoay vòng và Claude Code / Codex đang chạy có thể bị đăng xuất. Xem `docs/USAGE_APIS.md` §4.
  Khi token Claude hết hạn (vài giờ không dùng Claude Code), màn hình hiện
  `token expired: open Claude Code`. Bạn chỉ cần mở Claude Code một lần (hoặc chạy `claude -p hi`)
  là bridge tự lấy token mới ở lần chạy tiếp theo.

## Tải bản build sẵn / Prebuilt binaries
GitHub Actions (`.github/workflows/bridge.yml`) build cho mọi OS. Vào tab *Actions* → lần chạy
*bridge* mới nhất → *Artifacts*:

| Artifact | Dùng cho |
|---|---|
| `aiq-bridge-windows-x64.exe` | Windows 10/11 x64 |
| `aiq-bridge-macos-universal` | macOS 11+ (Apple Silicon và Intel). Có thêm `-macos-arm64`, `-macos-x64` |
| `aiq-bridge-linux-x64` | Linux x64 glibc, headless |
| `aiq-bridge-linux-x64-musl` | Linux x64 tĩnh hoàn toàn (chạy trên mọi distro, kể cả Alpine), headless |
| `aiq-bridge-linux-x64-tray` | Linux x64 desktop có icon khay (cần GTK3 + libayatana-appindicator3) |

File tải về từ Actions nằm trong zip và mất quyền chạy. Trên macOS/Linux, sau khi giải nén hãy chạy
`chmod +x aiq-bridge-*`.

## Build từ mã nguồn
Cần Rust stable ≥ 1.88 (edition 2024, let-chains). TLS dùng rustls + webpki-roots, không cần OpenSSL.
```sh
cd bridge/rust
cargo build --release          # -> target/release/aiq-bridge(.exe)
cargo test --release           # unit test
```

| OS | Lệnh | Ghi chú |
|---|---|---|
| Windows | `cargo build --release` | Toolchain MSVC. CRT liên kết tĩnh qua `.cargo/config.toml`, không cần VC++ redist |
| macOS | `cargo build --release` | Cần Xcode Command Line Tools (`xcode-select --install`). Universal: build `--target aarch64-apple-darwin` và `--target x86_64-apple-darwin`, rồi `lipo -create -output aiq-bridge a b` |
| Linux headless | `cargo build --release` | Chỉ cần gcc/cc, không phụ thuộc thư viện hệ thống |
| Linux tray | `sudo apt install libgtk-3-dev libxdo-dev libayatana-appindicator3-dev` rồi `cargo build --release --features tray` | Fedora: `gtk3-devel libxdo-devel libayatana-appindicator-gtk3-devel`. Arch: `gtk3 xdotool libayatana-appindicator` |
| Linux tĩnh (musl) | `sudo apt install musl-tools`, `rustup target add x86_64-unknown-linux-musl`, `cargo build --release --target x86_64-unknown-linux-musl` | Chỉ bản headless |

## Cấu hình chung / Configuration (mọi OS)
File `config.toml` và các biến môi trường giống nhau trên mọi OS. Bridge đọc lại file mỗi chu kỳ nên
sửa xong không cần khởi động lại. File được tạo khi bấm *Open config file* trong menu (hoặc tự tạo bằng tay):
```toml
device = "http://192.168.1.50"
api_key = ""
interval = 120
only = ""          # "", "claude" hoặc "codex"
warn_pct = 75
crit_pct = 90
# claude_creds = "/đường/dẫn/.credentials.json"
# codex_auth   = "/đường/dẫn/auth.json"
```
Thứ tự ưu tiên: tham số dòng lệnh > biến môi trường (`AIQ_DEVICE`, `AIQ_API_KEY`, `AIQ_INTERVAL`,
`AIQ_CLAUDE_CREDS`, `AIQ_CODEX_AUTH`) > config.toml > mặc định.

| OS | config.toml | Log |
|---|---|---|
| Windows | `%APPDATA%\aiq-bridge\config.toml` | `%APPDATA%\aiq-bridge\bridge.log` |
| macOS | `~/Library/Application Support/aiq-bridge/config.toml` | `~/Library/Logs/aiq-bridge.log` (xem bằng Console.app) |
| Linux | `$XDG_CONFIG_HOME/aiq-bridge/config.toml` (mặc định `~/.config/...`) | `$XDG_STATE_HOME/aiq-bridge/bridge.log` (mặc định `~/.local/state/...`) |

Log tối đa 512 KB, xoay vòng sang `.1`, không chứa token. Trên macOS/Linux log cũng được in ra stderr
(terminal, `journalctl` hoặc log của launchd).

### Thông tin đăng nhập được tìm ở đâu / Where credentials are read from
Thứ tự tìm (dừng ở chỗ đầu tiên có dữ liệu):

1. `--claude-creds` / `--codex-auth`, biến môi trường `AIQ_CLAUDE_CREDS` / `AIQ_CODEX_AUTH`, hoặc config.toml.
2. `$CLAUDE_CONFIG_DIR/.credentials.json` / `$CODEX_HOME/auth.json`.
3. **Chỉ macOS, Claude:** login Keychain, mục `Claude Code-credentials` (Claude Code trên macOS lưu
   token ở đây chứ không phải trong file). Bridge gọi
   `/usr/bin/security find-generic-password -s "Claude Code-credentials" -w`.
4. `~/.claude/.credentials.json` / `~/.codex/auth.json`.
5. **Chỉ WSL:** `/mnt/c/Users/*/.claude/.credentials.json` / `/mnt/c/Users/*/.codex/auth.json`
   (dùng file đăng nhập phía Windows khi trong WSL chưa đăng nhập).

Chế độ lưu bằng keyring của Codex (`cli_auth_credentials_store = "keyring"`) không được hỗ trợ; hãy dùng
chế độ file mặc định.

## Windows
- **Nhấp đúp `aiq-bridge.exe`** (không tham số) → chạy ẩn trong khay hệ thống. Icon là vòng tròn đo %:
  xanh < 75 %, cam ≥ 75 %, đỏ ≥ 90 %, xám = chưa có dữ liệu. Rê chuột lên icon để xem
  `Claude 5h 24% / 7d 23% | Codex 5h 29% / 7d 10%`. Nhấp đúp icon để mở dashboard.
- **Menu chuột phải:** *Open dashboard*, *Refresh now*, *Run at login* (bật/tắt khởi động cùng Windows
  qua `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`), *Open config file*, *Open log file*, *Quit*.
- Chỉ chạy **một** bản tray tại một thời điểm. Lần mở thứ hai sẽ tự thoát.

Chạy từ terminal: exe tự gắn vào console cha.
```powershell
.\aiq-bridge.exe --once --dry-run          # xem JSON, không gửi
.\aiq-bridge.exe --once -v --device http://192.168.1.50 --api-key mysecret
.\aiq-bridge.exe --console --device http://192.168.1.50   # chạy vòng lặp trong console
.\aiq-bridge.exe --help
```
Vì là ứng dụng GUI, PowerShell/cmd không chờ exe chạy xong. Nếu cần lấy exit code, dùng
`Start-Process .\aiq-bridge.exe -ArgumentList '--once' -Wait -NoNewWindow -PassThru`, hoặc pipe kết quả:
`.\aiq-bridge.exe --once --dry-run | Out-Host`.

**Tự chạy khi đăng nhập:** cách đơn giản nhất là bật **Run at login** trong menu tray
(`--install-service` / `--uninstall-service` làm việc tương tự từ dòng lệnh). Hoặc đăng ký Task Scheduler
(không cần quyền admin, tự khởi động lại nếu exe bị tắt):
```powershell
powershell -ExecutionPolicy Bypass -File bridge\install_task_windows.ps1 -Device http://192.168.1.50 -ApiKey mysecret
Start-ScheduledTask -TaskName "AIQ Usage Bridge"      # chạy ngay / start now
powershell -ExecutionPolicy Bypass -File bridge\install_task_windows.ps1 -Uninstall   # gỡ / remove
```
Script tìm exe ở `bridge\aiq-bridge.exe` hoặc `bridge\rust\target\release\aiq-bridge.exe` (hoặc `-Exe PATH`).
API key được lưu vào biến môi trường người dùng `AIQ_API_KEY`, không nằm trong dòng lệnh của task.
Chỉ dùng một trong hai cách.

## macOS
```sh
chmod +x aiq-bridge-macos-universal
mv aiq-bridge-macos-universal /usr/local/bin/aiq-bridge     # hoặc ~/bin, tuỳ bạn
xattr -d com.apple.quarantine /usr/local/bin/aiq-bridge 2>/dev/null   # file tải từ web chưa được ký
aiq-bridge --once --dry-run          # thử trước
aiq-bridge &                         # chạy icon trên thanh menu
```
- Không tham số → icon vòng tròn % trên **thanh menu**, bên cạnh là số % cao nhất. App không hiện ở
  Dock. Bấm vào icon để mở menu: dòng trạng thái Claude / Codex / Device, rồi *Open dashboard*,
  *Refresh now*, *Run at login*, *Open config file* (mở bằng TextEdit), *Open log file*, *Quit*.
- **Keychain:** lần đầu bridge đọc mục `Claude Code-credentials` (qua công cụ hệ thống
  `/usr/bin/security`), macOS sẽ hỏi
  *"security wants to use your confidential information stored in "Claude Code-credentials" in your keychain"*.
  Nhập mật khẩu đăng nhập rồi bấm **Always Allow** (Luôn cho phép) để không bị hỏi lại mỗi 2 phút
  (bấm *Allow* thì mỗi chu kỳ sẽ hỏi lại). Lưu ý: *Always Allow* cho phép lệnh `security` đọc mục này mà không
  hỏi nữa. Nếu không muốn vậy, bấm *Deny* và trỏ `claude_creds` tới một file credentials. Nếu bấm *Deny* hoặc
  không trả lời trong 2 phút, bridge chuyển sang `~/.claude/.credentials.json` (nếu có). Khi Claude Code
  đăng nhập lại và tạo lại mục Keychain, macOS có thể hỏi lại một lần.
- **Run at login** (menu) ghi `~/Library/LaunchAgents/local.aiq.bridge.plist` (`RunAtLoad`), chạy bản
  menu bar lúc đăng nhập. Bỏ tick để xoá.
- **Headless / không cần icon:** `aiq-bridge --install-service` ghi LaunchAgent chạy
  `aiq-bridge --console` (`KeepAlive`, tự khởi động lại) rồi nạp bằng `launchctl bootstrap gui/$UID`.
  Gỡ: `aiq-bridge --uninstall-service`. Kiểm tra: `launchctl print gui/$UID/local.aiq.bridge`.
  Chỉ dùng một trong hai cách (menu *Run at login* hoặc service).
- Nếu chuyển file exe đi chỗ khác, hãy bật lại *Run at login* / chạy lại `--install-service` để
  đường dẫn trong plist được cập nhật.

## Linux
**Bản headless (mặc định, không phụ thuộc thư viện):**
```sh
chmod +x aiq-bridge-linux-x64            # hoặc -musl
install -m755 aiq-bridge-linux-x64 ~/.local/bin/aiq-bridge
aiq-bridge --once --dry-run              # thử trước
aiq-bridge --install-service --device http://192.168.1.50   # xem chú ý bên dưới
```
- Không tham số → chạy vòng lặp trong console (giống `--console`).
- `--install-service` ghi systemd user unit `~/.config/systemd/user/aiq-bridge.service`
  (`ExecStart=aiq-bridge --console`, `Restart=always`) rồi chạy và in ra
  `systemctl --user daemon-reload` và `systemctl --user enable --now aiq-bridge.service`.
  Xem log: `journalctl --user -u aiq-bridge -f`. Gỡ: `aiq-bridge --uninstall-service`.
  Các tham số như `--device` **không** được ghi vào unit; hãy đặt chúng trong
  `~/.config/aiq-bridge/config.toml` (hoặc `systemctl --user edit aiq-bridge` để thêm `Environment=AIQ_DEVICE=...`).
- Muốn service chạy cả khi chưa đăng nhập (máy chủ, Raspberry Pi):
  `sudo loginctl enable-linger $USER`.
- Không có systemd (WSL cũ, container...): `--install-service` báo lỗi và gợi ý chạy
  `aiq-bridge --console &` từ shell profile.

**Bản tray (`--features tray` / artifact `aiq-bridge-linux-x64-tray`):**
- Cần thư viện runtime: `libgtk-3-0`, `libayatana-appindicator3-1` (hoặc `libappindicator3-1`), `libxdo3`.
- Không tham số → icon AppIndicator / StatusNotifier. Nhãn cạnh icon là % cao nhất; menu có dòng
  trạng thái Claude / Codex / Device (Linux không hỗ trợ tooltip), cùng các mục như Windows.
  *Run at login* ghi `~/.config/autostart/aiq-bridge.desktop`.
- GNOME cần extension *AppIndicator and KStatusNotifierItem Support* (Ubuntu đã bật sẵn).
  KDE, XFCE, Cinnamon, MATE hỗ trợ sẵn.
- Không có màn hình (SSH, `DISPLAY` trống): bản tray tự chuyển sang vòng lặp console.

**WSL:** bản headless chạy được trong WSL. Nếu chưa đăng nhập Claude/Codex trong WSL, bridge tự dùng
file đăng nhập phía Windows (`/mnt/c/Users/*/...`). Cách đơn giản hơn là chạy `aiq-bridge.exe` trên Windows.

## Tham số dòng lệnh / Flags
| Tham số / Flag | Ý nghĩa / Meaning |
|---|---|
| `--device URL` | Địa chỉ ESP32 (env `AIQ_DEVICE`). Mặc định thử `http://aiq.local` |
| `--api-key KEY` | Gửi header `X-API-Key` (env `AIQ_API_KEY`) |
| `--interval 120` | Chu kỳ, giây (tối thiểu 30; nên ≥120 vì Claude dễ trả 429) |
| `--once` | Chạy 1 lần rồi thoát (exit code 1 nếu có lỗi) |
| `--dry-run` | In JSON đã chuẩn hoá, không gửi |
| `--only claude\|codex` | Chỉ một nhà cung cấp |
| `--console` | Chạy vòng lặp trong console thay vì khay hệ thống |
| `--install-service` / `--uninstall-service` | Tự chạy khi đăng nhập: Windows HKCU Run, macOS LaunchAgent, Linux systemd user unit |
| `--config PATH` | File cấu hình khác |
| `--claude-creds PATH` | File `.credentials.json` (env `AIQ_CLAUDE_CREDS`) |
| `--codex-auth PATH` | File `auth.json` (env `AIQ_CODEX_AUTH`) |
| `--log-file PATH` | File log khác |
| `-v` / `-vv` | Log info / debug (token chỉ hiện 6 ký tự đầu) |

Khi lỗi (hết hạn token, mạng, 429...), bridge gửi `{"provider":"claude","error":"..."}`, chỉ có 2 trường.
Thiết bị giữ số liệu cũ và hiện dòng lỗi. Nếu thiết bị đang tắt, bridge ghi cảnh báo rồi thử lại ở
chu kỳ sau; khi gọi API lỗi liên tiếp, chu kỳ giãn dần (×2, tối đa 15 phút).

## Thử không cần phần cứng / Test without hardware
`tools/mock_server.py` giả lập thiết bị (nhận `POST /api/push`, phục vụ WebUI):
```sh
python tools/mock_server.py --port 8080 --api-key test
aiq-bridge --once -v --device http://127.0.0.1:8080 --api-key test     # Windows: thêm | Out-Host
```

## Dữ liệu gửi đi / Pushed payload (contract §7)
```json
{"provider":"claude","plan":"pro","five_hour":{"pct":24.3,"reset":1796446200},
 "seven_day":{"pct":23.0,"reset":1796850000},"extra":[],"error":""}
{"provider":"codex","plan":"plus","five_hour":{"pct":29.0,"reset":1796446376},
 "seven_day":{"pct":10.0,"reset":1796888387},
 "extra":[{"label":"Credits","pct":-1.0,"reset":0,"text":"0"}],"error":""}
```
`pct` = 0..100 (-1 = không rõ), `reset` = epoch giây UTC (0 = không rõ). Claude chỉ có thêm
`7d Opus`, `7d Sonnet` khi API trả về các mục này (gói Pro thường là `null`), và `Extra usage`
khi đã bật mua thêm.

## Mã nguồn / Source layout (`bridge/rust/src`)
| File | Nội dung |
|---|---|
| `main.rs` | Phân tích tham số, chọn tray hoặc console |
| `bridge.rs` | Đọc credentials, gọi API, đẩy sang thiết bị, backoff |
| `normalize.rs` | Chuẩn hoá JSON theo contract §7 |
| `settings.rs` | Tham số, biến môi trường, config.toml |
| `tray.rs` | `TrayApp` dùng chung (menu, icon, luồng worker) + vòng lặp sự kiện riêng mỗi OS |
| `platform/{windows,macos,linux,unix}.rs` | Trait `Platform`: thư mục config/log, mở URL/file, autostart, service, Keychain, WSL |

## Multiple accounts

Create the accounts in the device WebUI first (up to six). Copy each stable **account ID** from
the Bridge tab. Add one literal, single-quoted line per credential file to `config.toml`:

```toml
account = 'claude|work|C:\Users\me\.claude-work\.credentials.json'
account = 'claude|personal|C:\Users\me\.claude-personal\.credentials.json'
account = 'codex|home|C:\Users\me\.codex-home\auth.json'
```

IDs must match `[a-z0-9_-]{1,12}` and be unique. The provider must match the device account.
These repeated lines are the bridge's simple config format; generic TOML parsers may reject
repeated keys. An explicit list **replaces** the two default accounts. With no `account` lines,
the existing `claude_creds` / `codex_auth` discovery and IDs `claude` / `codex` stay unchanged.
`--only claude` / `--only codex` filter either list. Repeatable CLI flags replace the config list:

```powershell
aiq-bridge --account 'claude|work|C:\Users\me\.claude-work\.credentials.json' --account 'codex|home|C:\Users\me\.codex-home\auth.json'
```

Run each CLI with its own configuration directory, in separate terminals. PowerShell examples:

```powershell
$env:CLAUDE_CONFIG_DIR = "$env:USERPROFILE\.claude-work"
claude auth login
claude
# In another terminal, use .claude-personal instead for the other Claude login.

$env:CODEX_HOME = "$env:USERPROFILE\.codex-home"
codex login
codex
# In another terminal, use .codex-work for another Codex login.
```

On macOS/Linux, set the variable for **every** invocation, e.g.
`CLAUDE_CONFIG_DIR="$HOME/.claude-work" claude` or `CODEX_HOME="$HOME/.codex-home" codex`;
use the same directory when logging in. Point each bridge line at that directory's
`.credentials.json` (Claude) or `auth.json` (Codex). Use absolute paths: `~` and environment
variables in bridge config paths are not expanded. Some Claude installations use the macOS
Keychain rather than a JSON file; explicit accounts require an actual credential file, while the
legacy default still supports Keychain discovery. The bridge reads existing files; it does not
create separate CLI sessions or refresh tokens. Keep each CLI active so it can refresh its own login.

The tray menu lists every account's 5h/7d usage; its color follows the highest known usage.
For long lists, the Windows tooltip shows all IDs and the maximum usage to fit the native
127-character limit; open the menu for full account values. Fetch failures back off independently
per account ID, so one failing login does not slow healthy accounts. Fix malformed/duplicate
account configuration before polling resumes; the bridge logs the error rather than pushing defaults.

## English quick reference
- **Windows:** run `aiq-bridge.exe` (tray). Toggle *Run at login* in the menu, or use
  `install_task_windows.ps1`. Config/log: `%APPDATA%\aiq-bridge\`.
- **macOS:** `chmod +x`, remove the quarantine attribute, run `aiq-bridge` (menu-bar item, no Dock icon).
  On the first Keychain prompt ("security wants to use ... Claude Code-credentials"), enter your
  password and click **Always Allow** (this lets `/usr/bin/security` read that item without asking again). *Run at login* writes `~/Library/LaunchAgents/local.aiq.bridge.plist`. For headless
  use, run `aiq-bridge --install-service` (a KeepAlive LaunchAgent running `--console`).
  Config: `~/Library/Application Support/aiq-bridge/config.toml`; log: `~/Library/Logs/aiq-bridge.log`.
- **Linux:** the default build is headless with no system dependencies; with no arguments it runs the
  console loop. `aiq-bridge --install-service` installs and enables a systemd user unit
  (`journalctl --user -u aiq-bridge -f`). To get the tray, build with `--features tray` (apt:
  `libgtk-3-dev libxdo-dev libayatana-appindicator3-dev`); *Run at login* then writes an XDG autostart
  entry. Config: `~/.config/aiq-bridge/config.toml`; log: `~/.local/state/aiq-bridge/bridge.log`.
  Under WSL, the Windows-side credential files are used as a fallback.
- Tokens never leave the official endpoints, are never logged (only the first 6 characters at `-vv`),
  and are never refreshed.
