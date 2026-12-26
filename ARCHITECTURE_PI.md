# Kiến trúc hiện hành — Raspberry Pi là trạm điều phối

Tài liệu này mô tả kiến trúc đang được dùng. Các chương trình QR thử nghiệm
và tài liệu kiến trúc cũ đã được tách khỏi thư mục vận hành; xem `README.md`
để cài đặt hệ thống hiện tại.

## Luồng dữ liệu chính

```text
Camera OV5647
    │ quét QR A / B / C
    ▼
Raspberry Pi: camera_service.py
    │ HTTPS JSON: kiểm tra kho qua Google Apps Script Web App
    │ tạo order_id duy nhất
    ▼
ESP32: POST /qr
    { mode: "auto", position: "A", order_id: "..." }
    │ chạy đến kho, thao tác servo, quay về trạm
    ▼
Raspberry Pi: POST /delivery-complete
    { order_id: "...", position: "A", event: "mission_completed" }
    │ xác thực đơn đang chờ
    ▼
Google Apps Script Web App
    │ ghi order_id vào DeliveryLog, sau đó tăng số lượng kho
    ▼
Google Sheets: tăng Số lượng của kho A thêm 1
    │
    ▼
Electron dashboard: đọc trạng thái qua Raspberry Pi
```

ESP32 không kết nối Google Sheets và không có khóa Google. Raspberry Pi là
thành phần duy nhất được phép tạo đơn; Google Apps Script là thành phần duy
nhất được phép ghi Google Sheet. Pi chỉ giữ một token API trong biến môi
trường, không giữ khóa Service Account.

## Quy tắc tồn kho

Sheet `Inventory` có ba cột bắt buộc:

| Kho | Số lượng | Sức chứa |
| --- | ---: | ---: |
| A | 0 | 10 |
| B | 0 | 10 |
| C | 0 | 10 |

1. Khi camera đọc QR, Pi kiểm tra `Số lượng < Sức chứa`.
2. Nếu kho đầy, Pi dừng quét và gửi `pause` đến ESP32. Pi kiểm tra lại Sheet
   qua Web App theo `poll_interval_seconds` (mặc định 5 giây).
3. Khi người vận hành giảm số lượng trong Sheet xuống dưới sức chứa, Pi gửi
   `resume` và tiếp tục quét.
4. Khi xe nhận QR, Sheet **chưa tăng**.
5. Sheet chỉ tăng một đơn vị sau callback `delivery-complete` có `order_id`
   khớp với đơn đang chờ. Web App lưu `order_id` vào `DeliveryLog`, nên callback
   gửi lại không cộng trùng.

## Trạng thái đơn hàng

Pi lưu đơn đang chờ ở `python_service/orders_state.json` để chịu được việc
khởi động lại dịch vụ. ESP32 lưu callback chưa được Pi xác nhận trong flash.

```text
Không có đơn
  └─ QR hợp lệ + kho còn chỗ ─► Đơn đang giao
       └─ ESP32 báo đúng order_id ─► Đã ghi Sheet ─► Không có đơn
```

Một QR mới bị bỏ qua khi còn đơn đang giao. Cùng QR phải rời khỏi khung hình
rồi mới được chấp nhận lại để tránh tạo đơn trùng.

## API nội bộ

### Pi cung cấp cho giao diện

| Endpoint | Ý nghĩa |
| --- | --- |
| `GET /health` | Camera, mode, QR gần nhất, trạng thái pause, đơn đang chờ |
| `GET /inventory` | A/B/C và số lượng/sức chứa trong một lần gọi Web App |
| `POST /set_mode` | `{"mode":"auto"}` hoặc `{"mode":"manual"}` |
| `POST /command` | Chỉ `up`, `down`, `stop` ở MANUAL |
| `GET /frame` | JPEG preview mới nhất của camera |

### Pi gửi ESP32

```json
{"mode":"auto","position":"A","order_id":"b2b0..."}
```

Hoặc `{"mode":"auto","position":"pause"}` và `resume`. Những lệnh này
không được thay bằng A/B/C từ giao diện vì sẽ thiếu `order_id`.

### ESP32 gửi Pi

```json
{"order_id":"b2b0...","position":"A","event":"mission_completed"}
```

ESP32 chỉ xóa callback khỏi flash sau khi Pi trả HTTP `2xx`; nếu lỗi mạng,
nó thử lại sau 5 giây.

## Electron dashboard

Electron gọi Pi qua `PY_SERVICE_URL`:

```powershell
$env:PY_SERVICE_URL = 'http://<PI_IP>:5000'
npm start
```

Nếu Electron chạy trên Pi, có thể giữ giá trị mặc định
`http://127.0.0.1:5000`. Giao diện không đọc/ghi `counts.json`; nó chỉ hiển
thị dữ liệu Pi trả về từ Google Sheets qua Apps Script. Logo và tên tác giả/nhóm thực hiện
được lưu cục bộ trên máy chạy giao diện.

## An toàn vận hành

- Không chuyển sang MANUAL khi một đơn đang giao; việc đó có thể làm mất
  callback hoàn tất. Đợi xe về, hoặc dùng quy trình bảo trì có kiểm soát.
- Lệnh `stop` là lệnh an toàn; `resume` do kho trống không được phép tự hủy
  lệnh dừng khẩn cấp.
- Route hiện nhận biết điểm đến/trạm về bằng mất line liên tục. Cần thử kỹ với
  sa bàn thật; marker/cảm biến xác nhận riêng cho kho và trạm về sẽ an toàn
  hơn trước khi dùng dữ liệu Sheet làm số liệu kho chính thức.
- Cố định IP Pi/ESP32 bằng DHCP reservation hoặc cập nhật lại
  `ESP32_URL` và `PI_DELIVERY_COMPLETE_URL` khi địa chỉ thay đổi.
