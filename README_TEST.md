# Firmware test độc lập ESP32 6 mắt + encoder

Đây là sketch riêng để kiểm tra chuyển động/dò line, điều khiển bằng điện thoại hoặc laptop như `xetuhanh6mat.ino`. Không sửa hoặc thay thế file firmware chính. Khi nạp lên bo, nó tạm thay chương trình chạy trên ESP32; có thể nạp lại firmware Raspberry Pi sau khi test xong.

## Nạp và mở trang điều khiển

1. Dừng hệ thống Pi và xử lý đúng đơn chưa thực hiện trước khi test. Bản test không hủy đơn trên Pi, không đọc/xóa callback còn lưu của firmware chính.
2. Giữ nguyên dây như lúc hai encoder đã đếm tăng khi quay bánh theo chiều tiến. Hai MOTOR_SIGN vẫn là -1, hai ENCODER_SIGN vẫn là +1 như bản `encoder-pwm200-v2`; không vừa đảo dây vừa đảo dấu trong mã.
3. Ngắt nguồn 12 V động cơ khi nạp. Mở `esp32_6eye_standalone_test.ino` trong Arduino IDE. Giữ đủ 5 file mã cùng thư mục: `.ino`, `motion_math.h`, `test_logic.h`, `test_ui.h`, `standalone_control.h`.
4. Chọn **ESP32 Dev Module**, đúng COM. Dùng ESP32 Arduino Core 3.3.1, ArduinoJson 6.21.5 và ESP32Servo 3.2.1 như bản đã kiểm tra. Biên dịch rồi Upload; Serial Monitor 115200 baud.
5. Điện thoại/laptop kết nối Wi-Fi **HUET_TEST**, mật khẩu **12345678**. Mạng này chỉ dùng cục bộ, không có Internet; chọn duy trì kết nối nếu điện thoại hỏi.
6. Mở trình duyệt tại **http://192.168.4.1**. Không cần router, Pi, Electron hoặc Google Sheets. Không dùng IP cũ 192.168.1.6 trong lúc nạp bản AP test này.

## Trình tự thử

### A. Xác định chiều cảm biến và calib

Mã tham chiếu `xetuhanh6mat` chuẩn hóa ADC thấp thành giá trị line cao; firmware Pi hiện tại làm ngược lại. Vì vậy bản test mặc định **Vạch có ADC thấp**, nhưng cho đổi sang **Vạch có ADC cao** ngay trên web khi xe đã dừng.

- Bấm **Calib 8 giây**. Trong khoảng đó đưa đủ 6 mắt qua cả nền và vạch; motor không chạy. Mỗi mắt cần chênh min–max ít nhất 100 ADC để được coi có độ tương phản đủ cho bài test.
- Đặt vạch dưới một mắt. Mắt nằm trên vạch phải có giá trị chuẩn hóa >500 và nổi bật trong bảng; mắt trên nền phải thấp. Nếu ngược, chọn chiều tín hiệu còn lại rồi bấm **Lưu chiều cảm biến**.
- Không coi hết 8 giây là chắc chắn calib thành công: web đọc độ chênh thực của từng mắt. Calib không đủ thì chặn chạy A/B/C và bám line.
- Bản test lưu trong namespace riêng `test-line-calib`, không ghi đè `line-calib` của firmware chính. Vì vậy cần calib riêng lần đầu. Đổi cực tính ở bản test không tự sửa cực tính của bản firmware Pi.

### B. Thử motor riêng, không phụ thuộc line/PID tốc độ

Nhấc bánh khỏi mặt đất và bố trí nguồn động cơ có thể ngắt ngay. Bấm **Thử trái**, **Thử phải**, rồi **Thử cả hai**. Mỗi nút cấp PWM 200 trong khoảng 0,8 giây và tự dừng theo vòng xử lý, hoặc dừng sớm nếu có vật cản/lỗi. Đây là thời gian điều khiển bằng phần mềm, không phải bộ ngắt phần cứng độc lập; luôn có nút **DỪNG / HỦY TEST** và nguồn motor để ngắt.

Thử motor bỏ vòng PID tốc độ nhưng vẫn đọc encoder, kiểm tra chiều encoder và thời hạn vòng điều khiển. Nó không bỏ toàn bộ bảo vệ và không phải chuyến A/B/C. `last_motor_test` giữ số đếm tăng/giảm và thời gian test ngay cả sau khi PWM đã về 0. ESP32 Core 3 có thêm PWM đọc lại từ LEDC và tần số PWM để đối chiếu đường xuất tín hiệu.

Nếu PWM trực tiếp 200 vẫn không quay được một bánh, chưa có cơ sở kết luận PID là nguyên nhân; cần kiểm tra driver, motor và tín hiệu tại chân. Nếu cả hai quay tiến tốt với thử motor nhưng lỗi khi chạy line, gửi trạng thái `last_fault` và bảng 6 cảm biến để phân tích.

### C. Bám line liên tục

Đặt xe xuống sàn, đặt mắt giữa trên vạch đã calib, bấm **Bám line liên tục**. Xe dùng đúng bộ điều khiển line và PID tốc độ encoder của bản PWM200 hiện tại. Bài test này bám giữa, không chọn kho; mất line liên tục 800 ms thì dừng lỗi, không tự nâng/hạ hoặc quay đầu. Đây là cách thử đầu tiên được khuyến nghị sau khi motor/encoder đúng chiều.

### D. Thử tuyến A/B/C như điều khiển cũ

Các nút **Đến A/B/C** chạy chu trình đi–về của firmware Pi hiện tại bằng lệnh cục bộ, không cần mã đơn. A/C chọn nhóm cảm biến theo nhánh; B đi giữa. Mất line 800 ms vẫn được coi là cuối tuyến: lượt đi nâng/hạ với hai khoảng chờ 2 giây, quay 180° theo encoder và bắt lại line; lượt về quay đầu rồi kết thúc test. Đây là quy ước tuyến của firmware hiện tại, không phải xác nhận bằng cảm biến rằng đã tới kho.

Phần xử lý giao lộ của bản test giữ theo firmware Pi (bám nhánh bằng nhóm cảm biến), không sao chép cách quay 90° có vòng chờ chặn của sketch tham chiếu. Bản tham chiếu được dùng cho cách điều khiển AP/web A/B/C/calib và chiều ADC mặc định.

Không thử cả chu trình A/B/C khi nhấc xe khỏi line: không nhìn thấy vạch sẽ làm thuật toán nhận cuối tuyến. Khi chưa thấy line tại lúc bấm chạy, web từ chối lệnh thay vì cho xe chạy mù.

## Dừng và đọc lỗi

- **DỪNG / HỦY TEST** dừng bánh và kết thúc bài test cục bộ, không giả báo hoàn thành đơn Pi.
- Sau lỗi, bấm Dừng rồi **Xóa lỗi khi đã dừng**. Xóa lỗi không tự chạy motor.
- `last_fault` ghi nguyên nhân riêng bánh trái/phải, số đếm tăng/giảm, RPM, RPM đặt và PWM **trước khi bị dừng**. Không dùng PWM 0 sau lỗi để suy ra lúc chạy chưa cấp PWM.
- Nút **Sao chép trạng thái** hoặc mở **http://192.168.4.1/health** để gửi kết quả. Trang có thể báo mất kết nối nếu điện thoại tự rời mạng Wi-Fi không có Internet.
- Calib, chờ servo và quay đầu đều xử lý theo trạng thái; không dùng vòng while/delay nhiều giây chặn nút Dừng. Có bảo vệ kẹt bánh/sai chiều, quay quá góc/quá thời gian và vật cản như firmware Pi.

## Chân giữ nguyên

Motor trái ENA12, IN1=14, IN2=27; motor phải ENB26, IN3=4, IN4=25. Encoder trái A16/B17; phải A18/B21. Sáu mắt 32/33/34/35/36/39 theo trái sang phải. Servo13, buzzer23, siêu âm TRIG5/ECHO19.

## Kết thúc thử

Nhấn Dừng, tắt nguồn motor, nạp lại `firmware/esp32_6eye_raspberry/esp32_6eye_raspberry.ino` cùng `motion_math.h` để dùng với Pi. Kiểm tra IP ESP32/router và trạng thái đơn trên Pi trước khi vận hành. Bản test không chỉnh file hoặc số lượng Google Sheets, cũng không tự khắc phục đơn đang chờ trước khi test.

Kiểm tra phần mềm gồm đối chiếu core PID/chuyển động với firmware chính, tính chuẩn hóa hai chiều ADC và timeout qua tràn millis, giả lập các nút web/khóa calib/dừng/lỗi và màn hình điện thoại, cùng biên dịch ESP32. Bản cuối biên dịch với Core 3.3.1 / ArduinoJson 6.21.5 / ESP32Servo 3.2.1: 1.002.255 byte flash (76%), 46.344 byte RAM tĩnh (14%). Chưa nạp hoặc chạy trên xe thật.
