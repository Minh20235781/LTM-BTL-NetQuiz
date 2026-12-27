# Thiết lập và phát triển NetQuiz

## Windows với Ubuntu WSL

Dùng terminal **Ubuntu-22.04**, không chạy Makefile Linux bằng gcc/Make native Windows. Các lời gọi POSIX như `select`, `fcntl`, pthread và thư viện GTK3/libpq được build bên trong WSL.

```bash
cd /mnt/c/Users/DGC/LTM-BTL-NetQuiz
bash scripts/setup-ubuntu.sh
make doctor
make -j2
make test
```

Hoặc từ PowerShell:

```powershell
wsl -d Ubuntu-22.04 --cd /mnt/c/Users/DGC/LTM-BTL-NetQuiz -- make
wsl -d Ubuntu-22.04 --cd /mnt/c/Users/DGC/LTM-BTL-NetQuiz -- bash scripts/check.sh
```

`scripts/setup-ubuntu.sh` cài gcc, make, pkg-config, GTK3, libpq, OpenSSL, psql, Python và Xvfb. OpenSSL cung cấp hàm SHA-256 và sinh số ngẫu nhiên; đây là thư viện bổ sung so với danh sách dependency ban đầu của PDF. Có thể gọi `bash scripts/check.sh` để build lại với `-Werror` và chạy toàn bộ kiểm thử.

## Chạy thử khi chưa có Supabase

Terminal thứ nhất:

```bash
./bin/exam_server --no-db 8888
```

Terminal thứ hai trong Ubuntu WSL:

```bash
./bin/exam_client 127.0.0.1 8888
```

Nhấn **Kiểm tra kết nối**. Client GTK3 thực hiện PING/PONG ở worker thread và báo kết quả. Chế độ này chỉ thử kết nối. Hãy chạy server có DB để đăng nhập và thi.

## Xem trước các luồng giao diện

Biên dịch client và mở luồng đăng nhập/đăng ký mẫu trong Ubuntu WSL.

```bash
make client
./bin/exam_client --preview-auth
```

Dùng `student01`, `teacher01` hoặc `admin01` với mật khẩu mẫu `NetQuiz123!`. Tài khoản `admin01` mở hộp thoại đổi mật khẩu tạm trước khi vào màn hình quản trị. Tài khoản tự đăng ký có vai trò sinh viên. Dữ liệu đăng nhập mẫu chỉ tồn tại trong lần chạy đó.

Để thử riêng danh sách phòng, sảnh chờ, làm bài, luyện tập và lịch sử điểm, mở dashboard sinh viên hoặc mở trực tiếp màn hình thi.

```bash
./bin/exam_client --preview-student
./bin/exam_client --preview-exam
```

Trong sảnh chờ, chọn **Mô phỏng giảng viên bắt đầu** để nhận đề mẫu. Màn hình thi có nút mô phỏng mất kết nối và kết nối lại. Kết quả thi chính thức được công bố sau bước mô phỏng phòng kết thúc. Với bài luyện tập, đáp án và giải thích xuất hiện ngay sau khi nộp.

Giảng viên có thể thử tạo phòng, chỉ định thí sinh, bắt đầu ca thi, sửa bản nháp và gửi câu hỏi đi duyệt bằng lệnh sau.

```bash
./bin/exam_client --preview-teacher
```

Mở dashboard quản trị viên bằng lệnh sau.

```bash
./bin/exam_client --preview-admin
```

Trong bản xem trước quản trị, chọn tài khoản hoặc phòng trong bảng trước khi thao tác. Giao diện ghi các thay đổi mẫu vào tab **Nhật ký** và cập nhật thống kê. Các dashboard dùng dữ liệu mẫu riêng trong bộ nhớ, chạy độc lập với server và Supabase.

WSLg cần một màn hình đồ họa hoạt động để mở client. Kiểm thử tự động dùng Xvfb, không cần hiện cửa sổ. Server mặc định chỉ bind `127.0.0.1`; khi thử LAN, đặt `SERVER_HOST=0.0.0.0` và cấu hình firewall phù hợp. WSL2 có thể cần cấu hình mạng/port forwarding riêng để máy khác trong LAN truy cập; chưa tự thay đổi firewall hoặc cấu hình mạng Windows.

## Supabase: cấu hình mẫu

Chưa có project hoặc thông tin truy cập thật. Không có tài khoản cloud/DB nào được tạo tự động.

1. Tạo project Supabase; lấy connection string trực tiếp hoặc session pooler.
2. Tạo cấu hình **chỉ trên máy chủ**:

```bash
cp .env.example .env
chmod 600 .env
# Sửa DATABASE_URL trong .env, giữ sslmode=require và connect_timeout=5.
```

Không gửi mật khẩu qua chat, không commit `.env`. `.env` được xem là cấu hình shell tin cậy khi chạy `scripts/run-server.sh`; chỉ dùng file do chính bạn quản lý. Biến môi trường được export cũng được hỗ trợ; chương trình C không tự đọc `.env`.

3. Trong Supabase SQL Editor chạy `db/schema.sql`, sau đó `db/seed.sql`. Schema ban đầu chỉ chạy một lần trên project trống; không xóa bảng và không tự sửa database đang có. Hoặc dùng psql sau khi nạp `.env`:

```bash
set -a
source .env
set +a
make db-init
make db-seed
./bin/exam_server --check-db
./bin/exam_server --create-admin admin01
bash scripts/run-server.sh 8888
```

`--create-admin` là chức năng thật, ghi vào DB được cấu hình và yêu cầu terminal tương tác. Tài khoản có `must_change_pwd=true`; giao diện đăng nhập/đổi mật khẩu chưa được triển khai nên chưa đăng nhập sử dụng tài khoản này được. Lệnh không có mật khẩu mặc định.

RLS bật trên cả tám bảng; không có policy API công khai. Kết nối libpq phải dùng owner/role được cấu hình quyền PostgreSQL phù hợp; tạo role riêng cần cấu hình quyền và RLS tương ứng, không chỉ cấp tên đăng nhập.

`db/seed.sql` chỉ thêm môn học, không tạo tài khoản demo hoặc đáp án giả được duyệt. `db/sample-questions.sql` theo bản đặc tả mới cần một TEACHER tạo câu và một ADMIN duyệt; thêm 120 câu mẫu cho IT4062 và IT3080, mỗi môn gồm 30 EXAM và 30 PRACTICE (10/mức cho mỗi loại). Có thể chạy lại để bổ sung các câu còn thiếu. Script ghi trực tiếp APPROVED để tạo fixture, không thay luồng gửi duyệt/phê duyệt của ứng dụng và không dùng cho đề thi thật:

```bash
PGDATABASE="$DATABASE_URL" psql -X -v ON_ERROR_STOP=1 \
  -v creator=teacher01 -v reviewer=admin01 -f db/sample-questions.sql
```

Schema theo PDF mới (38 trang) dùng `room_participants` để phân biệt ASSIGNED/JOINED. Server lưu `remaining_sec`, `paused`, `disconnect_count` trong snapshot. Đồng hồ đóng băng khi mất mạng, tối đa 3 lần và 300 giây mỗi lần. Quá giới hạn thì server tự nộp.

Giữ các trường bổ sung snapshot `option_order`, `disconnected_at` để lưu ánh xạ phương án và mốc ân hạn. `subjects` hiện có `code`, `name`; cần bổ sung trạng thái nếu triển khai ẩn môn. Ràng buộc điểm, mode/phòng và JSONB cũng được giữ. Quyền soạn bởi TEACHER, luồng chỉ duyệt UNDER_REVIEW, sở hữu/chỉ định phòng và bảo vệ ADMIN cuối cùng phải được thực thi thêm ở handler/giao dịch server; trigger kiểm tra vai trò của người được ghi ở `approved_by` không tự xác thực danh tính client.

Nếu đã khởi tạo schema cũ, không chạy lại `schema.sql` lên các bảng hiện có. `db/migrations/001_spec_38.sql` nâng cấp cấu trúc khi các bảng câu hỏi, thành viên phòng và snapshot còn trống; script khóa bảng và từ chối nếu có dữ liệu cần phân loại/chuyển đổi, không tự đoán PRACTICE/EXAM hoặc hợp thức hóa phê duyệt cũ. Chưa có migration dữ liệu cho hệ thống đang vận hành; cần sao lưu và lập ánh xạ cụ thể trước khi nâng cấp trường hợp đó.

Sau khi đã nạp DATABASE_URL của database bộ khung cũ phù hợp điều kiện trên:

```bash
PGDATABASE="$DATABASE_URL" psql -X -v ON_ERROR_STOP=1 -f db/migrations/001_spec_38.sql
./bin/exam_server --check-db
```

Lệnh `--check-db` kiểm tra cả các cột và trigger mới để phát hiện schema cũ, không chỉ kiểm tra tên bảng.

## Trạng thái hiện thực

| Thành phần | Đã có | Cần làm tiếp |
|---|---|---|
| Build/môi trường | Makefile, setup/doctor, config mẫu, CI, gitignore | Supabase thật và cấu hình LAN khi triển khai |
| Protocol | Mã hóa header 16 byte, checksum, parser phân mảnh/dính gói, danh mục opcode | Payload nghiệp vụ, retry đề/câu |
| Network server | select non-blocking, bộ đệm nhận/gửi, 256 client, timer thi, xử lý SIGINT/SIGTERM | Heartbeat chủ động, session expiry |
| DB Engine | 4 worker, hàng đợi giới hạn, self-pipe, health query, generation client | Truy vấn nghiệp vụ, retry/backoff, ghi lại kết quả/snapshot |
| Tài khoản/phiên | Đăng ký, đăng nhập, đăng xuất, đổi mật khẩu, lockout, registry, reconnect và tự nộp | Kiểm thử thêm các tình huống mất kết nối DB |
| RBAC | Kiểm tra opcode, quyền sở hữu, phạm vi xem điểm và câu hỏi | Thử nhiều máy trong LAN |
| Thi/luyện tập | Thi, luyện tập, nộp bài, lịch sử, phổ điểm | Đo hiệu năng trên mạng thực |
| Logging | Console, file cục bộ, activity_logs, lọc nhật ký và thống kê | Theo dõi trường hợp DB mất kết nối lâu |
| GTK3 | Màn hình ba vai trò, quản trị môn, duyệt câu hỏi và bảng điểm | Thử trên màn hình và độ phân giải của máy demo |

## Cập nhật và kiểm thử phần Trọng

Chạy lại `db/migrations/003_notifications.sql` trên DB hiện có để cập nhật thông báo vắng mặt. Cập nhật đồng thời server và các client để hỗ trợ hai opcode chuẩn bị thi. Chuông tải 20 thông báo gần nhất, cập nhật mỗi 5 giây và đánh dấu đã đọc khi mở.

Với DB đang dùng schema của bản 65133cb, áp dụng [migration 002](../db/migrations/002_subject_visibility.sql) một lần trước khi chạy server mới. Với DB trống, dùng schema.sql mới. Kiểm tra bằng `bash scripts/run-server.sh --check-db`. Không chạy lại schema khởi tạo trên DB đang có dữ liệu.

`make test` kiểm tra logic, mạng localhost và khởi tạo cửa sổ GTK. Để kiểm tra thêm SQL và giao diện thật, đặt `TEST_DATABASE_URL` trỏ tới PostgreSQL **riêng cho kiểm thử** đã có schema mới. Các lệnh dưới có tạo và xóa dữ liệu thử, cần psql và xvfb-run.

```bash
make
make test-dashboard-db
make test-exam-db
python3 tests/test_auth_db.py
```

Nút **Lưu địa chỉ và cổng** chỉ lưu IPv4 và cổng trong thư mục cấu hình của người dùng, mặc định ở `~/.config/netquiz/server.ini`. Tham số IP và cổng trên dòng lệnh được ưu tiên khi mở client.

## Nhật ký phòng thi và RBAC

`server/room_audit.c` ghi các thao tác task 7–12 ra terminal, `logs/server_activity.log` và bảng `public.activity_logs`. Vai trò lấy từ phiên đã xác thực và lưu trong `detail`. Các yêu cầu sai quyền có kết quả `DENIED`. Lỗi dữ liệu hoặc trạng thái có kết quả `FAIL`. `room_id=0` nghĩa là thao tác không có phòng cụ thể hoặc chưa xác định được phòng.

| Task | Hành động |
|---|---|
| 7 | `LIST_SUBJECTS`, `CREATE_ROOM`, `LIST_STUDENTS`, `ASSIGN_STUDENTS` |
| 8 | `LIST_ROOMS` với phạm vi `OWNED`, `ASSIGNED` hoặc `ALL` |
| 9 | `JOIN_ROOM` |
| 10 | `START_ROOM`, `EXAM_READY`, `NOTIFY_START_EXAM`, `ACK_EXAM_RCV` |
| 11 | `UPDATE_ANS` với chỉ số câu và loại thay đổi |
| 12 | `SUBMIT_EXAM`, `AUTO_SUBMIT`, `FINISH_ROOM`, `ADM_CLOSE_ROOM`, `ADM_CANCEL_ROOM` |

Log phát đề xác nhận khung đã vào hàng đợi gửi TCP. Log ACK xác nhận client đã nhận đề hợp lệ. Log chấm điểm được ghi sau khi giao dịch thành công. Lượt nộp lặp trả kết quả đã lưu và ghi `duplicate=true`. Hàng đợi DB chạy bất đồng bộ. Khi ghi DB thất bại, terminal và file có dòng `ROOM_AUDIT` báo lỗi.

Tra cứu theo phòng bằng cách thay `42` bằng ID phòng cần xem.

```sql
SELECT ts, username, ip, action, result, detail
FROM public.activity_logs
WHERE detail LIKE 'role=%' AND detail LIKE '% room_id=42 %'
ORDER BY ts, id;
```

Để đối chiếu với Wireshark, dùng tài khoản thử trên mạng thử nghiệm. Chọn giao diện mạng mà kết nối đi qua, lọc `tcp.port == 8888` theo cổng server và chọn **Follow TCP Stream** ở chế độ **Hex Dump**. Header 16 byte bắt đầu bằng `54 45 01`, tiếp theo là opcode, 4 byte `seq_id` và 4 byte độ dài payload theo thứ tự network byte order. Ví dụ `0x17` là phát đề, `0x18` là ACK, `0x20` là sửa đáp án và `0x22` là nộp bài. Ghép theo kết nối và `seq` trong log. Một khung có thể trải qua nhiều TCP segment. Bản bắt gói có thể chứa mật khẩu, token và đề thi, nên chỉ dùng dữ liệu thử và giữ file cục bộ.

## Kiểm thử

Đọc luồng thi từ `server/main.c` đến `server/exam_rpc.c` để theo dõi máy trạng thái trên luồng mạng. `server/exam_db.c` thực thi giao dịch trên worker. Cách ghép khung theo độ dài tương ứng trang 194–199 của slide LTM. Các trạng thái chuẩn bị, chờ ACK, làm bài và nộp bài áp dụng phần thiết kế giao thức ở trang 208–214.

Sau khi build server, chạy kiểm thử phòng thi trên PostgreSQL thử nghiệm đã nạp `db/schema.sql`.

```bash
TEST_DATABASE_URL='postgresql://localhost/netquiz_test' make test-exam-db
```

Bài kiểm thử đưa thời điểm bắt đầu trong DB tạm về sát hạn để kiểm tra tự phát đề, chấm vắng và khôi phục sau khi khởi động lại. Lệnh này chạy hai cửa sổ GTK dưới Xvfb với tài khoản giảng viên và sinh viên, sau đó kiểm thử TCP trực tiếp cho RBAC, đổi đáp án, mất mạng, nộp trùng và ADMIN đóng/hủy phòng. Bài kiểm thử tạo dữ liệu riêng rồi dọn dữ liệu sau khi chạy. Để chỉ kiểm thử TCP, dùng `python3 tests/test_exam_db.py` với cùng biến môi trường.

Khi sinh viên bấm tham gia, `client/exam_network.c` nhận quyền đọc socket từ phiên đăng nhập. Worker dùng `poll()` để chờ dữ liệu, ghép khung bằng `protocol_recv_frame()` và kiểm tra từng chỉ số câu trước ACK. `client/ui_student.c` chuyển từ sảnh sang màn hình `client/ui_exam.c` khi nhận sự kiện đề hợp lệ. Đổi đáp án và nộp bài đi qua cùng một hàng đợi để giữ thứ tự. Điểm hiển thị lấy từ `RES_SUBMIT_EXAM`.

`make test` chạy checksum/SHA-256/parser, RBAC mới, helper phạm vi phòng/câu, tách loại câu, cấu hình/điểm và đồng hồ mất mạng (đóng băng 30 giây, TTL, ba lần được tiếp tục, lần thứ tư phải tự nộp); TCP phân mảnh/dính gói, payload tối đa, gói lỗi, 30 client, client chậm, DB lỗi; GTK tạo widget và trao đổi TCP ở worker. Test không cần Supabase, không sửa DB thật. Đây là kiểm thử bộ khung, chưa phải nghiệm thu luồng thi đầy đủ.

GitHub Actions sử dụng Ubuntu 22.04, build với `-Werror` và chạy cùng bộ kiểm thử khi push/PR. `make clean` chỉ xóa các executable do build; giữ nguyên nhật ký.

Môi trường kiểm thử: Ubuntu 22.04 WSL với GTK 3.24.33, libpq 14.24, OpenSSL 3.0.2; PostgreSQL 18.4 tạm để kiểm tra schema và fixture 60 câu. `tests/test_schema.sql` kiểm tra trigger ADMIN qua INSERT/UPDATE, usage_type, ASSIGNED/JOINED, snapshot đóng băng, cấu hình/điểm, chống trùng và RLS; fixture được rollback. Chỉ chạy SQL test trên database thử, không dùng database thật. Kết nối Supabase thật chưa được kiểm thử vì chưa có project/cấu hình truy cập.

Tham chiếu cách liên kết thư viện: [GTK3 với pkg-config](https://docs.gtk.org/gtk3/compiling.html), [libpq connection parameters](https://www.postgresql.org/docs/current/libpq-connect.html).
