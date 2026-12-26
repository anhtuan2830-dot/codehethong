# Nâng cấp chuyển động ESP32 6 mắt + encoder

Chỉ thay firmware điều khiển chuyển động. Giữ nguyên cấu hình Wi-Fi, IP, POST `/qr` nhận A/B/C + order_id, callback `/delivery-complete`, retry và lưu callback chờ trong Preferences. Không thay Raspberry Pi/Google Sheets. `/health` giữ các trường cũ, thêm số đếm encoder, RPM thực/mục tiêu, góc quay và motion_fault.

## Nối dây

| Thiết bị | ESP32 30 chân |
| --- | --- |
| Encoder trái A / B | RX2 (GPIO16) / TX2 (GPIO17) |
| Encoder phải A / B | D18 (GPIO18) / D21 (GPIO21) |
| Nguồn encoder / GND | 3V3 / GND chung |
| Motor trái / phải | ENA / ENB, giữ các chân driver hiện tại |

Động cơ 12 V không cấp qua 3V3. Encoder dùng 3,3 V như đã xác nhận. Không dùng Serial2 trên chân encoder. Giữ dây tín hiệu ngắn, tránh dây nguồn motor.

## Thông số và điều khiển

`motion_math.h`: 11 PPR trục motor × 21,3 hộp số × 4 cạnh AB = 937,2 số đếm/vòng bánh. Bánh 65 mm, khoảng cách tâm 2 bánh 300 mm; mỗi số đếm khoảng 0,218 mm. Không dùng 1234,3 và không nhân hộp số lần nữa. Đây là giá trị danh định, kiểm tra lại bằng quay bánh thật.

PID line tạo RPM mục tiêu cho từng bánh; PID tốc độ encoder điều chỉnh PWM riêng cho từng bánh. Có lọc RPM/đạo hàm, giới hạn PWM/RPM và chống tích phân bão hòa. Mặc định 60 RPM (~0,204 m/s), PWM nền 200/255, PWM tối đa 255; quay 40 RPM và giảm còn 20 RPM khi gần bắt lại line. PWM 200 là độ rộng xung điều khiển, không phải 200 RPM. Khi bánh có tốc độ đặt khác 0, bộ PID dùng mức nền 200 rồi cộng/trừ hiệu chỉnh theo encoder; đầu ra có thể thấp hơn 200 hoặc về 0 khi cần giảm tốc. Lệnh dừng luôn xuất PWM 0. Giới hạn tích phân được mở rộng tới ±255 để bù được mức nền cao cả khi tải nhẹ; vẫn chống tích phân bão hòa. Các hệ số/mức nền cần kiểm tra trên xe thật.

## Sửa chiều motor và PWM — 15/10/2026

Theo hiện tượng cả hai bánh quay lùi khi nhận lệnh tiến, `LEFT_MOTOR_SIGN` và `RIGHT_MOTOR_SIGN` được đổi thành `-1`. Giữ nguyên dây đỏ/trắng như lúc quan sát xe chạy lùi; không vừa đảo dây motor vừa áp dụng đảo chiều trong mã. Hai dấu encoder vẫn là `+1`, dựa trên thử quay bánh theo chiều tiến và số đếm cả hai cùng tăng. Nếu sau này đổi dây, cần kiểm tra lại chiều từng bánh thay vì sửa đồng thời nhiều chỗ.

`GET /health` thêm `firmware: encoder-pwm200-v2`, `pwm_left`, `pwm_right`, `pwm_base: 200`, `pwm_max: 255`, `motion_stage`, `remote_stopped`, `obstacle_paused`. PWM trái/phải có dấu theo chiều chuyển động logic của xe; chiều điện ở chân driver đã được nhân MOTOR_SIGN. Sau khi bị dừng lỗi, PWM sẽ về 0; cần lấy trạng thái trước khi lỗi nếu muốn kiểm tra PWM đang chạy.

Giữ nguyên giới hạn RPM, xử lý giao lộ, Wi-Fi, mã đơn và báo hoàn thành. Không bỏ điều kiện phát hiện kẹt bánh/sai chiều encoder để ép xe chạy. Mức nền 200 không bảo đảm mọi tải đều khởi động được và có thể cần giảm sau thử.

Quay đầu không còn vòng while chặn Wi-Fi. Góc tính từ quãng đường hai bánh, chỉ nhận line giữa sau ít nhất 170° và hai bánh đã di chuyển đối chiều đủ xa. Giảm tốc từ 150°. Nếu bắt lại line ổn định 30 ms thì kết thúc quay. Quá 195° hoặc 12 giây không bắt được line sẽ dừng lỗi, không báo hoàn thành. Góc encoder phụ thuộc độ trượt bánh; cần thử trên mặt sàn thực.

Cơ cấu nâng/hạ vẫn giữ hai khoảng chờ 2 giây như cũ, nhưng dùng trạng thái không chặn để HTTP/Dừng xe vẫn được xử lý. Chọn nhánh A/B/C, nâng/hạ hàng và điều kiện đầu/cuối tuyến vẫn giữ nguyên ý nghĩa cũ. Sau khi ra khỏi giao lộ và thấy line giữa ổn định 120 ms, bộ lọc bám nhánh trở về bám giữa để không giữ lệch trên đường thẳng. Cần kiểm tra thời gian này theo hình dạng giao lộ thật. Vật cản và pause kho dừng bánh; thời gian pause không tính vào timeout quay.

Mất xung/kẹt bánh trên 1,8 giây hoặc encoder báo chiều ngược trên 0,4 giây khi đang chạy sẽ dừng lỗi. Nếu vòng điều khiển chậm hơn 250 ms khi xe đang hoạt động cũng dừng lỗi. Không tự tăng PWM vô hạn hoặc giả lập hoàn thành đơn. motion_fault được giữ tới khi khởi động lại; không xóa đơn pending trên Pi để bỏ qua chuyến lỗi. Nếu lỗi xảy ra trong chuyến thật, dừng hệ thống và đối chiếu hàng/đơn trước khi vận hành lại.

## Nạp và kiểm tra an toàn

1. Chờ hệ thống không còn đơn đang giao hoặc callback chờ. Sao lưu firmware cũ. Nối đủ 4 dây A/B encoder và GND trước khi thử.
2. Mở `esp32_6eye_raspberry.ino` cùng thư mục chứa `motion_math.h`. Chọn ESP32 Dev Module, thư viện ArduinoJson/ESP32Servo như cũ. Biên dịch rồi nạp. Không nạp riêng file .ino thiếu header.
3. Chưa gửi đơn. Nhấc hai bánh khỏi mặt đất. Mở `http://<IP-ESP32>/health`, kiểm tra `firmware` là `encoder-pwm200-v2`, ghi số encoder trước/sau khi quay tay từng bánh theo chiều tiến. Mỗi vòng bánh tăng khoảng +937; quay lùi giảm. Nếu âm khi quay tiến, đổi LEFT_ENCODER_SIGN hoặc RIGHT_ENCODER_SIGN từ 1 thành -1, biên dịch/nạp lại. Đừng đổi chân cảm biến dò line.
4. Kiểm tra chiều motor bằng chuyến thử có kiểm soát khi bánh đang nhấc; hai bánh phải quay tiến theo mục tiêu dương. Nếu ngược, sửa LEFT_MOTOR_SIGN/RIGHT_MOTOR_SIGN tương ứng. Bảo đảm xe không ở chuyến thật trong bước này; đơn thử vẫn theo luồng lưu kho nếu hoàn thành.
5. Calib 6 mắt bằng nút trên giao diện. Đặt xe xuống sàn, thử tốc độ thấp trên tuyến ngắn với nút Dừng xe sẵn sàng. Kiểm tra rpm_left/rpm_right và motion_fault qua health ESP32, không phải health Pi.
6. Tinh chỉnh SPEED_KP/KI trước, để SPEED_KD nhỏ; sau đó LINE_KP/KD. Nếu cảm biến thứ tự trái/phải ngược, đổi LINE_STEER_SIGN. Giảm BASE_RPM nếu lắc hoặc trượt. Không coi hệ số mặc định là đã phù hợp tải thật.

Không có bộ điều khiển nào sửa được dây encoder sai, nguồn yếu, driver không đủ dòng hoặc trượt bánh lớn. Chỉ đánh giá hiệu quả đi thẳng/quay sau thử trên xe thật.

## Kiểm tra đã thực hiện

Biên dịch thành công bản `encoder-pwm200-v2` cho ESP32 Dev Module với ESP32 Arduino Core 3.3.1, ArduinoJson 6.21.5 và ESP32Servo 3.2.1: 1.024.399 byte flash (78%), 47.724 byte RAM tĩnh (14%). Chưa nạp vào bo hoặc thử tải thật.

`verify_firmware.py` so sánh nguyên vẹn các hàm Wi-Fi, nhận đơn, lưu/báo hoàn thành với bản trước và kiểm tra chân/interlock. `motion_math_compile_test.cpp` chạy static_assert trên mã C++ thực: AB ×4, đổi số đếm sang RPM/quãng đường/góc, PID với 1.000 bước lỗi thay đổi/giữ bão hòa, giới hạn PWM/tích phân, reset, đảo chiều và dt=0. Bổ sung ba mô hình tải tổng hợp để kiểm tra PID có thể giảm PWM dưới 200 ở tải nhẹ, duy trì PWM trên 200 khi cần, và vẫn điều chỉnh tốc độ thấp khi có tải. Đây không phải kiểm thử cơ khí hoặc tinh chỉnh PID trên xe.
