# Giao thức nền tảng

Các mã lệnh ở đây dùng chung cho client GTK3 và server C, khai báo trong `common/protocol.h`.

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

Sai header hoặc checksum làm server đóng kết nối. Không xác định payload là JSON cho mọi opcode. Các mục dưới mô tả thứ tự trường và cách escape.

## Các handler có thể chạy

- `REQ_PING (60)` trả `RES_PONG (61)` với nguyên payload.
- Trong bộ khung, payload đúng hai byte `DB` là lệnh chẩn đoán phát triển: chuyển `SELECT 1` sang nhóm DB worker và trả `DB_OK`, `DB_ERROR`, `DB_DISABLED` hoặc `SERVER_BUSY`. Đây là quy ước phát triển bổ sung, không phải opcode nghiệp vụ trong đặc tả.
- Các trường payload nghiệp vụ được phân cách bằng `|` có escape (`\\`, `\|`, `\n`, `\r`) qua `protocol_pack_fields`/`protocol_unpack_fields`.
- Khi thí sinh đăng nhập lại trong thời gian cho phép, `RES_LOGIN` trả thêm trường thứ sáu là `room_id` nếu thí sinh đang chuẩn bị, chờ xác nhận đề hoặc tạm dừng bài thi. Client gửi `REQ_RECONNECT` trên socket đó trước các yêu cầu khác. Với `WAIT_ACK`, client xác nhận đề bằng `ACK_EXAM_RCV` để được gửi đáp án.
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

REQ_LIST_ROOMS phải lọc theo danh tính session: STUDENT phòng được chỉ định, TEACHER phòng mình tạo, ADMIN tất cả. REQ_JOIN_ROOM cho phép người được chỉ định vào sảnh khi phòng còn WAITING hoặc trong 300 giây đầu của RUNNING. Server chuyển trạng thái thành JOINED trong giao dịch khóa phòng. Không tin role/user_id từ payload.

REQ_ADD_QUESTION thêm usage_type PRACTICE/EXAM. Phòng thi chỉ bốc câu APPROVED loại EXAM.

## Danh sách và cấu hình phòng thi

Các yêu cầu dùng định dạng trường có escape của `protocol_pack_fields`. Trường đầu tiên là token của kết nối hiện tại. Server lấy ID và vai trò từ phiên đã xác thực.

| Yêu cầu | Các trường sau token | Phản hồi thành công |
|---|---|---|
| `REQ_LIST_ROOMS` | Offset từ 0 | Tối đa 50 phòng. Mỗi phòng có ID, tên, tên môn, tổng số câu, thời gian, số câu dễ, trung bình, khó, trạng thái, danh sách username phân cách bằng dấu phẩy, họ tên chủ phòng và số bài đã nộp |
| `REQ_LIST_ROOMS` | `SUBJECTS`, dành cho giảng viên | Các cặp mã môn và tên môn dùng trong hộp tạo phòng |
| `REQ_CREATE_ROOM` | Tên, mã môn, số câu, số phút, câu dễ, trung bình, khó | ID và mã phòng |
| `REQ_LIST_STUDENTS` | Từ khóa, offset từ 0 | Tối đa 50 cặp username và họ tên của sinh viên `ACTIVE` |
| `REQ_ASSIGN_STUDENTS` | ID phòng, sau đó là toàn bộ username được chọn | Payload rỗng |

Giảng viên chỉ nhận phòng mình tạo. Sinh viên chỉ nhận phòng có tên mình trong `room_participants`, với trường danh sách thí sinh để trống. ADMIN nhận tất cả phòng và số bài đã nộp. Với sinh viên, trường thứ 12 là `OPEN` nếu phòng đang thi còn nhận người này vào sảnh, các trường hợp khác là `0`. Giảng viên nhận `0` ở trường này.

## Vào phòng, làm bài và nộp bài

Các yêu cầu dưới đây dùng `protocol_pack_fields` với token đứng đầu. Chỉ số câu bắt đầu từ 1. Phản hồi giữ `seq_id` của yêu cầu. Thông báo chủ động dùng `seq_id = 0`. Lỗi dùng `RES_ERROR` kèm mã lỗi.

| Yêu cầu | Payload | Phản hồi |
|---|---|---|
| `REQ_JOIN_ROOM` | `token\|room_id` | `RES_JOIN_ROOM` với `0\|tên phòng\|số phút\|tổng câu` |
| `REQ_START_ROOM` | `token\|room_id` | `REQ_START_ROOM` với `0` cho chủ phòng |
| `NOTIFY_EXAM_PREP (1F)` | `room_id\|số giây chuẩn bị còn lại` | Server chủ động gửi với `seq_id=0` |
| `REQ_EXAM_READY (25)` | `token\|room_id` | Server gửi đề một lần qua `NOTIFY_START_EXAM`, kể cả khi bấm đúng lúc tự động phát đề |
| `ACK_EXAM_RCV` | `token\|room_id\|tổng câu\|checksum` | `ACK_EXAM_RCV` với `0\|số giây làm bài còn lại` |
| `REQ_UPDATE_ANS` | `token\|room_id\|chỉ số câu\|A` | `RES_UPDATE_ANS` với `0` |
| `REQ_SUBMIT_EXAM` | `token\|room_id` hoặc `token\|room_id\|chuỗi đáp án` | `RES_SUBMIT_EXAM` với `điểm\|số đúng\|tổng câu\|số giây làm bài` |
| `REQ_LEAVE_ROOM (1D)` | `token\|room_id` khi phòng còn `WAITING` | `RES_LEAVE_ROOM (1E)` với `0`, giữ phân công và trả lại trạng thái ASSIGNED |
| `REQ_RECONNECT` | `token\|room_id` trên socket mới | `RES_RECONNECT` với `0\|số giây còn lại\|trạng thái\|chuỗi đáp án\|đề` hoặc `0\|0\|LOBBY` khi đang ở sảnh, `0\|0\|LEFT` nếu đã rời sảnh nhưng mất phản hồi |
| `REQ_ADM_CLOSE_ROOM` | `token\|room_id\|CLOSE` hoặc `token\|room_id\|CANCEL` | `RES_ADM_CLOSE_ROOM` với `0` |
| `REQ_VIEW_HISTORY` | `token` hoặc `token, offset` | `RES_VIEW_HISTORY` với tối đa 50 kết quả của tài khoản |
| `REQ_VIEW_RESULTS` | `token, room_id[, offset]` | `RES_VIEW_RESULTS` với tối đa 50 kết quả trong phạm vi quyền |

`RES_VIEW_RESULTS` trả 8 trường cho mỗi bài theo thứ tự ID phòng, tên phòng, username, ngày nộp, số đúng, tổng câu, điểm và số giây làm bài. Giảng viên chỉ xem phòng mình tạo. ADMIN xem mọi phòng. Sinh viên chỉ nhận kết quả của chính mình trong phòng đã kết thúc. Điểm trả trực tiếp khi nộp có thể xem ngay trong phiên.

`RES_VIEW_HISTORY` bắt đầu bằng `0|số bản ghi`, sau đó là các nhóm 6 trường gồm tên bài, chế độ, ngày nộp, số đúng, tổng câu và điểm. Lịch sử gồm bài luyện tập và bài thi thuộc phòng đã kết thúc. Luyện tập dùng `room_id=0` khi sửa đáp án, nối lại và nộp bài.

Giảng viên được bắt đầu phòng có thí sinh được chỉ định dù sảnh trống. Tất cả dùng hạn chung `start_time + 300 giây`. Sinh viên đang ở sảnh nhận `NOTIFY_EXAM_PREP`. Người vào trong thời gian chuẩn bị nhận thông báo này ngay sau `RES_JOIN_ROOM`. Server giữ đề đến khi nhận `REQ_EXAM_READY` hoặc đến hạn. Khi hết hạn, server từ chối lượt vào mới và ghi một kết quả 0 điểm, 0 giây, `answers_detail={}` cho mỗi thí sinh chưa có phiên và chưa có kết quả. Nếu mọi người vắng mặt, phòng kết thúc. Nếu có người nộp sớm, phòng vẫn mở cho đến khi mọi người có kết quả hoặc quản trị viên can thiệp.

Server gửi riêng từng thí sinh một khung `NOTIFY_START_EXAM`. Đề có dạng `room_id|số giây|tổng câu`, tiếp theo là nhóm `chỉ số|nội dung|A|B|C|D` cho từng câu. Client kiểm tra đủ nhóm, chỉ số và checksum trước khi ACK. Trường checksum trong ACK là số thập phân của `protocol_checksum` trên toàn bộ payload đề đã đóng gói. Đề tối đa 100 câu và phải vừa một khung, kể cả phần bổ sung khi nối lại.

Chuỗi đáp án có một ký tự `A`–`D` hoặc `-` cho mỗi câu theo thứ tự hiển thị. Nếu gửi chuỗi khi nộp, server dùng chuỗi đó làm lựa chọn cuối cùng. Nếu chỉ gửi ID phòng, server chấm từ cache. Khi hết giờ, server gửi `NOTIFY_TIME_OUT` với ID phòng rồi trả kết quả sau khi ghi DB.

Nếu nối lại trước khi phòng bắt đầu, server trả `0|0|LOBBY`. Trong thời gian chuẩn bị, server trả `0|số giây còn lại|PREPARING` và giữ hạn chung. Đồng hồ làm bài cá nhân chạy từ lúc chọn sẵn sàng hoặc hết giờ chuẩn bị. Trạng thái `WAIT_ACK` lưu mốc phát đề ở `answers.issued_at` trong snapshot. Khi hết giờ làm bài hoặc sau 300 giây chờ ACK, server tự nộp. Khi nối lại trong trạng thái này, client cần ACK đề. Với `ACTIVE`, đồng hồ chạy tiếp từ số giây đã đóng băng. Lần mất mạng thứ tư hoặc hết 300 giây ân hạn dẫn đến tự nộp. Khi khởi động lại, server dùng mốc mất mạng đã lưu hoặc thời điểm snapshot cuối nếu phiên đang chạy.

ADMIN có thể bỏ trường hành động để dùng `CLOSE`. Với phòng đang thi, `CLOSE` thu bài của mọi phiên còn lại. Với phòng chờ, `CLOSE` chuyển sang `CANCELLED`. `CANCEL` hủy các phiên chưa nộp. Các kết quả đã ghi vẫn được giữ.

## Kết quả, ngân hàng câu hỏi và quản trị

Trong **Ngân hàng câu hỏi**, giảng viên có thể chọn **Lưu nháp** hoặc **Lưu và gửi duyệt**. Nút **Nhập .txt** gửi cả lô để duyệt sau khi xác nhận. Dùng file UTF-8, mỗi dòng một câu, không có tiêu đề, 11 trường cách nhau bằng Tab theo thứ tự của lệnh 50. Mã môn phải tồn tại và đang mở. Mỗi lượt tối đa 50 câu trong một khung 64 KiB. Nếu một câu lỗi, cả lô bị hủy. Xem [file mẫu](mau-cau-hoi.txt).

Mỗi yêu cầu bắt đầu bằng token. Trong bảng dưới, các trường còn lại được liệt kê theo thứ tự, ngăn cách trên mạng bằng `|`. Offset bắt đầu từ 0. Lịch sử và bảng điểm mặc định dùng offset 0. Ngày hiển thị theo giờ Việt Nam.

| Opcode hex | Trường sau token | Kết quả |
|---|---|---|
| 50 | Mã môn, chủ đề, độ khó 1–3, EXAM/PRACTICE, nội dung, A, B, C, D, đáp án đúng, giải thích | 59 và ID nháp |
| 50 | SEND, sau đó 1–50 nhóm 11 trường như trên | 59 và các ID đang chờ duyệt |
| 55 | ID nháp rồi 11 trường như 50 | 59 và ID |
| 54 | ID nháp | 59 và ID câu chờ duyệt |
| 51 | ID, APPROVED/REJECTED, ghi chú (bắt buộc khi trả lại) | 59 và ID |
| 52 | Mã môn, chuỗi tìm trong chủ đề, độ khó, loại, trạng thái, offset. Để trống bộ lọc nếu bỏ qua | 53 và số câu, sau đó tối đa 5 nhóm 15 trường |
| 56 | Offset | 57 và tối đa 50 nhóm mã, tên, cờ ẩn t/f |
| 58 | ADD/RENAME/HIDE/SHOW, mã môn, tên (để trống khi ẩn hoặc hiện) | 59 và mã môn |
| 78 | Từ ngày, đến ngày (YYYY-MM-DD), username, action, result, ID cuối trang trước (0 khi bắt đầu). Để trống bộ lọc nếu bỏ qua | 79 và tối đa 20 nhóm ID, thời điểm, username, IP, action, result, detail |
| 7A | Không có trường nào sau token | 7B và số ADMIN, TEACHER, STUDENT, phiên online, phòng đang thi, bài nộp hôm nay, câu chờ duyệt |
| 7E | Username cần ngắt | 7F và hai trường 0, OK hoặc 1, OFFLINE |

Mỗi dòng câu hỏi gồm ID, 11 trường như khi soạn, trạng thái, ghi chú từ chối và username tác giả. Chỉ ADMIN xem được mọi câu. TEACHER nhận câu của mình và câu đã duyệt. Lệnh sửa hoặc duyệt sai trạng thái trả `RES_ERROR` với `INVALID_STATE`. Mã 55–59 là phần bổ sung của NetQuiz. Client và server cần cập nhật cùng nhau.

### Duyệt hàng loạt và thông báo

- ADMIN gửi `REQ_REVIEW_QUES` với `token|APPROVE_ALL`. Server duyệt các câu UNDER_REVIEW của tác giả khác trong một câu lệnh và trả số câu đã duyệt qua `RES_SAVED`.
- Với `REQ_NOTIFICATIONS (80)`, gửi `token` để đọc hoặc `token|id` để đánh dấu các thông báo đến ID đó đã đọc. Server lấy người nhận từ phiên. `RES_NOTIFICATIONS (81)` trả tối đa 20 nhóm `id|thời gian|nội dung|số chưa đọc` theo thứ tự mới nhất trước.
- Mật khẩu dài 8–128 ký tự Unicode. Danh sách tài khoản ADMIN chỉ trả trạng thái ACTIVE và LOCKED.
