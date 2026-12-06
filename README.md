# AIQ-Dash — ESP32 CYD 3.5" AI Quota + Weather

Firmware cho mạch **ESP32-3248S035** (CYD 3.5", ST7796 480x320): hiển thị thời tiết (Open-Meteo) và
mức sử dụng **Claude Code** + **OpenAI Codex** (giới hạn 5 giờ, 7 ngày, Opus/Sonnet, credits),
token theo ngày (Codex), thông tin gói cước (Claude), WebUI cấu hình song ngữ VI/EN.

## Ảnh chụp

**Màn hình TFT 480x320** (chụp trực tiếp từ GRAM của ST7796 trên board thật). Giao diện tối / sáng:

| Tối | Sáng |
|---|---|
| ![TFT tổng quan - tối](docs/images/tft-dark-overview.png) | ![TFT tổng quan - sáng](docs/images/tft-light-overview.png) |
| ![TFT Claude - tối](docs/images/tft-dark-claude.png) | ![TFT Claude - sáng](docs/images/tft-light-claude.png) |
| ![TFT Codex - tối](docs/images/tft-dark-codex.png) | ![TFT Codex - sáng](docs/images/tft-light-codex.png) |
| ![TFT thời tiết - tối](docs/images/tft-dark-weather.png) | ![TFT thời tiết - sáng](docs/images/tft-light-weather.png) |

Chụp lại màn hình (board cắm USB, không reset board; cần `pip install pyserial pillow`):

```bash
python tools/screenshot.py --port COM7 --theme dark --prefix tft-dark --pages 0 1 2 3 --names overview claude codex weather
python tools/screenshot.py --port COM7 --theme light --prefix tft-light --pages 0 1 2 3 --names overview claude codex weather --restore-theme auto
```

Firmware nhận lệnh serial (115200): `shot` — gửi ảnh RGB888 ở 921600 baud, `page <n>` — chuyển ngay sang trang n,
`theme dark|light|auto` — đổi giao diện TFT tạm thời (không lưu, khởi động lại sẽ về cài đặt đã lưu).

**WebUI — Tổng quan** (ảnh chụp từ `tools/mock_server.py`, dữ liệu giả lập). Giao diện tối / sáng:

![WebUI tổng quan - tối](docs/images/webui-dark.jpg)

![WebUI tổng quan - sáng](docs/images/webui-light.jpg)

## Build & nạp

```bash
pip install platformio
pio run -e cyd35r -t upload     # bản cảm ứng điện trở (XPT2046) — mặc định
pio run -e cyd35c -t upload     # bản cảm ứng điện dung (GT911)
pio device monitor
```

WebUI (thư mục `web/`) được tự động nén gzip và nhúng vào firmware khi build (`tools/embed_web.py`).
Xem trước WebUI không cần mạch: `python tools/mock_server.py` rồi mở http://127.0.0.1:8080.

## Cập nhật OTA (qua WiFi)

1. Lần đầu nạp bằng USB (`pio run -e cyd35r -t upload`) — bảng phân vùng OTA chỉ ghi được qua USB. Cấu hình trong NVS được giữ.
2. `pio run -e cyd35r`, rồi WebUI → đăng nhập → **Hệ thống** → *Cập nhật firmware*: chọn `.pio/build/cyd35r/firmware.bin`, bấm *Tải lên & cập nhật*.
   Hoặc dòng lệnh (lấy token rồi tải lên):
   `curl -X POST -H "X-Password: <MẬT KHẨU>" http://aiq.local/api/login`
   `curl -H "X-Session: <TOKEN>" -F "firmware=@.pio/build/cyd35r/firmware.bin" http://aiq.local/api/ota`

Chọn đúng env (`cyd35r` / `cyd35c`). Firmware mới được xác nhận sau 30 s chạy ổn; nếu crash/reset trước đó,
mạch tự quay về bản cũ. API dùng HTTP thường — chỉ cập nhật trong mạng tin cậy.

## Đăng nhập WebUI

Chưa đăng nhập chỉ xem được **Tổng quan**; Cài đặt, Bridge, Hệ thống (gồm cả OTA) cần đăng nhập.
Lần đầu WebUI yêu cầu tạo mật khẩu. Quên mật khẩu: màn hình mạch → trang System → **Reset pwd** (chạm 2 lần).
Khóa API (tùy chọn) chỉ dùng cho bridge (`/api/push`).

## Lần đầu sử dụng

1. Mạch phát WiFi mở `AIQ-Setup-XXXX` → kết nối (hoặc quét QR trên màn hình) → mở http://192.168.4.1.
2. Tạo mật khẩu đăng nhập, rồi ở tab **Cài đặt**: chọn WiFi, múi giờ, thành phố (tìm kiếm), ngưỡng cảnh báo → **Lưu** → **Khởi động lại**.
3. Sau đó truy cập WebUI qua IP hiển thị trên màn hình (trang System) hoặc http://aiq.local.

## Lấy dữ liệu Claude / Codex

**Chế độ device — mạch tự đăng nhập (không cần PC):** WebUI → Cài đặt → chế độ
"Thiết bị tự đăng nhập". Mạch giữ phiên OAuth riêng và tự làm mới token, không ảnh hưởng CLI trên PC.
- Codex: bấm "Đăng nhập bằng mã thiết bị" → mở link/quét QR (cũng hiện trên màn hình mạch) → nhập mã.
- Claude: bấm "Bắt đầu đăng nhập Claude" → đăng nhập ở trang mở ra → dán mã Anthropic hiển thị vào WebUI.
  Tab "Token dài hạn" (`claude setup-token`) là thử nghiệm — token này thường thiếu quyền đọc usage.
Lưu ý: dùng endpoint/OAuth client không chính thức của Claude Code / Codex CLI; token lưu trong NVS
không mã hoá. Chi tiết: [docs/USAGE_APIS.md](docs/USAGE_APIS.md) §7.

**Chế độ push (khuyên dùng):** chạy `aiq-bridge` trên máy (Windows/macOS/Linux) đã đăng nhập Claude Code / Codex CLI. Bridge đọc
token cục bộ (`~/.claude/.credentials.json`, `~/.codex/auth.json`), gọi API usage và đẩy lên mạch:

`cd bridge/rust && cargo build --release` → `aiq-bridge` (Windows / macOS / Linux, 1 file, không cần OpenSSL).
- Windows / macOS: icon khay / thanh menu (hiện % 5h/7d, màu theo ngưỡng), menu có "Run at login".
- Linux: mặc định chạy nền (`aiq-bridge --install-service` → systemd user service);
  bản có icon khay: `cargo build --release --features tray` (cần GTK3 + appindicator).
Cấu hình `config.toml` (`device`, `api_key`, `interval`) ở thư mục cấu hình của từng OS — xem
[bridge/README.md](bridge/README.md). Windows còn có `bridge/install_task_windows.ps1` (Task Scheduler). Chi tiết: [bridge/README.md](bridge/README.md).
Bridge không làm mới token (tránh đăng xuất CLI) — các CLI tự làm mới khi bạn dùng chúng.

**Chế độ direct:** dán access token vào WebUI, mạch tự gọi API. Token Claude hết hạn sau vài giờ,
nên chỉ dùng để thử. Chi tiết API: [docs/USAGE_APIS.md](docs/USAGE_APIS.md).

## Multiple accounts

Tối đa **2 tài khoản** Claude/Codex (giới hạn để dành RAM cho TLS). WebUI → **Cài đặt → Tài khoản** để thêm, đặt nhãn ASCII
(16 ký tự), bật/tắt, đổi chế độ, đăng nhập từng tài khoản, sắp xếp lên/xuống hoặc xóa; bấm **Lưu**.
TFT có trang riêng cho mỗi tài khoản đang bật. Overview luân phiên theo cặp; vuốt dọc để đổi cặp,
chạm để tạm dừng 30 giây. Chỉnh **Luân phiên tài khoản trên tổng quan** và thời gian 3–60 giây
trong cài đặt màn hình. Mỗi tài khoản Codex hiển thị token theo ngày (30 ngày) và tổng trọn đời; mỗi tài khoản Claude hiển thị gói
cước và tỉ lệ dùng 7 ngày theo nguồn. Dữ liệu đọc từ tài khoản, không ghi vào flash, khởi động lại là tải lại.

Với chế độ push, dùng ID trong tab Bridge để thêm các dòng vào cấu hình Rust bridge:

```toml
account = 'claude|work|C:\Users\me\.claude-work\.credentials.json'
account = 'codex|home|C:\Users\me\.codex-home\auth.json'
```

Danh sách này thay thế hai tài khoản mặc định của bridge. Không có dòng `account` thì
`claude_creds` / `codex_auth` vẫn gửi tới ID `claude` / `codex` như trước. Hướng dẫn nhiều phiên CLI:
[bridge/README.md](bridge/README.md#multiple-accounts).

## Màn hình

Overview · mỗi tài khoản đang bật · Weather · System — vuốt trái/phải, chạm chấm trang, nhấn giữ thanh trên
để vào System; tự chuyển trang (tắt được). Tự giảm sáng ban đêm; LED RGB báo xanh/vàng/đỏ theo ngưỡng.

## Hiệu chỉnh trên phần cứng

- Cảm ứng điện trở: giữ ngón tay trên màn hình 1.5 s khi bật nguồn, hoặc **Calibrate touch** trên trang System.
- Sai màu / đảo màu / xoay: thêm build flag `-DLCD_INVERT=true`, `-DLCD_RGB_ORDER=true`,
  `-DTOUCH_OFFSET_ROTATION=n`, `-DLCD_SPI_FREQ_WRITE=...` trong `platformio.ini`.

## Cấu trúc

| Thư mục | Nội dung |
|---|---|
| `src/net/` | WiFi/AP captive portal, NTP, thời tiết, fetch Claude/Codex, token & gói cước |
| `src/web/` | REST API (`/api/status`, `/api/config`, `/api/push`, `/api/detail`, ...) |
| `src/display/`, `src/ui/` | LovyanGFX + LVGL 8, trang tài khoản động, biểu đồ |
| `web/` | WebUI (HTML/CSS/JS thuần, không CDN) |
| `bridge/rust/` | `aiq-bridge` — app Rust (Windows/macOS/Linux) đẩy usage lên mạch |
| `docs/` | `CONTRACT.md` (kiến trúc, API), `USAGE_APIS.md` |
