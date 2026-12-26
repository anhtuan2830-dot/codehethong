# Smart Line — giao diện điều khiển mới

## Sử dụng

### Calib cảm biến dò line

Trong MANUAL, khi xe đứng yên và không có đơn đang giao, bấm **Calib cảm biến**. Đưa cả 6 mắt cảm biến qua nền trắng và vạch đen trong 8 giây đầu, chờ còi kết thúc của ESP32. Firmware hiện tại lưu min/max vào bộ nhớ ESP32. Giao diện/Pi chờ thêm khoảng an toàn tổng cộng 10 giây sau xác nhận lệnh, khóa chuyến mới, servo và đổi chế độ. Dừng xe vẫn dùng được. Đây là cửa sổ chờ, không phải xác nhận chất lượng hoặc kết quả hiệu chuẩn từ robot. Nếu mất phản hồi, Pi giữ khóa tối đa 12 giây để tránh gửi lệnh chồng lên calib có thể đã bắt đầu.

Lệnh từ giao diện: POST Pi `/command` với `position: "calibrate"`. Pi gọi POST ESP32 `/calibrate` cùng host/port lấy từ ESP32_URL. Không gửi lệnh calib trực tiếp từ Electron và không thay đổi Google Sheets. Firmware `esp32_6eye_raspberry` đã hỗ trợ endpoint này, không cần nạp lại nếu đang dùng đúng firmware.

- Chuyển sang **MANUAL**, chọn **Line A / B / C**, rồi nhấn **Bắt đầu chuyến**.
- Chọn line chỉ cập nhật lựa chọn và sơ đồ; chưa làm robot di chuyển.
- Khi robot đang giao, không gửi chuyến mới, đổi chế độ hoặc điều khiển servo. Có thể dùng **Dừng xe** trong manual. Dừng không xóa đơn đang giao.
- Trong **AUTO**, camera Raspberry Pi đọc QR để chọn line. Điều khiển tay bị khóa.
- Sơ đồ là minh họa tuyến, không phải dữ liệu định vị trực tiếp.
- Kho chỉ tăng sau callback hoàn thành từ ESP32; nhật ký hoạt động chỉ lưu trong phiên giao diện hiện tại.

## Cập nhật lên hệ thống đang sử dụng

1. Chép cả `index.html`, `renderer.js`, **`styles.css`** và `main.js` trong `electron_app/` vào thư mục `electron_app/` của ứng dụng Electron hiện có. Giữ nguyên `preload.js`, `package.json`, `node_modules`, runtime Electron và `iconHue.jpg`.
2. Cập nhật `../qr-update/python_service/camera_service.py` vào dịch vụ Raspberry Pi, giữ nguyên `inventory.py`, cấu hình ESP32/Google Sheets và file trạng thái đơn của hệ thống đang chạy. Khởi động lại dịch vụ khi xe đã hoàn thành chuyến.
3. Giữ bridge Electron `window.api` hiện tại. `sendManualCommand(position)` cần chuyển nguyên `A`, `B`, `C`, `up`, `down`, `stop` tới `POST /command` của Pi và phản ánh lỗi HTTP/`ok:false` thành `success:false`. Nếu main/preload có danh sách lệnh cho phép, bổ sung A/B/C vào danh sách đó.
4. Firmware của dự án đích `firmware/esp32_6eye_raspberry/esp32_6eye_raspberry.ino` đã hỗ trợ chuyến A/B/C kèm `order_id`. Pi tạo mã đơn cho cả lựa chọn manual rồi gửi giao thức nhiệm vụ hiện có `{mode: "auto", position: "A", order_id: "..."}` tới ESP32. Không cần sửa firmware để thêm bộ chọn này.

## Chạy trên Raspberry Pi sau khi cập nhật

Chờ xe hoàn thành chuyến rồi đóng giao diện và dừng dịch vụ cũ bằng Ctrl+C trước khi cập nhật. Không chạy hai dịch vụ cùng cổng 5000.

Terminal 1:

```bash
cd /home/pi/smart_line
source .venv/bin/activate
set -a
. python_service/apps_script.env
set +a
python python_service/camera_service.py
```

Terminal 2, trên màn hình desktop Raspberry Pi:

```bash
cd /home/pi/smart_line/electron_app
export ELECTRON_OVERRIDE_DIST_PATH=/home/pi/smart_line/electron_app/electron-runtime-29.4.6
npm start
```

Giữ runtime Electron đã giải nén thành công. Không cần chạy lại `npm install`. Nếu giao diện chạy trên PC khác, đặt `PY_SERVICE_URL=http://<IP-cua-Pi>:5000` trước khi mở Electron. Nhãn kết nối chỉ xác nhận Raspberry Pi, không xác nhận ESP32. Số kho lấy từ API thật; không có dữ liệu thì hiển thị dấu —.

Bridge còn sử dụng `switchMode`, `getConfig`, `getHealth`, `getCounts` như giao diện trước. `getConfig` hỗ trợ `frameUrl`, `disableManual`, `disableCounting`. Chế độ và chuyến hiện tại lấy từ health của Pi.

Mở trực tiếp `electron_app/index.html` trong trình duyệt để xem bố cục. Khi không có bridge Electron, giao diện hiển thị trạng thái xem trước và khóa lệnh điều khiển, không giả lập kết nối hoặc số lượng kho.

## Kiểm tra

- `python ../qr-update/verify_manual.py`: logic handler thực, thay framework/kho/HTTP bằng fake; kiểm tra A/B/C, mã đơn, lưu trạng thái, callback đúng một lần, kho đầy, lỗi mạng, lệnh đồng thời và khóa chế độ/servo.
- `python ../qr-update/verify_qr.py`: hồi quy các định dạng QR.
- `node tests/verify-ui.cjs`: cần package Playwright và Chrome. Kiểm tra thao tác thật trên DOM với bridge giả lập, trạng thái lỗi/mất mạng và 7 chiều rộng màn hình.
- `node tests/verify-ipc.cjs`: kiểm tra main Electron với transport giả lập, payload chuyển đến Pi, đọc tồn kho và phản ánh lỗi.
- `preview.png` là ảnh giao diện khi mở độc lập. `tests/dashboard-test.png` và `tests/mobile-test.png` dùng dữ liệu giả lập từ kiểm thử.

Giao diện đã được ghép với main/preload của dự án đích. Kiểm thử dùng bridge/transport/kho giả lập; chưa thử trên robot thật. Các kiểm tra này không thay thế kiểm tra tích hợp trên Pi/ESP32 và Google Sheets.
