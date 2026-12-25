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

REQ_ADD_QUESTION thêm usage_type PRACTICE/EXAM; thi và luyện tập chỉ bốc câu APPROVED đúng loại. RES_RECONNECT trả remaining_sec lúc đóng băng; reconnect đặt hạn cá nhân mới bằng now + remaining_sec. Lần mất mạng thứ tư hoặc hết 300 giây ân hạn phải AUTO_SUBMIT. Registry và các handler nghiệp vụ này vẫn chưa được triển khai; helper/RBAC/schema được cập nhật để làm nền tảng, không tự coi opcode đã xử lý thành công.

## Phần cần triển khai tiếp

Giữ nguyên các vấn đề cần chốt tại mục 13 README về giao thức nghiệp vụ, ACK/deadline, cấp ADMIN từ xa và luyện tập. Bảng quyền opcode đã có, nhưng kiểm tra sở hữu phòng, trạng thái bài thi và dữ liệu theo người dùng cần được thêm vào các handler khi phát triển từng module.
