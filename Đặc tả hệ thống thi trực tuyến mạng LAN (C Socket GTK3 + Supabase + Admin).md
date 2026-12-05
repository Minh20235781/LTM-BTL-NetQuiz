# ĐẶC TẢ THIẾT KẾ HỆ THỐNG THI TRỰC TUYẾN PHÂN TÁN QUA MẠNG LAN

**Phiên bản 2.0 — C/Socket/GTK3, cơ sở dữ liệu Supabase (PostgreSQL) và vai trò Quản trị viên (Admin)**

Bộ môn Truyền thông và Mạng máy tính — Chuyên đề Lập trình mạng C/Linux

## Mục tiêu và định hướng tài liệu

Tài liệu này là bản cập nhật của đặc tả hệ thống thi trắc nghiệm trực tuyến phân tán qua mạng LAN. Toàn bộ kiến trúc tầng giao vận (TCP, framing, readn/writen, select() non-blocking), cơ chế giữ phiên, RBAC và giao diện GTK3 được **giữ nguyên**. Phiên bản này chỉ thay đổi hai điểm:

- **Thay lưu trữ file text bằng cơ sở dữ liệu Supabase** (PostgreSQL được quản lý trên đám mây), truy cập từ server C thông qua thư viện libpq.
- **Bổ sung vai trò ADMIN** bên cạnh TEACHER và STUDENT, với các chức năng quản trị người dùng, kiểm duyệt ngân hàng câu hỏi, giám sát hệ thống và kiểm soát phòng thi.

Các phần không thay đổi vẫn được trình bày lại đầy đủ để tài liệu có thể dùng độc lập khi báo cáo.

# CHƯƠNG 1: PHÂN TÍCH THAY ĐỔI VÀ ĐỊNH HƯỚNG KIẾN TRÚC

## 1.1 Tổng hợp các thay đổi so với phiên bản 1.0

| Hạng mục | Phiên bản 1.0 | Phiên bản 2.0 |
| --- | --- | --- |
| Lưu trữ dữ liệu | File text phân cách bằng `\|`, khóa file fcntl() | Supabase PostgreSQL, truy cập qua libpq, giao dịch (transaction) |
| Vai trò | TEACHER, STUDENT | **ADMIN**, TEACHER, STUDENT |
| Tạo tài khoản Teacher | Tự chọn vai trò khi đăng ký | Tự đăng ký chỉ tạo STUDENT; TEACHER do ADMIN tạo hoặc duyệt |
| Duyệt câu hỏi | Giảng viên khác hoặc Trưởng bộ môn duyệt | **ADMIN duyệt**; giảng viên chỉ soạn và gửi duyệt |
| Phân loại câu hỏi | Môn, chủ đề, độ khó, trạng thái duyệt | Thêm **mục đích sử dụng: PRACTICE (luyện tập) hoặc EXAM (thi)** |
| Danh sách phòng thi | Thí sinh thấy mọi phòng đang chờ | Student chỉ thấy phòng được chỉ định; Teacher chỉ thấy phòng do mình tạo; Admin thấy tất cả |
| Đồng hồ khi mất kết nối | Chạy theo đồng hồ server | **Đóng băng** khi mất kết nối, chạy tiếp khi kết nối lại |
| Module lưu trữ | storage\_engine (file I/O) | db\_engine (libpq + hàng đợi truy vấn) |
| Nhật ký | File server\_activity.log | Bảng activity\_logs trên Supabase và file log cục bộ dự phòng |
| Đồng thời dữ liệu | Khóa file fcntl() | Ràng buộc, khóa dòng và giao dịch của PostgreSQL |
| Opcode | 0x01 – 0x61 | Bổ sung quản trị 0x70 – 0x7F, chỉ định thí sinh 0x19 – 0x1C, ngân hàng câu hỏi 0x52 – 0x54 |

## 1.2 Tiếp thu ý kiến người nhận xét (giữ nguyên, có cập nhật)

**Ý kiến 1 — Không dùng Broadcast/UDP cho đề thi và kết quả.** Đề thi và kết quả đòi hỏi độ tin cậy tuyệt đối. UDP không có bắt tay 3 bước, không kiểm soát luồng, không kiểm soát tắc nghẽn và không truyền lại khi mất gói; Broadcast còn gây broadcast storm và mâu thuẫn với yêu cầu đề thi cá nhân hóa (mỗi thí sinh một thứ tự câu hỏi và phương án riêng). *Giải pháp:* dùng hoàn toàn TCP unicast hướng kết nối cho đề thi, câu trả lời và kết quả; server thiết lập một phiên TCP độc lập với từng client.

**Ý kiến 2 — Bản chất byte-stream của TCP.** Một lệnh write() 4096 byte không đảm bảo read() ở đầu kia đọc đủ 4096 byte; dữ liệu có thể bị phân mảnh hoặc dính gói. *Giải pháp:* giao thức ứng dụng có Header nhị phân 16 byte cố định chứa magic, version, opcode, sequence\_id, payload\_length, checksum; dùng cặp hàm readn()/writen() của W. Richard Stevens; đề thi gửi kèm total\_questions và question\_index, client xác nhận bằng ACK sau khi kiểm tra toàn vẹn.

**Ý kiến 3 — Ngân hàng câu hỏi, phân loại và kiểm duyệt.** Câu hỏi được lưu trong bảng `questions` của Supabase, gắn mã môn, chủ đề, độ khó (1: Dễ, 2: Trung bình, 3: Khó), mục đích sử dụng (PRACTICE: chỉ để luyện tập, EXAM: chỉ để thi) và trạng thái kiểm duyệt (DRAFT, UNDER\_REVIEW, APPROVED). Chỉ câu hỏi APPROVED mới được sử dụng: phòng thi chỉ bốc câu EXAM, chế độ luyện tập chỉ bốc câu PRACTICE. Giảng viên soạn câu hỏi, ADMIN là người duyệt; trigger trong cơ sở dữ liệu bắt buộc người duyệt phải có vai trò ADMIN.

**Ý kiến 4 — Module hóa server, bảo mật mật khẩu, quản lý phiên, giữ phiên khi rớt mạng.** Server tách thành 6 module độc lập (Network Engine, Protocol Parser, Auth & Session, Exam Manager, DB Engine, Logger). Mật khẩu băm SHA-256 kết hợp Salt ngẫu nhiên. Session Token 32 ký tự hex, bộ nhớ đệm phiên trong RAM với TTL 300 giây, hỗ trợ REQ\_RECONNECT để khôi phục bài thi; đồng hồ thi của thí sinh được đóng băng khi mất kết nối và chạy tiếp khi kết nối lại.

**Ý kiến 5 — Kiểm soát truy cập theo vai trò (RBAC).** Server kiểm tra vai trò trên từng opcode; client GTK3 nạp giao diện tương ứng sau khi xác thực. Phiên bản này mở rộng thành ma trận ba vai trò (xem mục 5.3).

## 1.3 Môi trường thực thi và ràng buộc công nghệ

- **Ngôn ngữ:** C thuần (C99/C11), chuẩn POSIX.1-2008.
- **Trình biên dịch:** gcc (Ubuntu 11.4.0 hoặc tương thích) trên Ubuntu 22.04 LTS.
- **Giao diện:** GTK+ 3.0 và Cairo 2D để vẽ đồ thị thống kê.
- **Cơ sở dữ liệu:** Supabase (PostgreSQL). Server C truy cập bằng libpq (`libpq-dev`) qua kết nối TLS (`sslmode=require`).
- **Mạng:** LAN với máy chủ Ubuntu có IP tĩnh và nhiều máy trạm; máy chủ cần truy cập Internet để kết nối Supabase. Client **không** kết nối trực tiếp tới Supabase.
- **Cấu hình bí mật:** chuỗi kết nối (DATABASE\_URL) đọc từ biến môi trường hoặc file `.env` có quyền 600, tuyệt đối không commit lên Git.

## 1.4 Nguyên tắc kiến trúc khi dùng Supabase

1. **Chỉ server C nói chuyện với Supabase.** Client GTK3 chỉ nói chuyện với server qua giao thức TCP tự thiết kế. Nhờ vậy khóa truy cập cơ sở dữ liệu không bao giờ nằm trên máy trạm sinh viên.
2. **Không dùng Supabase Auth.** Hệ thống giữ cơ chế đăng nhập riêng (SHA-256 + Salt, Session Token) vì đây là yêu cầu cốt lõi của môn học; Supabase chỉ đóng vai trò cơ sở dữ liệu.
3. **Bật Row Level Security (RLS) và không tạo policy nào** trên mọi bảng. Khi đó API REST (PostgREST) công khai của Supabase không đọc/ghi được dữ liệu; chỉ kết nối trực tiếp bằng vai trò postgres hoặc vai trò riêng của server mới truy cập được.
4. **Không để truy vấn CSDL chặn vòng lặp select().** Truy vấn qua mạng Internet có độ trễ hàng chục mili-giây; phải dùng libpq bất đồng bộ hoặc luồng DB riêng (xem mục 3.4).
5. **Giữ trạng thái phiên thi nóng trong RAM**, ghi xuống CSDL ở các mốc quan trọng (nộp bài, đổi trạng thái phòng), giảm số lần gọi mạng.

# CHƯƠNG 2: THIẾT KẾ TẦNG GIAO VẬN VÀ GIAO THỨC ĐÓNG GÓI DỮ LIỆU

Chương này không thay đổi so với phiên bản 1.0, ngoại trừ danh mục opcode được bổ sung nhóm quản trị.

## 2.1 Bản chất dòng byte của TCP và giải pháp framing

TCP cung cấp dịch vụ dòng byte, không bảo toàn ranh giới thông điệp. Hai hiện tượng kinh điển:

- **Dính gói (sticky packets):** hai lệnh write() liên tiếp A và B có thể được gom và bên nhận đọc cả A và B trong một lần read().
- **Phân mảnh (fragmentation):** một gói 10 KB bị chia theo MSS (thường 1460 byte) thành nhiều segment; một lần read() có thể chỉ trả về một phần.

Giải pháp bắt buộc: (1) hàm writen()/readn() lặp cho đến khi đủ số byte; (2) Length-Prefixed Framing với Header cố định.

```c
// Stevens, UNIX Network Programming Vol 1
ssize_t writen(int fd, const void *vptr, size_t n) {
    size_t nleft = n;
    ssize_t nwritten;
    const char *ptr = (const char *)vptr;
    while (nleft > 0) {
        if ((nwritten = write(fd, ptr, nleft)) <= 0) {
            if (nwritten < 0 && errno == EINTR) nwritten = 0;
            else return -1;
        }
        nleft -= nwritten;
        ptr += nwritten;
    }
    return n;
}

ssize_t readn(int fd, void *vptr, size_t n) {
    size_t nleft = n;
    ssize_t nread;
    char *ptr = (char *)vptr;
    while (nleft > 0) {
        if ((nread = read(fd, ptr, nleft)) < 0) {
            if (errno == EINTR) nread = 0;
            else return -1;
        } else if (nread == 0) {
            break; // EOF
        }
        nleft -= nread;
        ptr += nread;
    }
    return (n - nleft);
}
```

*Lưu ý khi server dùng select() non-blocking:* socket client ở chế độ non-blocking nên server không gọi readn() chặn, mà tích lũy dữ liệu vào bộ đệm riêng của từng client, đủ 16 byte thì phân tích header, đủ payload\_len byte thì xử lý gói (máy trạng thái đọc khung).

## 2.2 Cấu trúc Header nhị phân 16 byte

| Trường | Kích thước | Kiểu | Mô tả |
| --- | --- | --- | --- |
| magic | 2 byte | uint8\_t\[2\] | 0x54, 0x45 ('T','E'), nhận diện gói hợp lệ |
| version | 1 byte | uint8\_t | Phiên bản giao thức, hiện tại 0x01 |
| msg\_type | 1 byte | uint8\_t | Opcode |
| seq\_id | 4 byte | uint32\_t | Số thứ tự gói, network byte order (htonl/ntohl) |
| payload\_len | 4 byte | uint32\_t | Độ dài payload, network byte order, tối đa 64 KB |
| checksum | 2 byte | uint16\_t | Internet Checksum (RFC 1071) trên toàn bộ payload |
| reserved | 2 byte | uint8\_t\[2\] | Dự phòng, đặt 0x00 0x00 |

```c
#include <stdint.h>
#include <string.h>
#define PROTOCOL_MAGIC_0 0x54
#define PROTOCOL_MAGIC_1 0x45
#define PROTOCOL_VERSION 0x01
#define MAX_PAYLOAD_SIZE 65536

#pragma pack(push, 1)
typedef struct {
    uint8_t  magic[2];
    uint8_t  version;
    uint8_t  msg_type;
    uint32_t seq_id;
    uint32_t payload_len;
    uint16_t checksum;
    uint8_t  reserved[2];
} PacketHeader;
#pragma pack(pop)

uint16_t calculate_checksum(const void *data, size_t len) {
    uint32_t sum = 0;
    const uint8_t *p = (const uint8_t *)data;
    while (len > 1) {
        uint16_t w;
        memcpy(&w, p, 2);   // tránh truy cập không căn hàng
        sum += w;
        p += 2; len -= 2;
    }
    if (len == 1) sum += *p;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)(~sum);
}
```

Server từ chối và đóng kết nối nếu magic sai, version không hỗ trợ hoặc payload\_len vượt MAX\_PAYLOAD\_SIZE (chống tràn bộ đệm và tấn công cạn bộ nhớ).

## 2.3 Cơ chế phát đề thi và phát hiện thiếu câu hỏi

1. **Đóng gói:** payload đề thi có dạng `total_questions|question_1|...|question_N`, mỗi câu mang question\_index.
2. **Kiểm tra checksum:** client dùng readn() đọc đủ payload, tính lại checksum và so với header; sai thì gửi REQ\_RESEND\_EXAM.
3. **Kiểm tra chỉ số tuần tự:** client xác nhận có đủ chỉ số 1..N; thiếu câu nào thì gửi REQ\_RETRY\_QUESTION kèm chỉ số câu thiếu.
4. **Bắt tay hoàn tất:** client nhận đủ và hợp lệ thì gửi ACK\_EXAM\_RCV. Chỉ khi đó server mới kích hoạt bộ đếm thời gian thi của thí sinh này.

## 2.4 Danh mục mã lệnh giao thức (Opcode Catalog)

| Opcode | Tên hằng | Chiều | Payload / chức năng |
| --- | --- | --- | --- |
| 0x01 | REQ\_REGISTER | Client → Server | username, password, fullname (vai trò mặc định STUDENT) |
| 0x02 | RES\_REGISTER | Server → Client | status (0: OK, 1: trùng tên, 2: lỗi) |
| 0x03 | REQ\_LOGIN | Client → Server | username, password |
| 0x04 | RES\_LOGIN | Server → Client | status, session\_token, role (ADMIN/TEACHER/STUDENT), fullname |
| 0x05 | REQ\_LOGOUT | Client → Server | session\_token |
| 0x06 | REQ\_RECONNECT | Client → Server | session\_token, last\_room\_id |
| 0x07 | RES\_RECONNECT | Server → Client | status, remaining\_sec (số giây còn lại lúc đóng băng đồng hồ), exam\_state\_data |
| 0x10 | REQ\_CREATE\_ROOM | Teacher → Server | room\_name, subject, num\_q, duration, easy, med, hard |
| 0x11 | RES\_CREATE\_ROOM | Server → Teacher | status, room\_id |
| 0x12 | REQ\_LIST\_ROOMS | Client → Server | (trống); server tự lọc theo vai trò: Student chỉ thấy phòng được chỉ định, Teacher chỉ thấy phòng do mình tạo, Admin thấy tất cả |
| 0x13 | RES\_LIST\_ROOMS | Server → Client | count và thông tin từng phòng |
| 0x14 | REQ\_JOIN\_ROOM | Student → Server | room\_id, session\_token (chỉ phòng đã chỉ định cho thí sinh, trạng thái WAITING) |
| 0x15 | RES\_JOIN\_ROOM | Server → Student | status, room\_name, duration, num\_q |
| 0x16 | REQ\_START\_ROOM | Teacher → Server | room\_id |
| 0x17 | NOTIFY\_START\_EXAM | Server → Student | room\_id, duration, exam\_payload |
| 0x18 | ACK\_EXAM\_RCV | Student → Server | room\_id, total\_q\_rcv, checksum |
| 0x19 | REQ\_ASSIGN\_STUDENTS | Teacher → Server | room\_id, danh sách username thí sinh (thêm hoặc gỡ; chỉ phòng do mình tạo) |
| 0x1A | RES\_ASSIGN\_STUDENTS | Server → Teacher | status, số thí sinh đã chỉ định |
| 0x1B | REQ\_LIST\_STUDENTS | Teacher → Server | từ khóa, phân trang (chỉ trả username và họ tên của STUDENT đang ACTIVE) |
| 0x1C | RES\_LIST\_STUDENTS | Server → Teacher | count và danh sách |
| 0x20 | REQ\_UPDATE\_ANS | Student → Server | room\_id, q\_index, selected\_option |
| 0x21 | RES\_UPDATE\_ANS | Server → Student | status |
| 0x22 | REQ\_SUBMIT\_EXAM | Student → Server | room\_id, all\_answers\_string |
| 0x23 | RES\_SUBMIT\_EXAM | Server → Student | score, correct\_count, total\_q, time\_taken |
| 0x24 | NOTIFY\_TIME\_OUT | Server → Student | room\_id (tự động thu bài) |
| 0x30 | REQ\_PRACTICE | Student → Server | subject, difficulty, num\_q, duration (chỉ bốc câu APPROVED loại PRACTICE) |
| 0x31 | RES\_PRACTICE | Server → Student | đề thi thử kèm đáp án giải thích |
| 0x40 | REQ\_VIEW\_RESULTS | Client → Server | room\_id (Admin: tất cả phòng; Teacher: phòng do mình tạo; Student: kết quả của mình) |
| 0x41 | RES\_VIEW\_RESULTS | Server → Client | danh sách kết quả |
| 0x42 | REQ\_VIEW\_HISTORY | Student → Server | session\_token |
| 0x43 | RES\_VIEW\_HISTORY | Server → Student | count và các bản ghi lịch sử |
| 0x50 | REQ\_ADD\_QUESTION | Teacher → Server | thêm câu hỏi: môn, chủ đề, độ khó, usage\_type (PRACTICE/EXAM), nội dung, 4 phương án, đáp án đúng, giải thích (trạng thái DRAFT) |
| 0x51 | REQ\_REVIEW\_QUES | Admin → Server | duyệt hoặc từ chối câu hỏi: question\_id, quyết định (APPROVED, hoặc REJECTED để trả về DRAFT), ghi chú; chỉ xử lý câu UNDER\_REVIEW |
| 0x52 | REQ\_LIST\_QUESTIONS | Teacher/Admin → Server | bộ lọc môn, chủ đề, độ khó, usage\_type, status (Teacher: câu do mình tạo và câu APPROVED; Admin: tất cả) |
| 0x53 | RES\_LIST\_QUESTIONS | Server → Client | count và danh sách câu hỏi |
| 0x54 | REQ\_SUBMIT\_REVIEW | Teacher → Server | question\_id (DRAFT → UNDER\_REVIEW, chỉ câu do mình tạo) |
| 0x60 | REQ\_PING | Client → Server | timestamp (heartbeat) |
| 0x61 | RES\_PONG | Server → Client | timestamp |
| **0x70** | **REQ\_ADM\_LIST\_USERS** | Admin → Server | bộ lọc role, status, từ khóa, phân trang |
| **0x71** | **RES\_ADM\_LIST\_USERS** | Server → Admin | count và danh sách người dùng |
| **0x72** | **REQ\_ADM\_CREATE\_USER** | Admin → Server | username, password tạm, fullname, role |
| **0x73** | **RES\_ADM\_CREATE\_USER** | Server → Admin | status, user\_id |
| **0x74** | **REQ\_ADM\_UPDATE\_USER** | Admin → Server | user\_id, role mới hoặc status mới (ACTIVE/LOCKED/PENDING) |
| **0x75** | **RES\_ADM\_UPDATE\_USER** | Server → Admin | status |
| **0x76** | **REQ\_ADM\_RESET\_PWD** | Admin → Server | user\_id, mật khẩu tạm mới |
| **0x77** | **RES\_ADM\_RESET\_PWD** | Server → Admin | status |
| **0x78** | **REQ\_ADM\_VIEW\_LOGS** | Admin → Server | bộ lọc thời gian, user, action, phân trang |
| **0x79** | **RES\_ADM\_VIEW\_LOGS** | Server → Admin | danh sách nhật ký |
| **0x7A** | **REQ\_ADM\_STATS** | Admin → Server | (trống) |
| **0x7B** | **RES\_ADM\_STATS** | Server → Admin | số người dùng, số phiên online, số phòng đang thi |
| **0x7C** | **REQ\_ADM\_CLOSE\_ROOM** | Admin → Server | room\_id (cưỡng chế đóng/hủy phòng) |
| **0x7D** | **RES\_ADM\_CLOSE\_ROOM** | Server → Admin | status |
| **0x7E** | **REQ\_ADM\_KICK\_SESSION** | Admin → Server | session\_token hoặc username (ngắt phiên) |
| **0x7F** | **RES\_ADM\_KICK\_SESSION** | Server → Admin | status |
| 0xFF | RES\_ERROR | Server → Client | error\_code (ví dụ PERMISSION\_DENIED, INVALID\_STATE, DB\_ERROR) |

# CHƯƠNG 3: THIẾT KẾ MÁY CHỦ VÀ CƠ CHẾ VÀO/RA SOCKET NÂNG CAO

## 3.1 So sánh các mô hình máy chủ

| Mô hình | Ưu điểm | Nhược điểm | Phù hợp? |
| --- | --- | --- | --- |
| Iterative (Lec04) | Đơn giản | Một thí sinh làm bài 45 phút sẽ treo toàn bộ các client khác | Không |
| Fork-based (Lec05) | Cô lập tiến trình, an toàn | Tốn RAM, khó chia sẻ trạng thái phòng thi nếu không dùng shared memory; phải xử lý SIGCHLD + waitpid(WNOHANG) để tránh zombie; mỗi tiến trình cần một kết nối CSDL riêng | Hạn chế |
| Multi-thread (Lec05) | Nhẹ, chung bộ nhớ | Phải đồng bộ bằng pthread\_mutex\_t để tránh race condition | Khả thi |
| I/O Multiplexing (Lec06, Lec07) | Một luồng, không race condition, hiệu năng cao | Không được để thao tác chặn trong vòng lặp | **Chọn** |

## 3.2 Mô hình được chọn: select() + Non-blocking I/O + luồng DB phụ

Vòng lặp sự kiện chính dùng select() giám sát listenfd, toàn bộ connfd của client và một **đầu đọc của pipe thông báo** từ các luồng DB. Socket đặt chế độ non-blocking bằng fcntl(O\_NONBLOCK). Timeout 1 giây của select() dùng để kiểm tra hết giờ phòng thi, dọn session quá TTL và gửi heartbeat. Toàn bộ trạng thái phòng thi và phiên chỉ được luồng chính truy cập, nên không cần mutex cho các cấu trúc này.

```c
void run_server_event_loop(int listenfd, int db_notify_rd) {
    int maxfd, maxi, i, sockfd, nready, client[FD_SETSIZE];
    fd_set rset, allset;
    struct timeval tv;

    fcntl(listenfd, F_SETFL, fcntl(listenfd, F_GETFL, 0) | O_NONBLOCK);
    fcntl(db_notify_rd, F_SETFL, fcntl(db_notify_rd, F_GETFL, 0) | O_NONBLOCK);

    maxfd = (listenfd > db_notify_rd) ? listenfd : db_notify_rd;
    maxi = -1;
    for (i = 0; i < FD_SETSIZE; i++) client[i] = -1;
    FD_ZERO(&allset);
    FD_SET(listenfd, &allset);
    FD_SET(db_notify_rd, &allset);

    while (server_running) {
        rset = allset;
        tv.tv_sec = 1; tv.tv_usec = 0;
        nready = select(maxfd + 1, &rset, NULL, NULL, &tv);
        if (nready < 0) {
            if (errno == EINTR) continue;
            perror("select()");
            break;
        }
        check_and_process_exam_timeouts();   // hết giờ phòng thi (bỏ qua phiên đang bị đóng băng)
        expire_disconnected_sessions();       // quá TTL 300 giây: tự động nộp bài với đáp án đã chọn

        if (FD_ISSET(db_notify_rd, &rset)) {  // kết quả từ luồng DB
            drain_pipe(db_notify_rd);
            dispatch_db_results();            // gửi phản hồi về client tương ứng
        }
        if (FD_ISSET(listenfd, &rset)) {
            struct sockaddr_in cliaddr;
            socklen_t clilen = sizeof(cliaddr);
            int connfd = accept(listenfd, (struct sockaddr *)&cliaddr, &clilen);
            if (connfd >= 0) {
                fcntl(connfd, F_SETFL, fcntl(connfd, F_GETFL, 0) | O_NONBLOCK);
                for (i = 0; i < FD_SETSIZE; i++)
                    if (client[i] < 0) { client[i] = connfd; break; }
                if (i == FD_SETSIZE) {
                    close(connfd);
                } else {
                    FD_SET(connfd, &allset);
                    if (connfd > maxfd) maxfd = connfd;
                    if (i > maxi) maxi = i;
                    char ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &cliaddr.sin_addr, ip, sizeof(ip));
                    log_activity("CONNECT", ip, "Client đã kết nối");
                }
            }
        }
        for (i = 0; i <= maxi; i++) {
            if ((sockfd = client[i]) < 0) continue;
            if (FD_ISSET(sockfd, &rset)) {
                int status = handle_client_readable(sockfd); // đọc vào bộ đệm, ghép khung
                if (status <= 0) {
                    handle_client_disconnect(sockfd);        // giữ phiên, chỉ đặt fd = -1
                    close(sockfd);
                    FD_CLR(sockfd, &allset);
                    client[i] = -1;
                }
            }
        }
    }
}
```

`handle_client_readable()` đọc non-blocking vào bộ đệm riêng của client; đủ 16 byte thì phân tích header, đủ payload\_len byte thì xử lý một gói hoàn chỉnh. Dữ liệu gửi đi được xếp vào hàng đợi ghi của client và đẩy bằng writen() khi socket sẵn sàng (hoặc dùng writefds của select()).

## 3.3 Phân tách server thành 6 module độc lập

- **Module 1 — network\_engine (.c/.h):** socket, bind, listen, vòng lặp select(), non-blocking, timeout, pipe thông báo từ luồng DB.
- **Module 2 — protocol\_parser (.c/.h):** đóng gói/giải mã Header-Payload, kiểm tra magic, checksum, readn()/writen().
- **Module 3 — auth\_session (.c/.h):** đăng ký, đăng nhập, băm SHA-256 + Salt, Session Token, quản lý danh sách phiên, khôi phục phiên, kiểm tra RBAC theo opcode.
- **Module 4 — exam\_manager (.c/.h):** phòng thi, xáo trộn câu hỏi, làm bài, nộp bài, chấm điểm, chế độ luyện tập.
- **Module 5 — db\_engine (.c/.h):** *thay cho storage\_engine.* Kết nối Supabase bằng libpq, hàng đợi công việc, nhóm luồng DB, toàn bộ câu truy vấn có tham số.
- **Module 6 — logger (.c/.h):** ghi log ra console và file cục bộ; đẩy bản ghi sang bảng activity\_logs qua db\_engine theo lô.

## 3.4 Tích hợp Supabase mà không chặn vòng lặp select()

Mỗi truy vấn tới Supabase đi qua Internet nên có độ trễ từ vài chục đến vài trăm mili-giây. Nếu gọi PQexec() ngay trong vòng lặp select(), toàn bộ client sẽ bị đứng. Thiết kế đề xuất:

1. **Nhóm luồng DB (4 luồng):** mỗi luồng giữ một kết nối PGconn riêng, lấy công việc từ hàng đợi (pthread\_mutex\_t + pthread\_cond\_t).
2. **Luồng chính chỉ đẩy công việc và nhận kết quả.** Luồng DB không bao giờ đụng vào session cache, phòng thi hay socket; nó chỉ trả về dữ liệu.
3. **Pipe tự thông báo (self-pipe):** xong việc, luồng DB đẩy kết quả vào hàng đợi kết quả rồi ghi 1 byte vào pipe. Đầu đọc của pipe nằm trong tập readfds của select(), nên luồng chính được đánh thức ngay.
4. **Chỉ luồng chính gửi dữ liệu ra socket**, tránh hai luồng ghi xen kẽ làm hỏng khung tin.
5. **Không đưa các thao tác nóng vào DB đồng bộ:** REQ\_UPDATE\_ANS chỉ cập nhật Session Cache trong RAM, đáp án được ghi xuống DB khi nộp bài (và theo chu kỳ ngắn vào bảng exam\_session\_snapshots).

```c
typedef struct DbJob {
    int fd; uint32_t seq_id; uint8_t opcode;
    char *payload; struct DbJob *next;
} DbJob;

typedef struct DbResult {
    int fd; uint32_t seq_id; uint8_t opcode;
    char *payload; size_t len; struct DbResult *next;
} DbResult;

static int notify_pipe[2];   // [0] đưa vào select(), [1] luồng DB ghi

void *db_worker_main(void *arg) {
    (void)arg;
    PGconn *conn = db_connect();   // PQconnectdb(getenv("DATABASE_URL"))
    for (;;) {
        DbJob *job = job_queue_pop_blocking();
        if (PQstatus(conn) != CONNECTION_OK) PQreset(conn);
        DbResult *res = dispatch_db_job(conn, job);
        result_queue_push(res);
        write(notify_pipe[1], "x", 1);
        free_job(job);
    }
    return NULL;
}
```

Truy vấn luôn dùng tham số (`$1`, `$2`, ...) thông qua PQexecParams() để chống SQL Injection:

```c
const char *params[1] = { username };
PGresult *r = PQexecParams(conn,
    "SELECT id, salt, password_hash, full_name, role, status "
    "FROM users WHERE username = $1",
    1, NULL, params, NULL, NULL, 0);
if (PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1) {
    // trả dòng dữ liệu về luồng chính để so khớp mã băm
}
PQclear(r);
```

**Chuỗi kết nối.** Dùng Supabase connection pooler ở chế độ *session* (cổng 5432) hoặc kết nối trực tiếp, kèm `sslmode=require`:

`postgresql://postgres.<project-ref>:<mat-khau-db>@<host-pooler>:5432/postgres?sslmode=require`

Chế độ *transaction* (cổng 6543) không hỗ trợ prepared statement theo phiên, nên chỉ dùng khi chỉ gọi PQexecParams() không đặt tên.

**Xử lý lỗi và chịu lỗi CSDL.** Khi mất kết nối Supabase, luồng DB gọi PQreset() và thử lại tối đa 3 lần (chờ tăng dần); nếu vẫn lỗi, server trả RES\_ERROR(DB\_ERROR) cho client chứ không treo. Các bài thi đang diễn ra vẫn tiếp tục chạy trong RAM, kết quả nộp bài được giữ trong hàng đợi và ghi lại khi kết nối phục hồi.

# CHƯƠNG 4: THIẾT KẾ CƠ SỞ DỮ LIỆU SUPABASE (POSTGRESQL)

## 4.1 Tổng quan lược đồ

Dữ liệu thay cho các file text của phiên bản 1.0 như sau: users.txt → bảng `users`; questions.txt → `questions` và `subjects`; exam\_rooms.txt → `exam_rooms` và `room_participants`; exam\_results.txt và user\_history.txt → `exam_results`; server\_activity.log → `activity_logs`. Bảng `exam_session_snapshots` là phần bổ sung phục vụ chịu lỗi.

| Bảng | Mục đích | Khóa / ràng buộc chính |
| --- | --- | --- |
| users | Tài khoản, vai trò, trạng thái | username UNIQUE; role ∈ {ADMIN, TEACHER, STUDENT}; status ∈ {ACTIVE, PENDING, LOCKED} |
| subjects | Danh mục môn học | code PRIMARY KEY |
| questions | Ngân hàng câu hỏi | difficulty 1–3; usage\_type ∈ {PRACTICE, EXAM}; status ∈ {DRAFT, UNDER\_REVIEW, APPROVED}; approved\_by phải là ADMIN (trigger) |
| exam\_rooms | Phòng thi | room\_code UNIQUE; status ∈ {WAITING, RUNNING, FINISHED, CANCELLED} |
| room\_participants | Thí sinh được chỉ định vào phòng, kèm trạng thái ASSIGNED/JOINED | PRIMARY KEY (room\_id, user\_id) |
| exam\_results | Kết quả thi chính thức và luyện tập | UNIQUE (room\_id, user\_id) khi room\_id không null |
| exam\_session\_snapshots | Ảnh chụp phiên đang thi, phục hồi khi server khởi động lại | token PRIMARY KEY |
| activity\_logs | Nhật ký hoạt động | id BIGSERIAL |

## 4.2 Mã SQL khởi tạo

```sql
create extension if not exists pgcrypto;

create table users (
  id             uuid primary key default gen_random_uuid(),
  username       text unique not null check (username ~ '^[A-Za-z0-9_.-]{3,32}$'),
  salt           text not null,
  password_hash  char(64) not null,
  full_name      text not null,
  role           text not null check (role in ('ADMIN','TEACHER','STUDENT')),
  status         text not null default 'ACTIVE'
                 check (status in ('ACTIVE','PENDING','LOCKED')),
  failed_attempts int not null default 0,
  must_change_pwd boolean not null default false,
  created_at     timestamptz not null default now(),
  last_login_at  timestamptz
);

create table subjects (
  code text primary key,
  name text not null
);

create table questions (
  id           bigserial primary key,
  subject_code text not null references subjects(code),
  topic        text not null,
  difficulty   smallint not null check (difficulty between 1 and 3),
  usage_type   text not null check (usage_type in ('PRACTICE','EXAM')),
  content      text not null,
  opt_a text not null, opt_b text not null,
  opt_c text not null, opt_d text not null,
  correct_opt  char(1) not null check (correct_opt in ('A','B','C','D')),
  explanation  text,
  review_note  text,
  status       text not null default 'DRAFT'
               check (status in ('DRAFT','UNDER_REVIEW','APPROVED')),
  created_by   uuid not null references users(id),
  approved_by  uuid references users(id),
  created_at   timestamptz not null default now(),
  approved_at  timestamptz,
  -- approved_by phải là ADMIN: cưỡng chế bởi trigger trg_question_approver bên dưới
  check (status <> 'APPROVED' or approved_by is not null)
);
create index idx_q_pick on questions(usage_type, subject_code, difficulty)
  where status = 'APPROVED';

create or replace function enforce_question_approver() returns trigger as $$
begin
  if new.status = 'APPROVED' and not exists (
      select 1 from users where id = new.approved_by and role = 'ADMIN') then
    raise exception 'Chỉ ADMIN mới được duyệt câu hỏi';
  end if;
  return new;
end $$ language plpgsql;

create trigger trg_question_approver
  before insert or update on questions
  for each row execute function enforce_question_approver();

create table exam_rooms (
  id            bigserial primary key,
  room_code     text unique not null,
  name          text not null,
  subject_code  text not null references subjects(code),
  num_questions int not null check (num_questions > 0),
  duration_min  int not null check (duration_min > 0),
  easy_count int not null default 0,
  med_count  int not null default 0,
  hard_count int not null default 0,
  status     text not null default 'WAITING'
             check (status in ('WAITING','RUNNING','FINISHED','CANCELLED')),
  start_time timestamptz,
  end_time   timestamptz,
  created_by uuid not null references users(id),
  closed_by  uuid references users(id),
  check (easy_count + med_count + hard_count = num_questions)
);

create table room_participants (
  room_id   bigint references exam_rooms(id) on delete cascade,
  user_id   uuid   references users(id),
  assigned_by uuid references users(id),
  assigned_at timestamptz not null default now(),
  join_status text not null default 'ASSIGNED'
              check (join_status in ('ASSIGNED','JOINED')),
  joined_at   timestamptz,
  primary key (room_id, user_id)
);

create index idx_rp_user on room_participants(user_id);
create index idx_room_creator on exam_rooms(created_by);

create table exam_results (
  id              bigserial primary key,
  room_id         bigint references exam_rooms(id),   -- NULL nếu là luyện tập
  user_id         uuid not null references users(id),
  mode            text not null check (mode in ('EXAM','PRACTICE')),
  score           numeric(4,2) not null,
  correct_count   int not null,
  total_questions int not null,
  time_taken_sec  int not null,
  submitted_at    timestamptz not null default now(),
  answers_detail  jsonb not null     -- {"101":"A","102":"B",...}
);
create unique index uq_result_room_user on exam_results(room_id, user_id)
  where room_id is not null;
create index idx_result_user_time on exam_results(user_id, submitted_at);

create table exam_session_snapshots (
  token         char(32) primary key,
  user_id       uuid not null references users(id),
  room_id       bigint not null references exam_rooms(id),
  question_ids  jsonb not null,
  answers       jsonb not null,
  remaining_sec int not null,          -- giây còn lại lúc đóng băng
  paused        boolean not null default true,
  disconnect_count int not null default 0,
  updated_at    timestamptz not null default now()
);

create table activity_logs (
  id        bigserial primary key,
  ts        timestamptz not null default now(),
  ip        text,
  username  text,
  action    text not null,
  result    text not null,
  detail    text
);
create index idx_log_ts on activity_logs(ts desc);

-- Bảo mật: bật RLS, không tạo policy, thu hồi quyền của API công khai
alter table users                  enable row level security;
alter table subjects               enable row level security;
alter table questions              enable row level security;
alter table exam_rooms             enable row level security;
alter table room_participants      enable row level security;
alter table exam_results           enable row level security;
alter table exam_session_snapshots enable row level security;
alter table activity_logs          enable row level security;
revoke all on all tables in schema public from anon, authenticated;
```

## 4.3 Các truy vấn nghiệp vụ quan trọng

**Bốc câu hỏi ngẫu nhiên đúng cơ cấu độ khó** (chỉ lấy câu APPROVED; $3 = 'EXAM' cho phòng thi, 'PRACTICE' cho luyện tập), gọi ba lần cho độ khó 1, 2, 3:

```sql
select id from questions
where subject_code = $1 and difficulty = $2
  and usage_type = $3 and status = 'APPROVED'
order by random() limit $4;
```

**Bắt đầu ca thi nguyên tử** (chống hai lần bấm hoặc hai giảng viên cùng bắt đầu):

```sql
update exam_rooms set status = 'RUNNING', start_time = now()
where id = $1 and status = 'WAITING' returning id;
```

**Nộp bài không bị ghi trùng** (nộp tay đồng thời với tự thu bài):

```sql
insert into exam_results(room_id,user_id,mode,score,correct_count,
                         total_questions,time_taken_sec,answers_detail)
values ($1,$2,'EXAM',$3,$4,$5,$6,$7::jsonb)
on conflict (room_id, user_id) where room_id is not null do nothing
returning id;
```

**Phê duyệt câu hỏi** (chỉ ADMIN được duyệt, trigger trong cơ sở dữ liệu cưỡng chế điều này; từ chối thì trả về DRAFT kèm ghi chú):

```sql
update questions set status='APPROVED', approved_by=$2, approved_at=now()
where id=$1 and status = 'UNDER_REVIEW'
returning id;

-- Từ chối: trả câu hỏi về DRAFT kèm ghi chú của ADMIN
update questions set status='DRAFT', review_note=$3
where id=$1 and status = 'UNDER_REVIEW'
returning id;
```

**Danh sách phòng thi theo vai trò.** Server chọn câu truy vấn theo vai trò lưu trong session, không bao giờ tin vai trò hay user\_id do client gửi lên:

```sql
-- STUDENT: chỉ phòng được chỉ định cho mình
select r.* from exam_rooms r
join room_participants p on p.room_id = r.id
where p.user_id = $1 order by r.id desc;

-- TEACHER: chỉ phòng do mình tạo
select * from exam_rooms where created_by = $1 order by id desc;

-- ADMIN: tất cả phòng
select * from exam_rooms order by id desc;
```

**Tạo tài khoản ADMIN đầu tiên.** Không có opcode nào tạo được ADMIN từ xa. Tài khoản ADMIN đầu tiên được tạo bằng lệnh chạy cục bộ trên máy chủ, mật khẩu nhập từ terminal không hiện ký tự:

`./bin/exam_server --create-admin admin01`

Lệnh này sinh Salt, băm SHA-256 rồi INSERT với role = 'ADMIN' và must\_change\_pwd = true.

# CHƯƠNG 5: QUẢN LÝ PHIÊN, BẢO MẬT VÀ KHẢ NĂNG CHỊU LỖI

## 5.1 Bảo mật mật khẩu với Salt và SHA-256

Hệ thống không bao giờ lưu mật khẩu ở dạng văn bản rõ, kể cả trong Supabase.

1. **Sinh Salt:** khi tạo tài khoản, server đọc 8 byte ngẫu nhiên từ /dev/urandom và mã hóa hex (16 ký tự).
2. **Băm:** `hash = SHA-256(password + salt)`, lưu 64 ký tự hex vào cột `password_hash`, Salt lưu ở cột `salt`. Có thể lặp băm nhiều vòng (ví dụ 10.000 vòng) để làm chậm tấn công dò mật khẩu.
3. **Xác thực:** lấy salt và hash từ bảng users, băm lại mật khẩu nhập vào rồi so sánh bằng hàm so sánh thời gian không đổi (constant-time) để tránh tấn công timing.
4. **Chống dò mật khẩu:** cột `failed_attempts` tăng sau mỗi lần sai; đạt 5 lần thì `status = 'LOCKED'`, chỉ ADMIN mở khóa được. Đăng nhập thành công thì đặt lại về 0.
5. **Mật khẩu tạm:** tài khoản do ADMIN tạo hoặc đặt lại có `must_change_pwd = true`, client buộc đổi mật khẩu ở lần đăng nhập đầu.

Mật khẩu đi trên LAN qua kết nối TCP của giao thức tự thiết kế. Đây là giới hạn đã biết của phạm vi môn học; hướng mở rộng là bọc kết nối bằng TLS (OpenSSL) hoặc dùng cơ chế thách thức–phản hồi (challenge-response). Kết nối từ server tới Supabase luôn dùng TLS.

## 5.2 Giữ phiên và khôi phục khi rớt mạng (Session Resumption)

- **Bước 1 — Cấp Session Token:** đăng nhập thành công, server sinh token 32 ký tự hex ngẫu nhiên (từ /dev/urandom) và gửi cho client; mọi thông điệp sau đó gắn kèm token.
- **Bước 2 — Session Cache trong RAM:** server giữ token, username, role, phòng thi, danh sách câu hỏi của thí sinh, đáp án đã chọn, thời gian còn lại (`remaining_sec`), cờ đóng băng (`paused`) và `last_active_time`. Mỗi lần đổi đáp án, REQ\_UPDATE\_ANS cập nhật ngay vào cache.
- **Bước 3 — Phát hiện đứt kết nối và đóng băng đồng hồ:** select() thấy read() trả về 0 hoặc ECONNRESET, server **không hủy phiên**. Server **đóng băng đồng hồ thi** của thí sinh đó: tính `remaining_sec = exam_end_time − now`, đặt `paused = 1` và `current_socket_fd = -1`, tăng `disconnect_count`, rồi bắt đầu bộ đếm ân hạn TTL = 300 giây. Thời gian mất kết nối **không bị trừ** vào quỹ thời gian làm bài.
- **Bước 4 — Khôi phục và cho đồng hồ chạy tiếp:** client gửi REQ\_RECONNECT kèm token và room\_id; server gắn socket mới vào phiên cũ, đặt `exam_end_time = now + remaining_sec`, `paused = 0`, rồi gửi lại đề thi, các câu đã chọn và `remaining_sec`. Giao diện hiển thị đúng số giây còn lại như lúc rớt mạng.
- **Bước 5 — Giới hạn chống lạm dụng:** vì đồng hồ dừng khi mất kết nối, mỗi ca thi cho phép tối đa 3 lần mất kết nối và mỗi lần chờ tối đa 300 giây. Vượt ân hạn hoặc vượt số lần, server tự nộp bài với các đáp án đã chọn (ghi log AUTO\_SUBMIT). Mọi lần mất và nối lại kèm IP và thời lượng đều ghi vào `activity_logs` để ADMIN đối chiếu. Phòng chỉ chuyển FINISHED khi mọi phiên đã nộp hoặc bị tự nộp.
- **Bước 6 — Ảnh chụp phiên vào Supabase:** server ghi định kỳ (khoảng 10 giây, theo lô, chỉ phiên có thay đổi) trạng thái phiên đang thi vào bảng `exam_session_snapshots`, gồm câu hỏi, đáp án, `remaining_sec` và `paused`. Nếu tiến trình server khởi động lại, các phiên còn hạn được nạp lại ở trạng thái đóng băng, chờ thí sinh REQ\_RECONNECT.

```c
#define ROLE_TEACHER 1
#define ROLE_STUDENT 2
#define ROLE_ADMIN   3

typedef struct {
    char   session_token[33];
    char   user_id[37];         // uuid
    char   username[32];
    int    role;                // ROLE_*
    int    current_socket_fd;   // -1 nếu đang tạm ngắt
    long   current_room_id;
    int    exam_status;         // 0: chờ, 1: đang thi, 2: đã nộp
    time_t last_active_time;    // kiểm tra TTL
    time_t exam_end_time;       // mốc kết thúc (chỉ có nghĩa khi paused == 0)
    int    remaining_sec;       // giây còn lại, giữ nguyên khi đóng băng
    int    paused;              // 1: đồng hồ đang đóng băng (mất kết nối)
    int    disconnect_count;    // số lần mất kết nối trong ca thi
    int    total_questions;
    int    question_ids[100];
    char   answers[100];        // 'A'..'D' hoặc 0
    int    dirty;               // cần ghi snapshot
} UserSession;
```

Hai hàm đóng băng và cho đồng hồ chạy tiếp, do luồng chính gọi khi select() phát hiện đứt kết nối và khi nhận REQ\_RECONNECT hợp lệ:

```c
void session_freeze(UserSession *s) {
    if (s->exam_status != 1 || s->paused) return;
    s->remaining_sec = (int)difftime(s->exam_end_time, time(NULL));
    if (s->remaining_sec < 0) s->remaining_sec = 0;
    s->paused = 1;
    s->current_socket_fd = -1;
    s->last_active_time = time(NULL);   // bắt đầu đếm ân hạn 300 giây
    s->disconnect_count++;
    s->dirty = 1;
}

int session_resume(UserSession *s, int new_fd) {
    if (!s->paused) return -1;
    s->exam_end_time = time(NULL) + s->remaining_sec;
    s->paused = 0;
    s->current_socket_fd = new_fd;
    s->dirty = 1;
    return s->remaining_sec;            // gửi trong RES_RECONNECT
}
```

## 5.3 Ma trận phân quyền ba vai trò (RBAC)

Quyền được kiểm tra tại tầng xử lý opcode của server, trước khi chạm vào dữ liệu. Vai trò sai trả về `RES_ERROR(PERMISSION_DENIED)` và ghi log.

| Chức năng | ADMIN | TEACHER | STUDENT |
| --- | --- | --- | --- |
| Đăng nhập | Có | Có | Có |
| Tự đăng ký tài khoản | Không (tạo bằng lệnh cục bộ) | Không (do ADMIN tạo) | Có (chỉ tạo STUDENT) |
| Quản lý người dùng: tạo, khóa, mở khóa, đổi vai trò, đặt lại mật khẩu | **Toàn quyền** | Không | Không |
| Quản lý danh mục môn học | **Toàn quyền** | Chỉ xem | Chỉ xem |
| Xem nhật ký hệ thống và thống kê toàn hệ thống | **Có** | Không | Không |
| Ngắt phiên người dùng, đóng/hủy phòng thi cưỡng chế | **Có** | Không | Không |
| Xem ngân hàng câu hỏi | Tất cả câu hỏi, mọi trạng thái (chỉ đọc) | Câu do mình tạo (mọi trạng thái) và câu APPROVED | Không |
| Thêm và sửa câu hỏi (DRAFT), chọn loại PRACTICE hoặc EXAM | Không | Có | Không |
| Gửi câu hỏi đi duyệt (DRAFT → UNDER\_REVIEW) | Không | Có (câu của mình) | Không |
| Duyệt câu hỏi (APPROVED, hoặc từ chối kèm ghi chú) | **Có (duy nhất)** | Không | Không |
| Tạo phòng thi và chỉ định thí sinh | Không | Có | Không |
| Bắt đầu ca thi | Không | Có (chủ phòng) | Không |
| Xem danh sách phòng thi | Tất cả phòng | Chỉ phòng do mình tạo | Chỉ phòng được chỉ định cho mình |
| Vào sảnh phòng thi | Xem trạng thái | Giám sát phòng của mình | Có (phòng được chỉ định, trạng thái WAITING) |
| Làm bài, đổi đáp án, nộp sớm | Không | Không | Có (phòng của mình, trong giờ thi) |
| Luyện tập tự do (chỉ câu PRACTICE) | Không | Có | Có |
| Xem kết quả phòng thi | Tất cả phòng | Các phòng do mình tạo | Chỉ của chính mình, sau khi phòng kết thúc |
| Lịch sử và đồ thị | Thống kê toàn hệ thống | Phổ điểm theo phòng của mình | Tiến độ cá nhân |

**Nguyên tắc thiết kế:**

- **Phân tách nhiệm vụ.** giảng viên soạn câu hỏi nhưng không tự duyệt; ADMIN duyệt câu hỏi và quản trị hệ thống nhưng không soạn đề, không làm bài, không tạo hay bắt đầu phòng thi. Nhờ vậy người soạn và người duyệt luôn là hai vai trò khác nhau, quyền quản trị không lẫn với quyền nghiệp vụ và dễ kiểm toán.
- **Kiểm tra hai lớp.** Lớp 1: bảng quyền theo opcode (bitmask vai trò). Lớp 2: kiểm tra sở hữu trong handler (giảng viên có sở hữu phòng không, thí sinh có thuộc phòng không).
- **Bảo vệ chống tự phá hủy.** ADMIN không thể tự khóa mình, tự hạ quyền mình, và không thể khóa hoặc hạ quyền ADMIN cuối cùng của hệ thống.
- **Mọi hành động ADMIN đều ghi log** (ai, làm gì, lên đối tượng nào, kết quả).
- **Hiển thị client theo vai trò.** Client chỉ là lớp trình bày; quyền thực sự luôn do server quyết định.

```c
#define R_STU 0x01
#define R_TCH 0x02
#define R_ADM 0x04

typedef struct { uint8_t opcode; uint8_t roles; } OpPerm;

static const OpPerm perm_table[] = {
    { REQ_CREATE_ROOM,      R_TCH },
    { REQ_ASSIGN_STUDENTS,  R_TCH },
    { REQ_LIST_STUDENTS,    R_TCH },
    { REQ_LIST_ROOMS,       R_STU | R_TCH | R_ADM },
    { REQ_START_ROOM,       R_TCH },
    { REQ_JOIN_ROOM,        R_STU },
    { REQ_SUBMIT_EXAM,      R_STU },
    { REQ_PRACTICE,         R_STU | R_TCH },
    { REQ_VIEW_RESULTS,     R_STU | R_TCH | R_ADM },
    { REQ_ADD_QUESTION,     R_TCH },
    { REQ_SUBMIT_REVIEW,    R_TCH },
    { REQ_LIST_QUESTIONS,   R_TCH | R_ADM },
    { REQ_REVIEW_QUES,      R_ADM },
    { REQ_ADM_LIST_USERS,   R_ADM },
    { REQ_ADM_CREATE_USER,  R_ADM },
    { REQ_ADM_UPDATE_USER,  R_ADM },
    { REQ_ADM_RESET_PWD,    R_ADM },
    { REQ_ADM_VIEW_LOGS,    R_ADM },
    { REQ_ADM_STATS,        R_ADM },
    { REQ_ADM_CLOSE_ROOM,   R_ADM },
    { REQ_ADM_KICK_SESSION, R_ADM },
    /* ... các opcode còn lại */
};

int check_permission(uint8_t opcode, int role) {
    uint8_t bit = (role == ROLE_ADMIN) ? R_ADM : (role == ROLE_TEACHER) ? R_TCH : R_STU;
    for (size_t i = 0; i < sizeof(perm_table)/sizeof(perm_table[0]); i++)
        if (perm_table[i].opcode == opcode) return (perm_table[i].roles & bit) != 0;
    return 0;   // opcode lạ: từ chối mặc định
}
```

# CHƯƠNG 6: THIẾT KẾ CHI TIẾT CÁC TÍNH NĂNG VÀ LUỒNG NGHIỆP VỤ

## 6.1 Chế độ phòng thi chính thức (Exam Mode)

1. **Tạo phòng thi và chỉ định thí sinh:** giảng viên nhập tên phòng, môn, số câu, thời gian, cơ cấu độ khó (ví dụ 10 dễ, 7 trung bình, 3 khó). Server kiểm tra tổng cơ cấu bằng số câu và kiểm tra ngân hàng có đủ câu APPROVED loại EXAM, rồi INSERT vào `exam_rooms` (trạng thái WAITING, `created_by` là giảng viên). Giảng viên chọn danh sách thí sinh cho phòng (REQ\_LIST\_STUDENTS, REQ\_ASSIGN\_STUDENTS); server ghi vào `room_participants` với `join_status = ASSIGNED`.
2. **Sảnh chờ và tham gia:** thí sinh chỉ thấy các phòng được chỉ định cho mình; với phòng WAITING nhấn "Tham gia" để vào sảnh (`join_status = JOINED`). Server từ chối REQ\_JOIN\_ROOM nếu thí sinh không nằm trong danh sách của phòng. Giảng viên chỉ thấy và chỉ điều khiển các phòng do mình tạo.
3. **Khởi động ca thi:** giảng viên chủ phòng nhấn "Bắt đầu". Server cập nhật phòng sang RUNNING bằng câu UPDATE có điều kiện (nguyên tử), bốc ngẫu nhiên câu hỏi APPROVED loại EXAM theo cơ cấu, xáo trộn thứ tự câu và phương án A/B/C/D riêng cho từng thí sinh đã vào sảnh, gửi NOTIFY\_START\_EXAM qua TCP unicast tới từng socket.
4. **Làm bài:** đồng hồ đếm ngược do server giữ; mỗi lần đổi đáp án client gửi REQ\_UPDATE\_ANS để lưu vào Session Cache. Khi thí sinh mất kết nối, đồng hồ của riêng thí sinh đó **đóng băng** và chạy tiếp từ số giây còn lại sau khi kết nối lại (mục 5.2).
5. **Nộp bài hoặc hết giờ:** thí sinh nộp sớm hoặc server gửi NOTIFY\_TIME\_OUT khi hết giờ. Chấm điểm thang 10: `điểm = số câu đúng / tổng số câu × 10`. Kết quả được INSERT vào `exam_results` (ràng buộc UNIQUE chống ghi trùng) rồi trả về client. Khi mọi thí sinh đã nộp hoặc bị tự nộp (hết giờ, quá ân hạn mất kết nối), phòng chuyển sang FINISHED.

## 6.2 Chế độ luyện tập (Practice Mode)

Sinh viên tự chọn môn, độ khó (hoặc ngẫu nhiên), số câu (10, 20, 30) và thời gian, gửi REQ\_PRACTICE. Server chỉ bốc câu APPROVED loại PRACTICE (câu loại EXAM không bao giờ xuất hiện ở đây, nên đề thi thật không bị lộ qua đáp án và giải thích của chế độ luyện tập), chấm điểm sau khi nộp, trả về điểm, số câu đúng và giải thích từng câu. Kết quả được lưu vào `exam_results` với `mode = 'PRACTICE'` và `room_id = NULL` để vẽ biểu đồ tiến độ.

## 6.3 Quy trình kiểm duyệt ngân hàng câu hỏi hai bước

- **Bước 1 — Giảng viên soạn:** nhập câu hỏi, chọn mục đích sử dụng (PRACTICE hoặc EXAM), lưu ở trạng thái DRAFT, rồi bấm "Gửi duyệt" để chuyển sang UNDER\_REVIEW. Câu DRAFT và UNDER\_REVIEW tuyệt đối không được đưa vào đề thi hay luyện tập.
- **Bước 2 — ADMIN duyệt:** ADMIN mở giao diện "Duyệt câu hỏi", kiểm tra nội dung, đáp án, độ khó và mục đích sử dụng, rồi "Phê duyệt" (APPROVED) hoặc "Từ chối" kèm ghi chú (trả về DRAFT). Giảng viên không tự duyệt được câu hỏi nào; trigger trong cơ sở dữ liệu từ chối mọi bản ghi APPROVED có người duyệt không phải ADMIN.
- **Phân tách PRACTICE và EXAM:** phòng thi chỉ bốc câu EXAM, luyện tập chỉ bốc câu PRACTICE. Chế độ luyện tập hiển thị đáp án và giải thích sau khi nộp, nên hai nhóm được tách riêng để đề thi thật không bị lộ. Câu cần dùng ở cả hai chế độ thì soạn thành hai câu riêng.

## 6.4 Lịch sử và đồ thị thống kê (Cairo)

- **Biểu đồ cột:** phổ điểm cả lớp trong một phòng (0–2, 2–4, 4–6, 6–8, 8–10) cho giảng viên và admin. Dữ liệu lấy bằng truy vấn gom nhóm `width_bucket(score, 0, 10, 5)`.
- **Biểu đồ đường:** tiến độ điểm của sinh viên theo thời gian, lấy từ `exam_results` theo `user_id` sắp xếp theo `submitted_at`.
- Vẽ bằng GtkDrawingArea và Cairo, đủ trục, nhãn giá trị và chú giải.

## 6.5 Quản trị hệ thống (chức năng của ADMIN)

1. **Quản lý người dùng:** danh sách có lọc theo vai trò, trạng thái, từ khóa và phân trang; tạo tài khoản TEACHER (hoặc ADMIN khác) với mật khẩu tạm; khóa và mở khóa; đổi vai trò; đặt lại mật khẩu. Mọi thay đổi vai trò hoặc trạng thái làm các phiên đang hoạt động của người đó bị thu hồi.
2. **Kiểm duyệt ngân hàng câu hỏi:** xem hàng đợi câu UNDER\_REVIEW, phê duyệt hoặc từ chối kèm ghi chú. ADMIN là vai trò duy nhất có quyền này (mục 6.3).
3. **Quản lý môn học:** thêm, sửa, ẩn môn trong bảng `subjects`.
4. **Giám sát:** thống kê số người dùng theo vai trò, số phiên online, số phòng đang thi, số bài nộp hôm nay (từ RAM và CSDL).
5. **Nhật ký:** xem `activity_logs` với bộ lọc thời gian, người dùng, hành động, kết quả.
6. **Can thiệp khẩn cấp:** ngắt phiên của một người dùng (REQ\_ADM\_KICK\_SESSION), đóng hoặc hủy phòng thi cưỡng chế (REQ\_ADM\_CLOSE\_ROOM) khi có sự cố; phòng bị hủy sẽ thông báo cho thí sinh và ghi nhận ai đã đóng vào cột `closed_by`.

# CHƯƠNG 7: THIẾT KẾ GIAO DIỆN CLIENT GTK3

## 7.1 Tách luồng giao diện (GTK Main Loop) và luồng mạng (Socket Thread)

Gọi các hàm blocking như connect(), readn() trực tiếp trên luồng chính GTK sẽ làm giao diện đơ. Giải pháp:

1. Tạo **Network Worker Thread** bằng pthread\_create() khi client khởi động; luồng này kết nối, nhận dữ liệu bằng readn() và phân tích header.
2. Luồng mạng **không gọi hàm GTK trực tiếp**; mọi cập nhật giao diện được đẩy qua `g_idle_add()`.
3. Callback của g\_idle\_add() chạy an toàn trên luồng chính GTK ở chu kỳ rảnh kế tiếp.

```c
#include <gtk/gtk.h>
#include <pthread.h>

typedef struct {
    double score;
    int correct_count;
    int total_questions;
} ExamResultData;

static gboolean update_result_ui_cb(gpointer user_data) {
    ExamResultData *d = (ExamResultData *)user_data;
    char buf[128];
    snprintf(buf, sizeof(buf), "Điểm số: %.2f | Đúng: %d/%d câu",
             d->score, d->correct_count, d->total_questions);
    gtk_label_set_text(GTK_LABEL(lbl_exam_result), buf);
    gtk_widget_show_all(window_result);
    free(d);
    return G_SOURCE_REMOVE;
}

void *network_worker_thread(void *arg) {
    (void)arg;
    while (client_running) {
        PacketHeader hdr;
        if (readn(sockfd, &hdr, sizeof(hdr)) != sizeof(hdr)) {
            g_idle_add(on_disconnected_cb, NULL);  // dừng đồng hồ hiển thị, hiện cảnh báo, tự kết nối lại
            break;
        }
        uint32_t len = ntohl(hdr.payload_len);
        if (hdr.magic[0] != PROTOCOL_MAGIC_0 || len > MAX_PAYLOAD_SIZE) break;
        char *payload = malloc(len + 1);
        if (readn(sockfd, payload, len) != (ssize_t)len) { free(payload); break; }
        payload[len] = '\0';
        if (hdr.msg_type == RES_SUBMIT_EXAM) {
            ExamResultData *r = malloc(sizeof(*r));
            sscanf(payload, "%lf|%d|%d", &r->score, &r->correct_count, &r->total_questions);
            g_idle_add(update_result_ui_cb, r);
        }
        free(payload);
    }
    return NULL;
}
```

## 7.2 Bố cục các màn hình

- **Màn hình 1 — Đăng nhập / Đăng ký:** ô username, password, nút Đăng nhập, nút Đăng ký (chỉ tạo tài khoản sinh viên), lưu cấu hình IP/Port server. Không còn lựa chọn vai trò vì vai trò do server quyết định. Lần đăng nhập đầu với mật khẩu tạm sẽ mở hộp thoại đổi mật khẩu.
- **Màn hình 2 — Bảng điều khiển giảng viên (GtkNotebook):** Tab "Quản lý phòng thi" (chỉ hiện các phòng do mình tạo; tạo phòng, chọn thí sinh cho phòng, bắt đầu ca thi, xem kết quả); Tab "Ngân hàng câu hỏi" (form nhập có ô chọn loại sử dụng PRACTICE hoặc EXAM, nút Gửi duyệt, danh sách câu của mình kèm trạng thái và ghi chú từ chối); Tab "Báo cáo và thống kê" (biểu đồ phổ điểm).
- **Màn hình 3 — Sảnh phòng thi thí sinh:** danh sách chỉ gồm các phòng được giảng viên chỉ định cho mình, với màu trạng thái (xanh: chưa bắt đầu, vàng: đang thi, xám: đã kết thúc), nút "Tham gia", "Luyện tập", "Lịch sử học tập".
- **Màn hình 4 — Làm bài thi:** thanh trạng thái (tên phòng, tên thí sinh, đồng hồ lớn chuyển đỏ khi dưới 5 phút; khi mất kết nối đồng hồ dừng, hiện biểu ngữ cảnh báo và client tự thử kết nối lại); lưới điều hướng câu hỏi bên trái (câu đã làm màu xanh lá); vùng giữa hiển thị nội dung câu hỏi và 4 radio button A–D; nút Câu trước, Câu tiếp theo, "NỘP BÀI SỚM".
- **Màn hình 5 — Đồ thị Cairo:** GtkDrawingArea vẽ biểu đồ cột và đường với trục, nhãn, chú giải.
- **Màn hình 6 — Bảng điều khiển quản trị viên (mới, GtkNotebook):** Tab "Người dùng" (GtkTreeView có lọc và tìm kiếm; nút Tạo, Khóa/Mở khóa, Đổi vai trò, Đặt lại mật khẩu); Tab "Phòng thi" (xem toàn bộ, nút Đóng phòng cưỡng chế, nút Ngắt phiên); Tab "Duyệt câu hỏi" (hàng đợi câu UNDER\_REVIEW, xem đáp án và giải thích, nút Phê duyệt hoặc Từ chối kèm ghi chú); Tab "Nhật ký" (bảng log có bộ lọc); Tab "Thống kê" (số liệu tổng quan và biểu đồ Cairo). Mọi thao tác nguy hiểm đều có hộp thoại xác nhận.

Sau khi RES\_LOGIN trả về role, `ui_manager` chọn một trong ba bộ giao diện (ui\_admin, ui\_teacher, ui\_student).

# CHƯƠNG 8: KẾ HOẠCH TRIỂN KHAI, BIÊN DỊCH VÀ THỰC NGHIỆM

## 8.1 Cấu trúc mã nguồn

```text
exam_system/
├── Makefile
├── .env.example           # mẫu DATABASE_URL (không commit .env thật)
├── db/
│   ├── schema.sql         # tạo bảng, ràng buộc, RLS (mục 4.2)
│   └── seed.sql           # môn học và câu hỏi mẫu
├── server/
│   ├── main.c             # khởi động, đọc cấu hình, --create-admin
│   ├── network_engine.c/.h
│   ├── protocol_parser.c/.h
│   ├── auth_session.c/.h
│   ├── exam_manager.c/.h
│   ├── admin_manager.c/.h # nghiệp vụ quản trị (mới)
│   ├── db_engine.c/.h     # libpq, nhóm luồng DB (thay storage_engine)
│   └── logger.c/.h
├── client/
│   ├── main.c
│   ├── client_network.c/.h
│   ├── ui_login.c
│   ├── ui_admin.c         # giao diện quản trị (mới)
│   ├── ui_teacher.c
│   ├── ui_student.c
│   ├── ui_exam.c
│   ├── ui_charts.c
│   └── ui_manager.h
├── common/
│   ├── protocol.h         # header, opcode, hằng số, role
│   └── sha256.c/.h
├── bin/
└── logs/
    └── server_activity.log
```

## 8.2 Cài đặt, thiết lập Supabase và Makefile

**Gói cần cài trên Ubuntu 22.04:**

`sudo apt install build-essential pkg-config libgtk-3-dev libpq-dev`

**Thiết lập Supabase:**

1. Tạo project trên Supabase, vào SQL Editor chạy `db/schema.sql` rồi `db/seed.sql`.
2. Lấy chuỗi kết nối ở mục Database (Connection string), chọn pooler chế độ session hoặc kết nối trực tiếp.
3. Đặt biến môi trường trên máy chủ: `export DATABASE_URL='postgresql://...?sslmode=require'`.
4. Chạy `./bin/exam_server --create-admin admin01` để tạo tài khoản ADMIN đầu tiên.

```makefile
CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2 -D_POSIX_C_SOURCE=200809L -Icommon
PG_FLAGS = $(shell pkg-config --cflags libpq)
PG_LIBS = $(shell pkg-config --libs libpq)
GTK_FLAGS = $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS = $(shell pkg-config --libs gtk+-3.0)
LDFLAGS = -lpthread -lm

SERVER_SRCS = $(wildcard server/*.c) common/sha256.c
CLIENT_SRCS = $(wildcard client/*.c) common/sha256.c

all: bin/exam_server bin/exam_client

dirs:
	mkdir -p bin logs

bin/exam_server: dirs $(SERVER_SRCS)
	$(CC) $(CFLAGS) $(PG_FLAGS) $(SERVER_SRCS) -o $@ $(PG_LIBS) $(LDFLAGS)

bin/exam_client: dirs $(CLIENT_SRCS)
	$(CC) $(CFLAGS) $(GTK_FLAGS) $(CLIENT_SRCS) -o $@ $(GTK_LIBS) $(LDFLAGS)

clean:
	rm -rf bin/exam_server bin/exam_client logs/*.log

.PHONY: all clean dirs
```

## 8.3 Kịch bản thử nghiệm trong mạng LAN

1. **Thiết lập:** máy chủ Ubuntu 22.04 có IP tĩnh (ví dụ 192.168.1.100) và truy cập được Internet; mở cổng: `sudo ufw allow 8888/tcp`.
2. **Chạy server:** `./bin/exam_server 8888`. Server in thông báo đã kết nối Supabase và đang lắng nghe.
3. **Chạy client:** trên 5–10 máy trạm `./bin/exam_client 192.168.1.100 8888`.
4. **Kiểm thử phân mảnh:** phát đề 50 câu, theo dõi trên Wireshark thấy bị chia thành nhiều segment TCP nhưng client vẫn tái cấu trúc đúng 100%.
5. **Kiểm thử rớt mạng:** rút dây mạng một máy đang thi 30 giây rồi cắm lại; client gửi REQ\_RECONNECT và khôi phục nguyên vẹn đáp án; đồng hồ đứng yên ở số giây còn lại lúc rút dây và chạy tiếp từ đó, thời gian mất kết nối không bị trừ; nếu mất kết nối quá 300 giây hoặc quá 3 lần thì server tự nộp bài với đáp án đã chọn.
6. **Kiểm thử RBAC:** dùng tài khoản STUDENT gửi trực tiếp opcode quản trị và opcode tạo phòng, kỳ vọng nhận PERMISSION\_DENIED và có dòng log tương ứng; đăng nhập hai giảng viên và hai sinh viên khác nhau, kiểm tra mỗi giảng viên chỉ thấy phòng do mình tạo và mỗi sinh viên chỉ thấy phòng được chỉ định; dùng tài khoản giảng viên gửi REQ\_REVIEW\_QUES và kỳ vọng bị từ chối.
7. **Kiểm thử ADMIN:** tạo giảng viên, khóa một sinh viên (phiên đang mở bị thu hồi), đặt lại mật khẩu, đóng cưỡng chế một phòng đang thi; thử khóa ADMIN cuối cùng và kỳ vọng bị từ chối.
8. **Kiểm thử tính đồng thời:** 10 thí sinh nộp bài cùng lúc, kiểm tra mỗi người đúng một dòng trong `exam_results` và điểm chính xác; thử nộp tay đồng thời với hết giờ để xác nhận ràng buộc UNIQUE hoạt động.
9. **Kiểm thử mất kết nối CSDL:** ngắt Internet của máy chủ trong lúc đang thi; kỳ vọng thí sinh vẫn làm bài bình thường, server trả DB\_ERROR cho thao tác cần CSDL và tự phục hồi khi có mạng trở lại.
10. **Kiểm thử khởi động lại server:** dừng và chạy lại server giữa ca thi, thí sinh REQ\_RECONNECT thành công nhờ `exam_session_snapshots`.

# CHƯƠNG 9: BẢNG ĐỐI CHIẾU THANG ĐIỂM (RUBRIC MAPPING)

| Tiêu chí | Điểm | Giải pháp kỹ thuật | Vị trí trong mã nguồn |
| --- | --- | --- | --- |
| Xử lý truyền dòng | 1.0 | readn(), writen(), Header 16 byte có payload\_len, máy trạng thái ghép khung | common/protocol.h, server/protocol\_parser.c |
| Cài đặt cơ chế I/O socket | 2.0 | select(), non-blocking fcntl(), timeout, self-pipe cho luồng DB | server/network\_engine.c |
| Đăng ký và quản lý tài khoản | 2.0 | Đăng ký, kiểm tra trùng (UNIQUE), SHA-256 + Salt; ADMIN quản lý tài khoản | server/auth\_session.c, server/admin\_manager.c, bảng users |
| Đăng nhập và quản lý phiên | 2.0 | Session Token, danh sách phiên, giữ phiên khi rớt mạng, đóng băng đồng hồ thi khi mất kết nối, snapshot trong Supabase | server/auth\_session.c, bảng exam\_session\_snapshots |
| Kiểm soát quyền truy cập | 1.0 | perm\_table theo opcode và kiểm tra sở hữu cho ba vai trò | server/auth\_session.c |
| Tham gia chế độ luyện tập | 1.0 | Tự chọn môn, độ khó, số câu; chấm điểm và giải thích | client/ui\_student.c, server/exam\_manager.c |
| Tạo phòng thi | 2.0 | Giảng viên cấu hình số câu, thời gian, cơ cấu độ khó và chỉ định thí sinh | client/ui\_teacher.c, server/exam\_manager.c |
| Xem danh sách phòng thi | 1.0 | Danh sách lọc theo vai trò (Student: phòng được chỉ định; Teacher: phòng do mình tạo; Admin: tất cả) kèm trạng thái WAITING, RUNNING, FINISHED | client/ui\_student.c, bảng exam\_rooms |
| Tham gia vào phòng thi | 2.0 | Vào sảnh phòng được chỉ định khi WAITING, cập nhật join\_status trong room\_participants | client/ui\_student.c, server/exam\_manager.c |
| Bắt đầu bài thi | 1.0 | UPDATE nguyên tử sang RUNNING, xáo đề, phát unicast TCP | server/exam\_manager.c |
| Thay đổi phương án trả lời | 1.0 | REQ\_UPDATE\_ANS đồng bộ vào Session Cache | client/ui\_exam.c, server/exam\_manager.c |
| Nộp bài và chấm điểm | 2.0 | Nộp sớm hoặc tự thu, chấm thang 10, INSERT chống trùng | server/exam\_manager.c, bảng exam\_results |
| Xem kết quả thi các phòng | 1.0 | Admin xem tất cả, Teacher xem phòng mình tạo, Student xem của mình | client/ui\_teacher.c, ui\_student.c, ui\_admin.c |
| Ghi log hoạt động | 1.0 | Log console, file cục bộ và bảng activity\_logs | server/logger.c, bảng activity\_logs |
| Phân loại câu hỏi | 3.0 | Chủ đề, độ khó 1–3, mục đích PRACTICE/EXAM, giảng viên soạn và ADMIN duyệt (trigger trong CSDL) | bảng questions, server/db\_engine.c |
| Lưu trữ bài thi và đồ thị | 2.0 | Lịch sử trong exam\_results; biểu đồ cột và đường bằng Cairo | bảng exam\_results, client/ui\_charts.c |
| Giao diện đồ họa (GUI) | 3.0 | GTK3, tách luồng mạng và GTK Main Loop bằng g\_idle\_add() | client/main.c, client/ui\_\*.c |
| Phân quyền theo vai trò (RBAC) | 3.0 | Ba vai trò ADMIN, TEACHER, STUDENT; giao diện và quyền tách bạch | client/ui\_manager.h, server/auth\_session.c |
| Tính năng nâng cao: quản trị hệ thống | Nâng cao | Quản lý người dùng, duyệt câu hỏi, nhật ký, thống kê, can thiệp khẩn cấp | server/admin\_manager.c, client/ui\_admin.c |
| Tính năng nâng cao: chịu lỗi CSDL và server | Nâng cao | Hàng đợi ghi lại khi mất Supabase, snapshot phiên | server/db\_engine.c |

# KẾT LUẬN VÀ LỜI KHUYÊN BẢO VỆ ĐỒ ÁN

Phiên bản 2.0 giữ nguyên nền tảng đã được hội đồng góp ý: TCP unicast tin cậy, framing có độ dài, I/O multiplexing, giữ phiên khi rớt mạng và RBAC; đồng thời chuyển lưu trữ sang Supabase PostgreSQL để có ràng buộc toàn vẹn, giao dịch và truy vấn thống kê, và bổ sung vai trò ADMIN để quản trị người dùng, kiểm duyệt ngân hàng câu hỏi và giám sát hệ thống mà không lẫn với quyền nghiệp vụ.

**Lưu ý khi bảo vệ:**

- **Xác nhận trước với giảng viên** rằng việc dùng cơ sở dữ liệu ngoài (Supabase) được chấp nhận, vì đề gốc ghi lưu trữ bằng file text. Nếu cần, nêu rõ lý do: giao dịch, ràng buộc toàn vẹn và truy cập đồng thời an toàn hơn khóa file.
- **Chuẩn bị phương án dự phòng khi mất Internet:** chạy PostgreSQL cục bộ trên máy chủ (cùng schema.sql) và chỉ cần đổi DATABASE\_URL, vì Supabase thực chất là PostgreSQL chuẩn nên mã libpq không đổi.
- **Không để lộ bí mật:** chuỗi kết nối và mật khẩu DB chỉ nằm trên máy chủ, không nằm trong mã nguồn, không nằm trên máy client, không đưa lên Git.
- **Trình diễn nên có:** rút dây mạng rồi cắm lại; khóa một tài khoản bằng ADMIN và cho thấy phiên bị thu hồi ngay; học sinh gửi opcode trái quyền và nhận PERMISSION\_DENIED.
