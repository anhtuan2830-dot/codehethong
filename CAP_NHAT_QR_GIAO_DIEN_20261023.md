# Cập nhật QR và giao diện HUET — 23/10/2026

Áp dụng cho CẢ HAI bản: smart_line (cũ) và smart_line_qr_count (mới).

## Giao diện

- Thay biểu tượng S và chữ Smart Line ở góc trái bằng ảnh iconHue.jpg HUET đã có
  trong dự án, kèm Đại học Huế / Khoa Kỹ thuật và Công nghệ. Không vẽ lại logo.
- Cam–trắng chủ đạo, màu chữ nâu đậm, nút dừng vẫn đỏ để dễ nhận biết.
- Tăng cỡ chữ nền từ 14 lên 16 px; số tồn kho khoảng 46 px; nút/chú thích lớn hơn.
  Có bố cục thích ứng cho màn hình nhỏ, không ép phóng toàn trang gây tràn.
- Giữ camera, chế độ AUTO/MANUAL, chọn A/B/C, servo, calib, thống kê, tác giả và GVHD.
- Nút Đổi logo ở cuối trang thay đồng thời logo cuối trang và góc trái.

## Hai cách cộng kho vẫn khác nhau

| Bản | Khi nào cộng kho? | Firmware đi kèm |
|---|---|---|
| smart_line | ESP32 báo hoàn thành đúng mã đơn, Pi ghi Sheets thành công | esp32_6eye_raspberry, có callback |
| smart_line_qr_count | Khi quét QR hợp lệ, trước khi gửi lệnh cho xe | esp32_6eye_qr_count, không callback |

Không trộn firmware hai bản. Cập nhật giao diện/nhận dạng này KHÔNG sửa firmware.
Nếu đang vận hành đúng một bản, không cần nạp lại chỉ để cập nhật giao diện.

## Tối ưu QR ở cả hai bản

- Quét toàn khung, pyzbar QR-only và OpenCV dự phòng, các nhánh xử lý ảnh giới hạn.
- Giữ độ ổn định 0,3 giây với dung sai đọc hụt ngắn; yêu cầu mã rời ảnh 1,5 giây
  trước lượt mới, không đếm liên tục một nhãn đang giữ nguyên trước camera.
- Camera vẫn trả ảnh khi kho đầy, khi chờ kiểm tra kho hoặc ghi Google; xử lý
  mạng trong worker riêng. Picamera2 được close() khi dừng và có thử mở lại khi lỗi.
- Bản cũ VẪN giữ pending_order đến khi có callback hợp lệ; không ghi kho lúc quét.
  Đọc snapshot trạng thái không giữ camera chờ khóa đang ghi Sheets.
- Nút Dừng xe có thể gửi cả trong AUTO. Dừng không hủy đơn hoặc sửa tồn kho.

## Sao chép lên Pi bằng PowerShell trên laptop

Đóng Electron và dừng chương trình Python trên Pi bằng Ctrl+C trước khi cập nhật.
Không ngắt một chuyến thực tế đang chạy; hoàn tất/đối soát trước.
Thay IP ví dụ nếu Pi đổi địa chỉ. KHÔNG chép đè config.json, apps_script.env,
orders_state.json hoặc scan_dispatch_state.json.

### Cập nhật bản cũ

```powershell
cd "F:\đồ án xe tự hành\ĐATN_THIẾT KẾ VÀ CHẾ TẠO ROBOT TỰ HÀNH PHÂN LOẠI HÀNG HÓA\smart_line"
scp .\python_service\camera_service.py .\python_service\qr_decoder.py .\python_service\qr_presence.py pi@192.168.1.9:/home/pi/smart_line/python_service/
scp .\electron_app\index.html .\electron_app\styles.css .\electron_app\renderer.js .\electron_app\main.js .\electron_app\iconHue.jpg pi@192.168.1.9:/home/pi/smart_line/electron_app/
```

### Cập nhật bản mới

```powershell
cd "F:\đồ án xe tự hành\ĐATN_THIẾT KẾ VÀ CHẾ TẠO ROBOT TỰ HÀNH PHÂN LOẠI HÀNG HÓA\smart_line_qr_count"
scp .\python_service\camera_service.py .\python_service\qr_decoder.py .\python_service\scan_dispatch.py pi@192.168.1.9:/home/pi/smart_line_qr_count/python_service/
scp .\electron_app\index.html .\electron_app\styles.css .\electron_app\renderer.js .\electron_app\main.js .\electron_app\iconHue.jpg pi@192.168.1.9:/home/pi/smart_line_qr_count/electron_app/
```

Chỉ chạy MỘT bản trên Pi vì dùng chung camera và cổng 5000.

## Khởi động lại dịch vụ

Chọn đúng thư mục bản muốn chạy. Ví dụ bản cũ:

```bash
cd /home/pi/smart_line
source .venv/bin/activate
set -a
. python_service/apps_script.env
set +a
python python_service/camera_service.py
```

Bản mới thay đường dẫn bằng /home/pi/smart_line_qr_count, các lệnh còn lại tương tự.
Giữ đúng cấu hình Google/ESP32 đang hoạt động trong mỗi thư mục.

Mở Electron trong electron_app cùng bản đang chạy như trước. Đóng rồi mở lại
ứng dụng để nạp CSS/JS mới; không chỉ mở riêng index.html. Trên laptop vẫn cần
PY_SERVICE_URL=http://IP_PI:5000; trên Pi dùng http://127.0.0.1:5000.

Không có thư viện vận hành mới: dùng cv2 từ apt, pyzbar và requirements-venv.txt
đang có. Không cài opencv-python qua pip vào môi trường camera Pi nếu cv2 apt đã chạy.

## Kiểm thử và sao lưu

- Mã cũ: 37 kiểm thử API/kho/parser và hồi quy hoàn thành-only đạt. Kiểm tra AST
  xác nhận các hàm lưu đơn, callback hoàn thành và pause/resume kho không bị viết lại.
- Mã mới: 42 lượt kiểm thử logic/API/ảnh đạt; cách cộng lúc quét giữ nguyên.
- Hai giao diện được kiểm tra 1440, 1280, 1024, 768, 390, 320 px; không tràn ngang,
  không lỗi JavaScript, logo tải được, nút dừng hoạt động cả AUTO; kiểm tra ảnh render.
- Chưa kiểm tra trực tiếp phần cứng xe, camera Pi hoặc Google Sheets thật trong lần cập nhật này.
- Bản trước thay đổi được sao lưu tại thư mục HUET_BACKUP_20261023 cạnh smart_line
  trên ổ F. ZIP bản mới được cập nhật; ZIP vá bản cũ chỉ chứa file cập nhật, không
  chứa cấu hình, mật khẩu, dữ liệu đơn hay firmware.
