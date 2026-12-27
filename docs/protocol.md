# Giao thức nền tảng

Tài liệu này ghi hợp đồng đã hiện thực trong bộ khung. Các opcode nghiệp vụ trong `common/protocol.h` giữ giá trị của README, nhưng chưa có handler đăng ký/đăng nhập/thi.

## Wire format

Header luôn có 16 byte, được mã hóa thủ công, không gửi trực tiếp struct C:

| Offset | Độ dài | Nội dung |
|---|---|---|
| 0 | 2 | Magic `54 45` |
| 2 | 1 | Version `01` |
| 3 | 1 | Opcode |
| 4 | 4 | Sequence ID, big-endian |
| 8 | 4 | Độ dài payload, big-endian, tối đa 65536 |
| 12 | 2 | RFC 1071 checksum của payload, big-endian |
| 14 | 2 | Reserved, bắt buộc bằng 0 |

Checksum cộng các từ 16 bit theo network byte order, byte lẻ cuối được thêm byte 0 ở phía thấp, cộng bù vòng rồi đảo bit. Payload rỗng có checksum `ffff`. Sequence ID của phản hồi bằng Sequence ID của yêu cầu.

Vector: `REQ_PING`, seq `01020304`, payload ASCII `abc` có toàn bộ khung:

```text
54 45 01 60 01 02 03 04 00 00 00 03 3b 9d 00 00 61 62 63
```

Sai header hoặc checksum làm server đóng kết nối. Không xác định payload là JSON cho mọi opcode. Cách escape, token và cấu trúc payload nghiệp vụ cần nhóm chốt trước khi triển khai.

## Các handler có thể chạy

- `REQ_PING (60)` trả `RES_PONG (61)` với nguyên payload.
- Trong bộ khung, payload đúng hai byte `DB` là lệnh chẩn đoán phát triển: chuyển `SELECT 1` sang nhóm DB worker và trả `DB_OK`, `DB_ERROR`, `DB_DISABLED` hoặc `SERVER_BUSY`. Đây là quy ước phát triển bổ sung, không phải opcode nghiệp vụ trong đặc tả.
- Các trường payload nghiệp vụ được phân cách bằng `|` có escape (`\\`, `\|`, `\n`, `\r`) qua `protocol_pack_fields`/`protocol_unpack_fields`.
- Đã triển khai `REQ_REGISTER (01)` / `RES_REGISTER (02)`, `REQ_LOGIN (03)` / `RES_LOGIN (04)`, `REQ_LOGOUT (05)`, `REQ_CHANGE_PWD (08)` / `RES_CHANGE_PWD (09)` (đổi mật khẩu tạm lần đầu) và nhóm quản lý tài khoản ADMIN `0x70–0x77` (`REQ/RES_ADM_LIST_USERS`, `CREATE_USER`, `UPDATE_USER`, `RESET_PWD`). Ở chế độ `--no-db`, các lệnh DB trả `RES_ERROR` với payload `DB_DISABLED`.
- Yêu cầu không được cấp quyền nhận `RES_ERROR` với payload `PERMISSION_DENIED`.

`readn/writen` là hàm blocking, chỉ dùng ở worker client và các ngữ cảnh phù hợp. Server sử dụng `parser_feed` để tích lũy khung và bộ đệm gửi theo `writefds`; DB worker không ghi socket. Kết quả DB mang generation của client để không gửi nhầm khi hệ điều hành tái sử dụng file descriptor.

## Thay đổi theo PDF mới (38 trang)

Header, checksum và version `01` giữ nguyên. Bổ sung/đổi quyền các opcode:

| Mã | Lệnh | Vai trò và phạm vi |
|---|---|---|
| `19` / `1a` | REQ/RES_ASSIGN_STUDENTS | TEACHER thêm/gỡ thí sinh trong phòng mình tạo; bộ khung giới hạn chỉnh danh sách khi WAITING |
| `1b` / `1c` | REQ/RES_LIST_STUDENTS | TEACHER tìm STUDENT ACTIVE, chỉ username/họ tên, có phân trang |
| `51` | REQ_REVIEW_QUES | ADMIN duyệt/từ chối câu UNDER_REVIEW; từ chối trả DRAFT kèm review_note |
| `52` / `53` | REQ/RES_LIST_QUESTIONS | ADMIN mọi câu; TEACHER câu mình tạo và câu APPROVED |
| `54` | REQ_SUBMIT_REVIEW | TEACHER gửi DRAFT của mình sang UNDER_REVIEW |

REQ_LIST_ROOMS phải lọc theo danh tính session: STUDENT phòng được chỉ định, TEACHER phòng mình tạo, ADMIN tất cả. REQ_JOIN_ROOM chỉ chấp nhận thí sinh đã ASSIGNED trong phòng WAITING; chuyển JOINED khi vào sảnh. Không tin role/user_id từ payload.

REQ_ADD_QUESTION thêm usage_type PRACTICE/EXAM. Phòng thi chỉ bốc câu APPROVED loại EXAM.

## Ngân hàng câu hỏi

Giảng viên mở **Ngân hàng câu hỏi** và chọn **Soạn câu hỏi**. Nút **Lưu nháp** cho phép sửa và gửi sau. **Lưu và gửi duyệt** đưa câu vào hàng đợi ngay. Quản trị viên mở **Duyệt câu hỏi** để duyệt hoặc trả về bản nháp kèm lý do. Dùng **Làm mới** để xem thay đổi từ phiên khác.

**Nhập .txt** nhận file UTF-8 tối đa 50 câu, mỗi dòng một câu, không có dòng tiêu đề. Tách 11 trường bằng phím Tab theo thứ tự bên dưới. Dùng mã môn có trong cơ sở dữ liệu. [File mẫu](mau-cau-hoi.txt) dùng mã `MANG MAY TINH`. Với dữ liệu khởi tạo từ `db/seed.sql`, thay mã này bằng `IT3080`. Cả lô được gửi duyệt sau khi xác nhận. Nếu một câu lỗi, toàn bộ lô bị hủy.

1. Mã môn
2. Chủ đề
3. Độ khó (1 dễ, 2 trung bình, 3 khó)
4. Mục đích (EXAM hoặc PRACTICE)
5. Nội dung câu hỏi
6. Phương án A
7. Phương án B
8. Phương án C
9. Phương án D
10. Đáp án đúng (A, B, C hoặc D)
11. Giải thích

Các yêu cầu bắt đầu bằng token. Các trường dùng quy tắc escape chung. Giới hạn mỗi khung là 65.536 byte, tính cả token và ký tự escape.

- `50` nhận `0` để tạo nháp, `SEND` để gửi duyệt hoặc ID để sửa một bản nháp. Theo sau là một hoặc nhiều nhóm 11 trường như trên.
- `52` nhận offset từ 0. Phản hồi `53` có tối đa 8 câu, mỗi câu gồm 11 trường trên rồi đến ID, trạng thái, ghi chú duyệt, tên đăng nhập người tạo và tên môn học. Câu chờ duyệt đứng đầu.
- `54` nhận ID bản nháp của giảng viên. `51` nhận ID, trạng thái `APPROVED` hoặc `DRAFT` và ghi chú. Ghi chú bắt buộc khi trả lại.
- Các thao tác ghi thành công trả về opcode của yêu cầu với payload rỗng.

## Danh sách và cấu hình phòng thi

Các yêu cầu dùng định dạng trường có escape của `protocol_pack_fields`. Trường đầu tiên là token của kết nối hiện tại. Server lấy ID và vai trò từ phiên đã xác thực.

| Yêu cầu | Các trường sau token | Phản hồi thành công |
|---|---|---|
| `REQ_LIST_ROOMS` | Offset từ 0 | Tối đa 50 phòng. Mỗi phòng có ID, tên, tên môn, tổng số câu, thời gian, số câu dễ, trung bình, khó, trạng thái, danh sách username phân cách bằng dấu phẩy, họ tên chủ phòng và số bài đã nộp |
| `REQ_LIST_ROOMS` | `SUBJECTS`, dành cho giảng viên | Các cặp mã môn và tên môn dùng trong hộp tạo phòng |
| `REQ_CREATE_ROOM` | Tên, mã môn, số câu, số phút, câu dễ, trung bình, khó | ID và mã phòng |
| `REQ_LIST_STUDENTS` | Từ khóa, offset từ 0 | Tối đa 50 cặp username và họ tên của sinh viên `ACTIVE` |
| `REQ_ASSIGN_STUDENTS` | ID phòng, sau đó là toàn bộ username được chọn | Payload rỗng |

Giảng viên chỉ nhận phòng mình tạo. Sinh viên chỉ nhận phòng có tên mình trong `room_participants`, với trường danh sách thí sinh để trống. ADMIN nhận tất cả phòng và số bài đã nộp. Số bài đã nộp trả về 0 cho các vai trò khác.

## Vào phòng, làm bài và nộp bài

Các yêu cầu dưới đây dùng `protocol_pack_fields` với token đứng đầu. Chỉ số câu bắt đầu từ 1. Phản hồi giữ `seq_id` của yêu cầu. Thông báo chủ động dùng `seq_id = 0`. Lỗi dùng `RES_ERROR` kèm mã lỗi.

| Yêu cầu | Payload | Phản hồi |
|---|---|---|
| `REQ_JOIN_ROOM` | `token\|room_id` | `RES_JOIN_ROOM` với `0\|tên phòng\|số phút\|tổng câu` |
| `REQ_START_ROOM` | `token\|room_id` | `REQ_START_ROOM` với `0` cho chủ phòng |
| `ACK_EXAM_RCV` | `token\|room_id\|tổng câu\|checksum` | `ACK_EXAM_RCV` với `0` |
| `REQ_UPDATE_ANS` | `token\|room_id\|chỉ số câu\|A` | `RES_UPDATE_ANS` với `0` |
| `REQ_SUBMIT_EXAM` | `token\|room_id` hoặc `token\|room_id\|chuỗi đáp án` | `RES_SUBMIT_EXAM` với `điểm\|số đúng\|tổng câu\|số giây làm bài` |
| `REQ_RECONNECT` | `token\|room_id` trên socket mới | `RES_RECONNECT` với `0\|số giây còn lại\|trạng thái\|chuỗi đáp án\|đề` |
| `REQ_ADM_CLOSE_ROOM` | `token\|room_id\|CLOSE` hoặc `token\|room_id\|CANCEL` | `RES_ADM_CLOSE_ROOM` với `0` |
| `REQ_VIEW_HISTORY` | `token` | `RES_VIEW_HISTORY` với tối đa 50 kết quả của tài khoản |
| `REQ_VIEW_RESULTS` | `token\|room_id` | `RES_VIEW_RESULTS` với tối đa 50 kết quả trong phạm vi quyền |

`RES_VIEW_RESULTS` trả 8 trường cho mỗi bài theo thứ tự ID phòng, tên phòng, username, ngày nộp, số đúng, tổng câu, điểm và số giây làm bài. Giảng viên chỉ xem phòng mình tạo. ADMIN xem mọi phòng. Sinh viên chỉ nhận kết quả của chính mình trong phòng đã kết thúc. Điểm trả trực tiếp khi nộp có thể xem ngay trong phiên.

`RES_VIEW_HISTORY` bắt đầu bằng `0|số bản ghi`, sau đó là các nhóm 6 trường gồm tên bài, chế độ, ngày nộp, số đúng, tổng câu và điểm. Lịch sử gồm bài luyện tập và bài thi thuộc phòng đã kết thúc. Luyện tập dùng `room_id=0` khi sửa đáp án, nối lại và nộp bài.

Server gửi riêng từng thí sinh trong sảnh một khung `NOTIFY_START_EXAM`. Đề có dạng `room_id|số giây|tổng câu`, tiếp theo là nhóm `chỉ số|nội dung|A|B|C|D` cho từng câu. Client kiểm tra đủ nhóm, chỉ số và checksum trước khi ACK. Trường checksum trong ACK là số thập phân của `protocol_checksum` trên toàn bộ payload đề đã đóng gói. Đề tối đa 100 câu và phải vừa một khung, kể cả phần bổ sung khi nối lại.

Chuỗi đáp án có một ký tự `A`–`D` hoặc `-` cho mỗi câu theo thứ tự hiển thị. Nếu gửi chuỗi khi nộp, server dùng chuỗi đó làm lựa chọn cuối cùng. Nếu chỉ gửi ID phòng, server chấm từ cache. Khi hết giờ, server gửi `NOTIFY_TIME_OUT` với ID phòng rồi trả kết quả sau khi ghi DB.

Nếu nối lại khi vẫn ở sảnh, server trả `0|0|LOBBY`. Trạng thái `WAIT_ACK` giữ nguyên thời lượng. Sau 300 giây chờ ACK, server tự nộp. Khi nối lại trong trạng thái này, client cần ACK đề. Với `ACTIVE`, đồng hồ chạy tiếp từ số giây đã đóng băng. Lần mất mạng thứ tư hoặc hết 300 giây ân hạn dẫn đến tự nộp. Khi khởi động lại, server dùng mốc mất mạng đã lưu hoặc thời điểm snapshot cuối nếu phiên đang chạy.

ADMIN có thể bỏ trường hành động để dùng `CLOSE`. Với phòng đang thi, `CLOSE` thu bài của mọi phiên còn lại. Với phòng chờ, `CLOSE` chuyển sang `CANCELLED`. `CANCEL` hủy các phiên chưa nộp. Các kết quả đã ghi vẫn được giữ.

## Phần cần triển khai tiếp

Xem mục 13 README về cấp ADMIN từ xa, luyện tập và các opcode còn lại.
