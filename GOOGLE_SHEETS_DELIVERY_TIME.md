# Thời gian giao nhận trên Google Sheets

`inventory_web_app.gs` bổ sung cột **Thời gian giao nhận** vào cuối tab Inventory (hoặc dùng cột cùng tên đã có). Cột này là lần nhận báo hoàn thành gần nhất của từng kho. `DeliveryLog.completed_at` vẫn lưu thời gian từng mã đơn. Giá trị là Date thực, hiển thị `dd/MM/yyyy HH:mm:ss` theo múi giờ bảng tính Việt Nam sau khi chạy setup.

Thời gian là lúc Apps Script nhận báo hoàn thành, không phải thời gian quét QR hoặc thời gian giao hàng chính xác tại robot nếu mạng bị gián đoạn. Mỗi mã đơn giữ mốc nhận ban đầu khi retry. Đơn cũ không được tự gán thời gian mới, các ô Inventory cũ để trống tới lần giao tiếp theo.

## Cập nhật

1. Chờ xe hoàn thành chuyến. Mở Apps Script hiện đang liên kết với Google Sheets.
2. Thay mã bằng nội dung `inventory_web_app.gs` mới. Giữ nguyên Script Properties: ID bảng tính, API_TOKEN và tên các tab đã cấu hình.
3. Lưu. Chọn hàm `setupDeliveryTimeColumn` trên thanh công cụ rồi nhấn Chạy; cấp quyền nếu được yêu cầu. Hàm thêm cột và đặt múi giờ bảng tính `Asia/Ho_Chi_Minh`, không thay số lượng/sức chứa.
4. Triển khai → Quản lý các bản triển khai → chọn Web App đang dùng → Chỉnh sửa (bút chì) → Phiên bản mới → Triển khai. Cập nhật bản triển khai hiện có để giữ URL `/exec`; nếu tạo bản triển khai khác phải thay URL trên Pi.
5. Cho xe hoàn thành một chuyến thực. Kiểm tra số lượng kho tăng 1, cột mới có ngày giờ và DeliveryLog có đúng một dòng cho mã đơn đó. Không gửi báo hoàn thành giả vào bảng đang dùng vì sẽ cộng tồn kho.

Không cần thay mã Python, Electron hoặc ESP32 cho tính năng thời gian này. Không đổi thứ tự cột DeliveryLog hoặc xóa lịch sử mã đơn, vì API dùng log để chống cộng tồn kho hai lần.

## DeliveryLog tiếng Việt

Mã mới tạo nhật ký với tiêu đề: Mã đơn, Kho, Thời gian giao nhận, Số lượng trước, Số lượng sau, Trạng thái. Trạng thái hiển thị Chờ ghi nhận hoặc Đã ghi nhận. Tên tab vẫn là DeliveryLog; trường JSON gửi từ Pi vẫn là order_id/warehouse, không dịch giao thức.

Để chuyển nhật ký đang có:

1. Chờ xe kết thúc chuyến và tạm dừng quét/gửi đơn. Nên tạo bản sao bảng tính trước khi chuyển đổi.
2. Dán mã mới vào Apps Script, lưu. Giữ nguyên Script Properties.
3. Chọn hàm **setupVietnameseDeliveryLog** ở ô chọn hàm phía trên vùng mã, bấm **Chạy**. Hàm chuyển tiêu đề và trạng thái cũ, không đổi mã đơn/kho/ngày giờ/số lượng và không cộng tồn kho. Có thể chạy lại an toàn. Trạng thái lạ hoặc cột sai thứ tự sẽ báo lỗi thay vì tự sửa dữ liệu.
4. Triển khai → Quản lý các bản triển khai → bút chì → Phiên bản mới → Triển khai trên Web App hiện có để giữ URL.
5. Mở lại DeliveryLog để kiểm tra rồi tiếp tục vận hành. Mã mới cũng đọc được tiêu đề/trạng thái tiếng Anh cũ để chống trùng khi chưa chạy hàm chuyển đổi.

Nếu muốn đổi tên tab DeliveryLog thành Nhật ký giao hàng, phải sửa Script Property DELIVERY_LOG_SHEET tương ứng. Không đổi tên tab đơn lẻ vì có thể tạo nhật ký mới và mất khả năng tìm các đơn cũ.

Kiểm thử cục bộ: `node sheets-update/verify-time.cjs`, dùng Sheet/Lock giả lập, không kết nối tài khoản Google.
