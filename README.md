# NetQuiz - Hệ thống thi trắc nghiệm qua mạng LAN

Bài tập lớn môn **Lập trình mạng (IT4062)**. NetQuiz là hệ thống client-server viết bằng C trên Linux, phục vụ thi trắc nghiệm và luyện tập qua mạng LAN. Client sử dụng **GTK3**, giao tiếp với server bằng **TCP unicast**; server lưu dữ liệu trên **Supabase PostgreSQL** thông qua **libpq**.

README này được cập nhật theo **bản đặc tả v2.0 mới nhất, 38 trang** (tệp `Đặc-tả-hệ-thống-thi-trực-tuyến-mạng-LAN-C-Socket-GTK3-Supabase-Admin (1).pdf`). Bản này thay quy tắc kiểm duyệt, phân loại mục đích câu hỏi, chỉ định phòng thi và xử lý đồng hồ khi mất kết nối so với bản 34 trang trước.

> **Trạng thái kho mã:** GTK3 đã kết nối server cho đăng nhập, quản lý phòng, chỉ định thí sinh, vào sảnh, phát đề, sửa đáp án, nộp bài và xem điểm. Đã kết nối bảng điểm và biểu đồ, quản lý môn, soạn và duyệt câu hỏi, nhật ký, thống kê, ngắt phiên và đóng/hủy phòng. Xem [hướng dẫn phát triển và kiểm thử](docs/development.md) và [giao thức thi](docs/protocol.md).

## Hướng dẫn chạy NetQuiz với Supabase

Chạy các lệnh từ thư mục gốc của dự án trên Ubuntu 22.04 hoặc Ubuntu trong WSL. Client GTK3 cần môi trường đồ họa, chẳng hạn WSLg trên Windows.

**1. Cài thư viện và biên dịch**

Chỉ cần chạy script cài đặt ở lần đầu.

```bash
bash scripts/setup-ubuntu.sh
make doctor
make -j2
```

**2. Kiểm tra cấu hình trên máy chủ**

Nếu máy chủ đã có `.env` kết nối Supabase, tiếp tục bước 3. Nếu chưa có, chạy `cp .env.example .env` rồi điền chuỗi kết nối PostgreSQL của dự án vào `DATABASE_URL` với `sslmode=require`. Giữ `.env` trên máy chủ và đặt quyền bằng `chmod 600 .env`.

**Database đã chạy bản trước** cần chạy [003_notifications.sql](db/migrations/003_notifications.sql) trong SQL Editor để thêm thông báo. Nếu đã chạy bản cũ của file này, chạy lại bản mới để thông báo vắng mặt ghi rõ 0 điểm. Nếu thiếu cột `subjects.hidden`, chạy [002_subject_visibility.sql](db/migrations/002_subject_visibility.sql) trước. Dùng lại dữ liệu hiện tại. Chỉ khi tạo cơ sở dữ liệu mới, chạy lần lượt `db/schema.sql` và `db/seed.sql` trong SQL Editor của Supabase.

**3. Khởi động server**

Script tự nạp `.env`. Kiểm tra kết nối Supabase rồi khởi động server trên cổng 8888. Giữ terminal này mở.

```bash
bash scripts/run-server.sh --check-db
bash scripts/run-server.sh 8888
```

**4. Mở client và đăng nhập**

Mở terminal thứ hai trong thư mục dự án. Nếu chạy cùng máy với server, dùng lệnh sau.

```bash
./bin/exam_client 127.0.0.1 8888
```

Đăng nhập bằng tài khoản NetQuiz. Sinh viên có thể tự đăng ký trên màn hình đăng nhập. Nếu cần tạo tài khoản ADMIN đầu tiên, chạy `bash scripts/run-server.sh --create-admin admin01` trên máy chủ và nhập mật khẩu khi được yêu cầu.

**Chạy qua LAN** khi client ở máy khác. Đặt `SERVER_HOST=0.0.0.0` trong `.env` trên máy chủ rồi khởi động lại server. Trên máy trạm, cài thư viện và biên dịch như bước 1, sau đó thay `127.0.0.1` bằng IP LAN của máy chủ. Nếu dùng tường lửa, cho phép kết nối TCP đến cổng 8888.

## 1. Công nghệ và phạm vi

| Thành phần | Thiết kế theo đặc tả |
|---|---|
| Ngôn ngữ | C99/C11, POSIX.1-2008 |
| Môi trường | Ubuntu 22.04 LTS, gcc 11.4.0 hoặc tương thích |
| Giao tiếp client-server | TCP unicast, giao thức ứng dụng tự thiết kế |
| Socket server | `select()` kết hợp socket non-blocking, timeout 1 giây |
| Xử lý CSDL | Nhóm 4 luồng DB, mỗi luồng có một `PGconn` riêng |
| Giao diện | GTK+ 3.0; `GtkDrawingArea` và Cairo để vẽ đồ thị |
| Lưu trữ chính | Supabase PostgreSQL, truy cập bằng `libpq`, `sslmode=require` |
| Xác thực | Cơ chế riêng: SHA-256 + Salt, Session Token, RBAC; bộ khung dùng OpenSSL cho SHA-256 và random |
| Nhật ký | Console, file cục bộ `logs/server_activity.log` và bảng `activity_logs` |

Máy chủ có IP tĩnh trong LAN và cần Internet để kết nối Supabase. Máy trạm chỉ kết nối TCP tới server, không truy cập Supabase trực tiếp. Hệ thống **không sử dụng Supabase Auth**; Supabase đóng vai trò cơ sở dữ liệu.

## 2. Phân công công việc theo thành viên

Phân công theo bảng chức năng của nhóm, giữ **27 điểm** cho 17 tính năng ban đầu và bổ sung **3 điểm RBAC**, chia đều mỗi thành viên 1 điểm. Tổng phân công là **30 điểm**, mỗi thành viên **10 điểm**. Mô tả kỹ thuật được cập nhật theo đặc tả v2.0; điểm của các tính năng ban đầu giữ theo bảng nhóm cung cấp.

### 2.1. Tổng hợp phân công

| Thành viên | Các tính năng phụ trách | Tổng điểm |
|---|---|---|
| **Võ Huy Hoàng** | STT 1-6 (9 điểm) + RBAC phía server: bảng quyền opcode và quản lý vai trò/phiên (1 điểm) | **10** |
| **Nguyễn Nhật Minh** | STT 7-12 (9 điểm) + RBAC nghiệp vụ phòng thi: sở hữu phòng và tư cách thí sinh (1 điểm) | **10** |
| **Lê Minh Trọng** | STT 13-17 (9 điểm) + RBAC giao diện, phạm vi kết quả/thống kê và kiểm thử tích hợp (1 điểm) | **10** |
| **Tổng cộng** | **17 tính năng cơ bản + RBAC** | **30** |

### 2.2. Bảng phân công chi tiết

Bảng dưới đây giữ người thực hiện và điểm của nhóm, đồng thời thay các mô tả cũ bằng thiết kế hiện tại: header nhị phân 16 byte, TCP unicast, nhóm luồng DB, Supabase và ba vai trò ADMIN/TEACHER/STUDENT. Cột ghi chú của GV để trống để giảng viên nhận xét.

| STT | Tên tính năng | Điểm | Người thực hiện | Mô tả tính năng | Ghi chú của GV |
|---|---|---|---|---|---|
| 1 | Xử lý truyền dòng | 1 | Võ Huy Hoàng | Đóng khung TCP bằng header nhị phân 16 byte gồm magic, version, opcode, seq_id, payload_len, checksum và reserved; payload tối đa 65.536 byte. Xử lý dính gói/phân mảnh bằng bộ đệm và máy trạng thái trên server non-blocking; dùng readn/writen ở ngữ cảnh phù hợp. | |
| 2 | Cài đặt cơ chế vào/ra socket trên server | 2 | Võ Huy Hoàng | Xây dựng TCP server dùng select() và socket non-blocking, bộ đệm nhận/hàng đợi gửi riêng từng client. Tích hợp nhóm 4 luồng DB qua hàng đợi và self-pipe; chỉ luồng chính quản lý phiên/phòng và ghi socket, không để truy vấn Supabase chặn vòng lặp mạng. | |
| 3 | Đăng ký và quản lý tài khoản | 2 | Võ Huy Hoàng | Tự đăng ký chỉ tạo STUDENT; kiểm tra username duy nhất và dữ liệu đầu vào. Băm SHA-256 kết hợp Salt ngẫu nhiên trước khi lưu vào users trên Supabase. Triển khai nghiệp vụ ADMIN tạo tài khoản giảng viên, khóa/mở khóa, đổi vai trò và đặt lại mật khẩu tạm theo chính sách đặc tả. | |
| 4 | Đăng nhập và quản lý phiên | 2 | Võ Huy Hoàng | Xác thực, cấp token 32 ký tự hex, đăng xuất/thu hồi phiên. Mất mạng thì đóng băng đồng hồ cá nhân, nối lại tiếp tục từ remaining_sec; tối đa 3 lần, ân hạn 300 giây mỗi lần, vượt giới hạn tự nộp và ghi AUTO_SUBMIT. Ghi snapshot khoảng 10 giây; xử lý lockout và đổi mật khẩu tạm. | |
| 5 | Kiểm soát quyền truy cập | 1 | Võ Huy Hoàng | Kiểm tra token, trạng thái phiên và tính hợp lệ của yêu cầu trước khi xử lý nghiệp vụ; cho phép các lệnh xác thực/khôi phục theo trạng thái phù hợp. Từ chối truy cập trái phép bằng RES_ERROR, gồm PERMISSION_DENIED hoặc INVALID_STATE, và phối hợp ghi log. | |
| 6 | Tham gia chế độ luyện tập | 1 | Võ Huy Hoàng | Cho phép STUDENT và TEACHER chọn môn, độ khó, số câu và thời gian; chỉ bốc câu APPROVED có usage_type PRACTICE, không dùng câu EXAM. Chấm thang 10, trả số đúng và giải thích sau nộp; lưu mode PRACTICE, room_id NULL. Chi tiết opcode nộp bài cần chốt theo mục 13. | |
| 7 | Tạo phòng thi | 2 | Nguyễn Nhật Minh | TEACHER tạo phòng và chọn danh sách STUDENT đang ACTIVE qua REQ_LIST_STUDENTS/REQ_ASSIGN_STUDENTS. Kiểm tra cơ cấu, đủ câu APPROVED loại EXAM; lưu phòng WAITING và room_participants với join_status ASSIGNED. Chỉ thao tác phòng do mình tạo. | |
| 8 | Xem danh sách phòng thi | 1 | Nguyễn Nhật Minh | Server lọc theo danh tính trong session: STUDENT chỉ thấy phòng được chỉ định, TEACHER chỉ thấy phòng mình tạo, ADMIN thấy tất cả. Trả thông tin cấu hình, thành viên và trạng thái WAITING/RUNNING/FINISHED/CANCELLED. | |
| 9 | Tham gia vào phòng thi | 2 | Nguyễn Nhật Minh | Sinh viên được chỉ định có thể vào phòng khi đang chờ hoặc trong 5 phút đầu kể từ lúc giảng viên bắt đầu. Server ghi nhận JOINED và joined_at. Không tự thêm thí sinh ngoài danh sách khi có yêu cầu tham gia. | |
| 10 | Bắt đầu bài thi | 1 | Nguyễn Nhật Minh | Chủ phòng chuyển WAITING sang RUNNING bằng cập nhật có điều kiện. Bốc câu APPROVED loại EXAM đúng cơ cấu, xáo câu và phương án riêng rồi phát đề khi thí sinh sẵn sàng hoặc hết 5 phút chuẩn bị. | |
| 11 | Thay đổi phương án trả lời trước đó | 1 | Nguyễn Nhật Minh | Xử lý REQ_UPDATE_ANS cho thí sinh thuộc phòng, còn thời gian và chưa nộp; cập nhật lựa chọn mới nhất trong Session Cache. Giữ nhất quán ánh xạ câu/phương án cá nhân và phối hợp snapshot để phục hồi bài thi. | |
| 12 | Nộp bài và chấm điểm | 2 | Nguyễn Nhật Minh | Server chấm khi nộp sớm, hết giờ cá nhân, hết ân hạn hoặc quá số lần mất mạng; tính số đúng/tổng câu × 10. Ghi kết quả chống trùng; phòng chỉ FINISHED khi mọi phiên đã nộp hoặc tự nộp, không thu theo hạn phòng chung với phiên đang đóng băng. Hỗ trợ ADMIN đóng/hủy cưỡng chế. | |
| 13 | Xem kết quả thi của các phòng thi | 1 | Lê Minh Trọng | Hiển thị điểm, số câu đúng/tổng câu và thời gian làm bài theo phạm vi: ADMIN xem mọi phòng, TEACHER xem phòng mình tạo, STUDENT chỉ xem kết quả cá nhân sau khi phòng kết thúc. Server lọc dữ liệu trước khi gửi, không phát bảng điểm chung cho mọi thí sinh. | |
| 14 | Ghi log hoạt động | 1 | Lê Minh Trọng | Ghi kết nối, xác thực, thao tác phòng/thi, lỗi và vi phạm quyền ra console, logs/server_activity.log và bảng activity_logs qua hàng đợi DB. Ghi đầy đủ người thực hiện, đối tượng, hành động, kết quả cho thao tác ADMIN; cung cấp dữ liệu nhật ký và thống kê giám sát theo quyền. | |
| 15 | Phân loại câu hỏi theo độ khó, chủ đề | 2 | Lê Minh Trọng | Lưu môn, chủ đề, độ khó 1-3 và usage_type PRACTICE/EXAM. TEACHER soạn DRAFT và gửi UNDER_REVIEW; chỉ ADMIN duyệt APPROVED hoặc từ chối về DRAFT kèm review_note, được cưỡng chế bởi trigger. Chỉ bốc câu APPROVED đúng mục đích; hỗ trợ danh mục môn. | |
| 16 | Lưu trữ thông tin bài thi + đồ thị | 2 | Lê Minh Trọng | Lưu kết quả EXAM/PRACTICE, thời điểm nộp, điểm, số đúng/tổng câu, thời gian và đáp án chi tiết trong Supabase. Dùng Cairo vẽ đường tiến độ cá nhân và cột phổ điểm theo phòng; cung cấp thống kê toàn hệ thống cho ADMIN đúng phạm vi quyền. | |
| 17 | Giao diện đồ họa | 3 | Lê Minh Trọng | Xây dựng GTK3 theo ba vai trò: đăng nhập/đăng ký, bảng giảng viên, sảnh sinh viên, phòng chờ, làm bài, kết quả/đồ thị và bảng ADMIN. Tách Network Worker Thread khỏi GTK Main Loop, cập nhật qua g_idle_add(); thao tác quản trị nguy hiểm có xác nhận. | |
| 18 | Phân quyền theo vai trò (RBAC) | 3 | Võ Huy Hoàng: 1 điểm; Nguyễn Nhật Minh: 1 điểm; Lê Minh Trọng: 1 điểm | Phối hợp hiện thực ba vai trò ADMIN/TEACHER/STUDENT, bảng quyền opcode, kiểm tra sở hữu/tư cách thành viên, giao diện và phạm vi dữ liệu tương ứng; kiểm thử yêu cầu trái quyền và bảo vệ ADMIN cuối cùng. Phạm vi từng người tại mục 2.3. | |
| 19 | **Tổng điểm** | **30** | **Võ Huy Hoàng: 10 điểm; Nguyễn Nhật Minh: 10 điểm; Lê Minh Trọng: 10 điểm** | **27 điểm tính năng ban đầu + 3 điểm RBAC.** | |

### 2.3. Phân chia RBAC: mỗi thành viên 1 điểm

| Thành viên | Phạm vi RBAC | Kết quả cần đạt |
|---|---|---|
| **Võ Huy Hoàng** | Bảng quyền opcode ở server, vai trò gắn với phiên, thu hồi phiên khi đổi quyền/trạng thái và bảo vệ tài khoản ADMIN | Mặc định từ chối opcode không được cấp quyền; ADMIN không tự khóa/tự hạ quyền hoặc vô hiệu hóa ADMIN cuối cùng. Phần này bổ sung chính sách ba vai trò cho kiểm tra phiên cơ bản ở STT 5. |
| **Nguyễn Nhật Minh** | Sở hữu và phạm vi phòng, chỉ định thí sinh, tư cách vào sảnh và can thiệp phòng của ADMIN | TEACHER chỉ thấy/quản lý phòng mình tạo; STUDENT chỉ thấy/vào phòng được chỉ định, chỉ thao tác bài của mình; ADMIN được can thiệp phòng. |
| **Lê Minh Trọng** | Giao diện theo role, phạm vi kết quả/thống kê và ngân hàng câu hỏi, kiểm thử tích hợp RBAC | Chỉ ADMIN duyệt câu; TEACHER chỉ xem câu mình tạo và câu APPROVED. Dữ liệu trả về được lọc trên server; yêu cầu trái quyền bị từ chối và ghi log. |

Mỗi thành viên triển khai và kiểm thử cả phần server lẫn phần giao diện liên quan đến nghiệp vụ được giao, phối hợp tích hợp qua giao thức và schema chung. Trọng phụ trách khung giao diện GTK3; Hoàng và Minh phối hợp nối callback, dữ liệu và xử lý lỗi cho các màn hình thuộc chức năng của mình.

Các yêu cầu v2.0 được gắn vào phạm vi trên: Hoàng phụ trách DB Engine, hàng đợi/nhóm luồng DB và quản lý tài khoản ADMIN; Minh phụ trách can thiệp phòng, trạng thái bài thi và dữ liệu phục hồi; Trọng phụ trách kiểm duyệt câu hỏi, danh mục môn học, nhật ký/thống kê và giao diện ADMIN. Cả ba phối hợp schema, snapshot, phục hồi khi mất CSDL và kiểm thử LAN. Các phần mở rộng này không được cộng thêm điểm ngoài bảng phân công nếu chưa có thống nhất khác với GV.

## 3. Vai trò và phân quyền

Hệ thống có ba vai trò: **ADMIN**, **TEACHER**, **STUDENT**. Người chưa đăng nhập chỉ sử dụng các thao tác xác thực phù hợp; chủ phòng là giảng viên tạo phòng, không phải một vai trò tài khoản riêng.

| Chức năng | ADMIN | TEACHER | STUDENT |
|---|---|---|---|
| Đăng nhập | Có | Có | Có |
| Tự đăng ký | Không | Không | Có, chỉ tạo STUDENT |
| Tạo/khóa/mở khóa tài khoản, đổi vai trò, đặt lại mật khẩu | Có | Không | Không |
| Quản lý môn học | Có | Chỉ xem | Chỉ xem |
| Xem log và thống kê toàn hệ thống | Có | Không | Không |
| Ngắt phiên, đóng/hủy phòng cưỡng chế | Có | Không | Không |
| Xem ngân hàng câu hỏi | Tất cả câu, mọi trạng thái | Câu mình tạo và câu APPROVED | Không |
| Thêm/sửa câu DRAFT, chọn PRACTICE/EXAM | Không | Có | Không |
| Gửi câu DRAFT đi duyệt | Không | Chỉ câu mình tạo | Không |
| Phê duyệt/từ chối câu UNDER_REVIEW | Có, duy nhất | Không | Không |
| Tạo phòng và chỉ định thí sinh | Không | Chỉ phòng mình tạo | Không |
| Bắt đầu ca thi | Không | Chỉ phòng mình tạo | Không |
| Xem danh sách phòng | Tất cả | Phòng mình tạo | Phòng được chỉ định |
| Vào sảnh và làm bài thi chính thức | Xem trạng thái | Giám sát phòng mình | Phòng được chỉ định khi WAITING hoặc trong 5 phút đầu RUNNING |
| Luyện tập (chỉ câu PRACTICE) | Không | Có | Có |
| Xem kết quả phòng | Tất cả phòng | Phòng mình tạo | Chỉ kết quả cá nhân, sau khi phòng kết thúc |
| Lịch sử và đồ thị | Toàn hệ thống | Phổ điểm theo phòng | Tiến độ cá nhân |

Server kiểm tra **hai lớp**: quyền theo opcode, sau đó kiểm tra sở hữu phòng hoặc tư cách thành viên trong handler. Giao diện chỉ hiển thị chức năng theo vai trò, không thay thế kiểm tra phía server. Lệnh trái quyền trả `RES_ERROR(PERMISSION_DENIED)` và được ghi log; opcode lạ bị từ chối mặc định.

ADMIN không được tự khóa, tự hạ quyền, hoặc khóa/hạ quyền ADMIN cuối cùng. Mọi thao tác quản trị phải ghi nhận người thực hiện, hành động, đối tượng và kết quả.

## 4. Chức năng và luồng nghiệp vụ

### 4.1. Thi chính thức

1. **Tạo phòng và chỉ định:** giảng viên cấu hình tên, môn, số câu, thời gian và cơ cấu độ khó; ngân hàng phải đủ câu `APPROVED` loại `EXAM`. Giảng viên tìm STUDENT đang ACTIVE và thêm/gỡ danh sách phòng của mình; server lưu `assigned_by`, `assigned_at`, `join_status = ASSIGNED`.
2. **Vào sảnh.** Sinh viên chỉ vào được phòng đã được chỉ định. Có thể rời sảnh trước khi giảng viên bắt đầu.
3. **Chuẩn bị.** Chủ phòng có thể bắt đầu dù chưa ai vào sảnh. Hộp thoại đếm ngược 5 phút tính từ lúc phòng chuyển sang `RUNNING`. Sinh viên đến sau có thể vào sảnh trong khoảng này và dùng thời gian còn lại. Hết hạn, ai chưa vào sảnh sẽ bị từ chối và nhận 0 điểm.
4. **Nhận đề.** Khi sinh viên bấm “Tôi đã sẵn sàng vào làm bài kiểm tra có tính giờ” hoặc thời gian chuẩn bị kết thúc, server phát đề riêng và bắt đầu tính giờ cho sinh viên đó. Client kiểm tra đề và gửi `ACK_EXAM_RCV` trước khi cho phép trả lời.
5. **Làm bài:** `REQ_UPDATE_ANS` cập nhật Session Cache. Server giữ đồng hồ riêng; khi mất mạng, đồng hồ cá nhân đóng băng và tiếp tục từ `remaining_sec` khi nối lại. Vượt 300 giây ân hạn hoặc quá 3 lần mất kết nối thì tự nộp và ghi `AUTO_SUBMIT`.
6. **Nộp/chấm:** sinh viên nộp sớm bằng `REQ_SUBMIT_EXAM`, hoặc server tự thu bài khi hết giờ và gửi `NOTIFY_TIME_OUT`. Điểm theo thang 10: `số câu đúng / tổng số câu × 10`.
7. **Lưu và kết thúc:** kết quả lưu vào `exam_results`, tránh ghi trùng theo phòng/thí sinh. Phòng kết thúc khi tất cả sinh viên được chỉ định đã có kết quả, bao gồm các lượt vắng mặt, hoặc quản trị viên đóng phòng. Quyền xem kết quả tuân theo mục 3.

Trạng thái phòng:

```text
WAITING -> RUNNING -> FINISHED
    |          |
    +----------+----> CANCELLED (can thiệp quản trị)
```

Đề thi chính thức không gửi đáp án đúng cho thí sinh trong lúc làm bài. ADMIN có thể can thiệp đóng/hủy phòng khi có sự cố; đây không phải quyền kết thúc sớm thông thường của mọi chủ phòng.

### 4.2. Luyện tập

- Chọn môn, độ khó hoặc ngẫu nhiên, số câu (10, 20, 30) và thời gian.
- Chỉ bốc câu `APPROVED` có `usage_type = 'PRACTICE'`; câu `EXAM` không xuất hiện trong luyện tập.
- Gửi `REQ_PRACTICE`, làm bài, nhận điểm, số câu đúng và giải thích từng câu sau khi nộp theo luồng nghiệp vụ ở mục 6.2 của PDF.
- Kết quả lưu trong `exam_results` với `mode = 'PRACTICE'`, `room_id = NULL`, phục vụ lịch sử và đồ thị tiến độ.
- STUDENT và TEACHER được luyện tập theo ma trận RBAC.

### 4.3. Ngân hàng câu hỏi và kiểm duyệt

Mỗi câu hỏi có môn, chủ đề, độ khó **1: Dễ, 2: Trung bình, 3: Khó**, `usage_type` **PRACTICE hoặc EXAM**, nội dung, bốn phương án, đáp án, giải thích, người tạo/duyệt và `review_note`.

```text
TEACHER: DRAFT --Gửi duyệt--> UNDER_REVIEW
ADMIN:                       UNDER_REVIEW --Phê duyệt--> APPROVED
                             UNDER_REVIEW --Từ chối + ghi chú--> DRAFT
```

Giảng viên không được duyệt bất kỳ câu hỏi nào. Chỉ ADMIN xử lý câu `UNDER_REVIEW`; từ chối trả về `DRAFT` kèm ghi chú, không tạo trạng thái lưu trữ `REJECTED`. Trigger CSDL từ chối bản ghi `APPROVED` có người duyệt không phải ADMIN.

Chỉ câu `APPROVED` được dùng, đúng mục đích: thi dùng `EXAM`, luyện tập dùng `PRACTICE`. Muốn dùng ở cả hai chế độ thì soạn hai câu riêng. ADMIN xem mọi câu; TEACHER xem câu mình tạo ở mọi trạng thái và câu đã duyệt.

### 4.4. Lịch sử và đồ thị

- Sinh viên xem lịch sử và biểu đồ đường thể hiện điểm theo thời gian.
- Giảng viên xem phổ điểm của phòng mình; ADMIN xem thống kê theo quyền.
- Biểu đồ cột chia phổ điểm thành các khoảng 0-2, 2-4, 4-6, 6-8, 8-10.
- Đồ thị dùng `GtkDrawingArea` và Cairo, có trục, nhãn giá trị và chú giải.

### 4.5. Quản trị hệ thống

- Danh sách người dùng có lọc vai trò, trạng thái, từ khóa và phân trang.
- Tạo tài khoản giảng viên, khóa/mở khóa, thay đổi vai trò, đặt lại mật khẩu tạm.
- Duyệt hoặc từ chối câu `UNDER_REVIEW` kèm ghi chú; ADMIN không soạn câu hỏi, không tạo/bắt đầu phòng và không làm bài.
- Quản lý môn học theo yêu cầu nghiệp vụ của đặc tả.
- Giám sát số người dùng theo vai trò, số phiên online, số phòng đang thi và số bài nộp trong ngày.
- Xem nhật ký theo thời gian, người dùng, hành động và kết quả.
- Ngắt phiên người dùng hoặc đóng/hủy phòng cưỡng chế; ghi người can thiệp vào `closed_by`.
- Thu hồi phiên khi thay đổi vai trò hoặc trạng thái tài khoản; thao tác nguy hiểm trên giao diện có hộp thoại xác nhận.

## 5. Kiến trúc hệ thống

```text
Client GTK3 (nhiều máy trong LAN)
  GTK Main Loop <--- g_idle_add() --- Network Worker Thread
                                         |
                                  TCP unicast :8888
                                         |
Server C: luồng sự kiện chính, select() + non-blocking
  Network Engine -> Protocol Parser -> Auth & Session / RBAC
                                         |
                              Exam Manager / Admin Manager
                                         |
                        Hàng đợi công việc DB (mutex + cond)
                                         |
                     4 DB workers, mỗi worker một PGconn
                                         |
                          libpq + TLS -> Supabase PostgreSQL
                                         |
                  Hàng đợi kết quả + self-pipe -> luồng chính
```

### 5.1. Phân tách module

| Module | Trách nhiệm |
|---|---|
| `network_engine` | Socket, bind/listen/accept, `select()`, non-blocking, timeout, pipe DB |
| `protocol_parser` | Đóng/gỡ khung, header/payload, magic, checksum, hỗ trợ đọc/ghi đủ byte |
| `auth_session` | Tài khoản, SHA-256 + Salt, token, phiên, reconnect, kiểm tra RBAC |
| `exam_manager` | Phòng thi, bốc/xáo đề, đáp án, thời gian, chấm bài, luyện tập |
| `db_engine` | Kết nối libpq, hàng đợi, nhóm luồng DB và truy vấn có tham số |
| `logger` | Console, file dự phòng, ghi theo lô vào `activity_logs` |
| `admin_manager` | Nghiệp vụ quản trị bổ sung của phiên bản 2.0 |

Đặc tả mô tả sáu module lõi và bổ sung `admin_manager` trong cấu trúc mã nguồn v2.0.

### 5.2. Quy tắc xử lý đồng thời

- Chỉ luồng chính truy cập trạng thái phòng, Session Cache và gửi dữ liệu ra socket.
- Luồng DB chỉ xử lý truy vấn và trả dữ liệu qua hàng đợi; không sửa phiên/phòng hoặc ghi socket.
- Hàng đợi DB được đồng bộ bằng `pthread_mutex_t` và `pthread_cond_t`; hoàn tất công việc thì báo qua self-pipe để đánh thức `select()`.
- Không gọi truy vấn DB đồng bộ trong vòng lặp mạng. Câu trả lời đang làm được giữ trong RAM, kết quả và thay đổi trạng thái được ghi ở các mốc quan trọng.
- Mỗi client có bộ đệm nhận và hàng đợi gửi riêng. Khi gặp `EAGAIN/EWOULDBLOCK`, lưu phần chưa xử lý và tiếp tục lúc socket sẵn sàng; không chờ chặn vòng lặp.
- Timeout 1 giây phục vụ kiểm tra thời gian thi, dọn phiên quá hạn và heartbeat. `select()` bị giới hạn bởi `FD_SETSIZE`, nên phải kiểm soát số lượng và giá trị file descriptor.

### 5.3. Luồng giao diện GTK3

Client dùng worker TCP cho kết nối và nhận dữ liệu. Đăng nhập chuyển phản hồi về GTK bằng `g_idle_add()`. Trong ca thi, worker đọc socket và chuyển sự kiện qua `GAsyncQueue`. GTK lấy sự kiện bằng `g_timeout_add()` để cập nhật giao diện trên luồng chính.

Sau `RES_LOGIN`, `ui_manager` chọn `ui_admin`, `ui_teacher` hoặc `ui_student`. Các màn hình chính gồm đăng nhập/đăng ký, quản lý phòng và câu hỏi của giảng viên, sảnh sinh viên, làm bài, lịch sử/đồ thị và bảng điều khiển quản trị.

## 6. Giao thức ứng dụng

### 6.1. Header nhị phân 16 byte

Mỗi khung gồm **header cố định 16 byte + payload có độ dài `payload_len`**. Opcode nằm trong header; không dùng định dạng cũ chỉ có tiền tố độ dài 4 byte và opcode dạng chuỗi.

| Trường | Kích thước | Ý nghĩa |
|---|---|---|
| `magic` | 2 byte | `0x54 0x45` (`T`, `E`) |
| `version` | 1 byte | Phiên bản giao thức `0x01` |
| `msg_type` | 1 byte | Opcode |
| `seq_id` | 4 byte | Số thứ tự gói, network byte order |
| `payload_len` | 4 byte | Độ dài payload, tối đa 65.536 byte (64 KiB), network byte order |
| `checksum` | 2 byte | Internet Checksum (RFC 1071) trên payload |
| `reserved` | 2 byte | `0x00 0x00` |

Phiên bản tài liệu là **2.0**, còn trường phiên bản giao thức vẫn là **`0x01`**. Payload chứa các trường theo từng opcode; đặc tả có sử dụng dấu `|` trong biểu diễn đề thi.

Server từ chối và đóng kết nối nếu magic sai, phiên bản không được hỗ trợ hoặc độ dài vượt giới hạn. Phải kiểm tra tính toàn vẹn trước khi sử dụng payload.

TCP là dòng byte, nên phải xử lý cả một khung bị chia qua nhiều lần nhận và nhiều khung trong một lần nhận. `readn()`/`writen()` phục vụ đọc/ghi đủ byte ở ngữ cảnh phù hợp; server non-blocking sử dụng máy trạng thái tích lũy khung và hàng đợi gửi, không gọi hàm chờ chặn cho đủ khung.

### 6.2. Danh mục opcode

Bảng sau tóm tắt tên và giá trị theo mục 2.4 của PDF. Payload và kiểm tra quyền chi tiết cần được thống nhất khi hiện thực giao thức.

| Mã | Tên | Chức năng |
|---|---|---|
| `0x01` / `0x02` | `REQ_REGISTER` / `RES_REGISTER` | Đăng ký username, password, fullname; chỉ tạo STUDENT |
| `0x03` / `0x04` | `REQ_LOGIN` / `RES_LOGIN` | Đăng nhập; trả trạng thái, token, vai trò, họ tên |
| `0x05` | `REQ_LOGOUT` | Đăng xuất |
| `0x06` / `0x07` | `REQ_RECONNECT` / `RES_RECONNECT` | Khôi phục phiên bằng token và phòng; trả thời gian và trạng thái bài |
| `0x10` / `0x11` | `REQ_CREATE_ROOM` / `RES_CREATE_ROOM` | Giảng viên tạo phòng |
| `0x12` / `0x13` | `REQ_LIST_ROOMS` / `RES_LIST_ROOMS` | Lọc theo session: phòng được chỉ định/phòng mình tạo/tất cả |
| `0x14` / `0x15` | `REQ_JOIN_ROOM` / `RES_JOIN_ROOM` | Vào phòng được chỉ định trước khi hết hạn chuẩn bị |
| `0x16` | `REQ_START_ROOM` | Chủ phòng bắt đầu ca thi |
| `0x17` | `NOTIFY_START_EXAM` | Server phát đề và thông tin ca thi |
| `0x18` | `ACK_EXAM_RCV` | Xác nhận đã nhận đủ đề hợp lệ |
| `0x19` / `0x1A` | `REQ_ASSIGN_STUDENTS` / `RES_ASSIGN_STUDENTS` | TEACHER thêm/gỡ danh sách thí sinh trong phòng mình tạo |
| `0x1B` / `0x1C` | `REQ_LIST_STUDENTS` / `RES_LIST_STUDENTS` | TEACHER tìm STUDENT đang ACTIVE; chỉ trả username và họ tên, có phân trang |
| `0x1F` | `NOTIFY_EXAM_PREP` | Số giây chuẩn bị còn lại của phòng |
| `0x20` / `0x21` | `REQ_UPDATE_ANS` / `RES_UPDATE_ANS` | Cập nhật lựa chọn theo chỉ số câu |
| `0x22` / `0x23` | `REQ_SUBMIT_EXAM` / `RES_SUBMIT_EXAM` | Nộp bài; trả điểm, số đúng, tổng câu, thời gian |
| `0x24` | `NOTIFY_TIME_OUT` | Hết giờ, server tự thu bài |
| `0x25` | `REQ_EXAM_READY` | Sinh viên sẵn sàng nhận đề và bắt đầu tính giờ |
| `0x30` / `0x31` | `REQ_PRACTICE` / `RES_PRACTICE` | Luyện tập, chỉ câu APPROVED loại PRACTICE |
| `0x40` / `0x41` | `REQ_VIEW_RESULTS` / `RES_VIEW_RESULTS` | Xem kết quả theo phạm vi vai trò và sở hữu |
| `0x42` / `0x43` | `REQ_VIEW_HISTORY` / `RES_VIEW_HISTORY` | Lịch sử bài làm |
| `0x50` | `REQ_ADD_QUESTION` | TEACHER thêm câu DRAFT, gồm usage_type PRACTICE/EXAM |
| `0x51` | `REQ_REVIEW_QUES` | Chỉ ADMIN duyệt/từ chối câu UNDER_REVIEW kèm ghi chú |
| `0x52` / `0x53` | `REQ_LIST_QUESTIONS` / `RES_LIST_QUESTIONS` | Lọc môn/chủ đề/độ khó/usage_type/status, áp dụng phạm vi ADMIN/TEACHER |
| `0x54` | `REQ_SUBMIT_REVIEW` | TEACHER gửi câu DRAFT của mình sang UNDER_REVIEW |
| `0x55` | `REQ_EDIT_QUESTION` | Sửa câu nháp của chính mình |
| `0x56` / `0x57` | `REQ_LIST_SUBJECTS` / `RES_LIST_SUBJECTS` | Danh mục môn theo quyền |
| `0x58` / `0x59` | `REQ_ADM_SAVE_SUBJECT` / `RES_SAVED` | ADMIN cập nhật môn. RES_SAVED cũng xác nhận thao tác ghi câu hỏi |
| `0x60` / `0x61` | `REQ_PING` / `RES_PONG` | Heartbeat |
| `0x70` / `0x71` | `REQ_ADM_LIST_USERS` / `RES_ADM_LIST_USERS` | Danh sách người dùng có lọc và phân trang |
| `0x72` / `0x73` | `REQ_ADM_CREATE_USER` / `RES_ADM_CREATE_USER` | ADMIN tạo tài khoản |
| `0x74` / `0x75` | `REQ_ADM_UPDATE_USER` / `RES_ADM_UPDATE_USER` | Đổi vai trò hoặc trạng thái |
| `0x76` / `0x77` | `REQ_ADM_RESET_PWD` / `RES_ADM_RESET_PWD` | Đặt lại mật khẩu tạm |
| `0x78` / `0x79` | `REQ_ADM_VIEW_LOGS` / `RES_ADM_VIEW_LOGS` | Xem nhật ký |
| `0x7A` / `0x7B` | `REQ_ADM_STATS` / `RES_ADM_STATS` | Thống kê hệ thống |
| `0x7C` / `0x7D` | `REQ_ADM_CLOSE_ROOM` / `RES_ADM_CLOSE_ROOM` | Đóng/hủy phòng cưỡng chế |
| `0x7E` / `0x7F` | `REQ_ADM_KICK_SESSION` / `RES_ADM_KICK_SESSION` | Ngắt phiên người dùng |
| `0xFF` | `RES_ERROR` | Lỗi, ví dụ `PERMISSION_DENIED`, `INVALID_STATE`, `DB_ERROR` |

Khi phát đề, client kiểm tra `total_questions` và các `question_index` từ 1 đến N. PDF còn nêu `REQ_RESEND_EXAM` khi sai checksum và `REQ_RETRY_QUESTION` khi thiếu câu nhưng chưa gán mã opcode cho hai lệnh này.

## 7. Cơ sở dữ liệu Supabase

### 7.1. Các bảng chính

| Bảng | Nội dung và ràng buộc quan trọng |
|---|---|
| `users` | UUID, username duy nhất (3-32 ký tự chữ/số/`_`/`.`/`-`), Salt, hash, họ tên, vai trò, trạng thái, số lần đăng nhập sai, `must_change_pwd` |
| `subjects` | Mã môn `code` là khóa chính, tên môn, cờ ẩn `hidden` |
| `questions` | Môn, chủ đề, độ khó, usage_type PRACTICE/EXAM, A-D, đáp án/giải thích, trạng thái, review_note; trigger bắt buộc người duyệt APPROVED là ADMIN |
| `exam_rooms` | Mã phòng duy nhất, môn, số câu, thời gian, cơ cấu độ khó, trạng thái, người tạo/đóng; tổng cơ cấu bằng số câu |
| `room_participants` | Khóa `(room_id, user_id)`; assigned_by, assigned_at, join_status ASSIGNED/JOINED, joined_at có thể NULL |
| `exam_results` | Điểm, số đúng/tổng câu, thời gian, chi tiết đáp án JSONB, thời điểm nộp, mode EXAM/PRACTICE |
| `exam_session_snapshots` | Token, người dùng/phòng, câu/đáp án/option_order JSONB, remaining_sec, paused, disconnect_count, disconnected_at và updated_at |
| `activity_logs` | Thời điểm, IP, username, hành động, kết quả, chi tiết |

Trạng thái tài khoản: `ACTIVE`, `PENDING`, `LOCKED`. Trạng thái phòng: `WAITING`, `RUNNING`, `FINISHED`, `CANCELLED`.

`exam_results` có unique index `(room_id, user_id)` với điều kiện `room_id IS NOT NULL`, tránh ghi hai kết quả cho một lượt thi chính thức khi nộp tay trùng với hết giờ. Lượt luyện tập có `room_id = NULL` nên được lưu nhiều lần.

### 7.2. Truy cập và toàn vẹn dữ liệu

- Truy vấn có tham số qua `PQexecParams()` (`$1`, `$2`, ...), không ghép dữ liệu người dùng vào SQL.
- Dùng ràng buộc, giao dịch và cập nhật có điều kiện để kiểm soát đồng thời; bắt đầu phòng chỉ thành công khi trạng thái hiện tại là `WAITING`.
- Bật RLS trên mọi bảng, không tạo policy cho API công khai; thu hồi quyền bảng của `anon` và `authenticated` theo schema trong PDF.
- Server dùng kết nối PostgreSQL trực tiếp hoặc session pooler với tài khoản DB có quyền phù hợp. Máy trạm không giữ chuỗi kết nối DB.
- Dữ liệu nghiệp vụ chuyển sang PostgreSQL; file log cục bộ chỉ là kênh ghi log/dự phòng, không phải kho dữ liệu chính.

## 8. Bảo mật, phiên và chịu lỗi

### 8.1. Tài khoản và mật khẩu

- Sinh Salt ngẫu nhiên 8 byte từ `/dev/urandom`, biểu diễn thành 16 ký tự hex.
- Băm `SHA-256(password + salt)`, lưu hash 64 ký tự hex; không lưu mật khẩu rõ. Đặc tả cho phép tăng số vòng băm.
- So sánh hash bằng hàm constant-time.
- Sai mật khẩu 5 lần thì tài khoản chuyển `LOCKED`, chỉ ADMIN mở khóa; đăng nhập thành công đặt lại bộ đếm sai.
- Tài khoản tạo/đặt lại bằng mật khẩu tạm có `must_change_pwd = true` và phải đổi mật khẩu lần đăng nhập đầu.
- ADMIN đầu tiên được tạo cục bộ bằng `--create-admin`, nhập mật khẩu từ terminal không hiển thị ký tự.

Theo phạm vi đặc tả, kết nối client-server trên LAN chưa bọc TLS; mật khẩu đi qua TCP. TLS cho chặng LAN hoặc challenge-response là hướng mở rộng. Chặng server-Supabase bắt buộc `sslmode=require`.

### 8.2. Giữ và khôi phục phiên

1. Đăng nhập thành công cấp token ngẫu nhiên **32 ký tự hex**; các thông điệp sau xác thực gắn với token phiên.
2. RAM giữ token, vai trò, phòng, đề/đáp án cá nhân, `exam_end_at`, `remaining_sec`, `paused`, `disconnect_count` và thời điểm mất kết nối.
3. Mất mạng khi đang thi: tính `remaining_sec = max(0, exam_end_at - now)`, đặt `paused = 1`, socket `-1`, tăng số lần mất kết nối và bắt đầu ân hạn **300 giây**. Đồng hồ cá nhân dừng; thời gian offline không bị trừ.
4. `REQ_RECONNECT` hợp lệ trong giới hạn gắn socket mới, đặt `exam_end_at = now + remaining_sec`, `paused = 0`, trả đề, đáp án đã chọn và số giây như lúc đóng băng.
5. Tối đa **3 lần** mất mạng trong ca thi. Lần thứ tư hoặc hết ân hạn thì tự nộp với đáp án đã lưu và ghi `AUTO_SUBMIT`; ghi log các lần mất/nối lại kèm IP, thời lượng. Phòng chỉ FINISHED khi mọi phiên đã nộp/tự nộp.
6. Khoảng **10 giây**, ghi snapshot phiên thay đổi theo lô, gồm `remaining_sec`, `paused`, `disconnect_count`. Server khởi động lại nạp phiên còn hạn ở trạng thái đóng băng, chờ reconnect; cần giữ mốc ân hạn, không tự cấp lại thời gian không giới hạn.

Server xử lý vào phòng, phát đề, ACK, sửa đáp án, nộp bài và khôi phục phiên qua TCP. Xem [giao thức thi](docs/protocol.md) để biết cấu trúc payload và quy tắc thời gian.

### 8.3. Mất kết nối cơ sở dữ liệu

Luồng DB gọi `PQreset()` và thử lại tối đa 3 lần với thời gian chờ tăng dần. Nếu vẫn thất bại, thao tác cần CSDL trả `RES_ERROR(DB_ERROR)`; vòng lặp socket không bị chặn. Bài đang thi tiếp tục trong RAM; kết quả nộp được giữ trong hàng đợi để ghi khi kết nối phục hồi.

Có thể chuẩn bị PostgreSQL cục bộ cùng schema để dự phòng và đổi `DATABASE_URL`. Đây là phương án vận hành cần chuẩn bị dữ liệu, không phải cơ chế chuyển đổi tự động đã được triển khai.

## 9. Cấu trúc thư mục

Cấu trúc theo mục 8.1 của PDF đã được tạo. Các file nghiệp vụ có khung API/helper hoặc điểm mở rộng; sự hiện diện của file không có nghĩa chức năng đã hoàn tất. Các thư mục `scripts`, `tests`, `docs`, `.github` hỗ trợ thiết lập và kiểm thử.

```text
LTM-BTL-NetQuiz/
├── README.md
├── Makefile
├── .env.example
├── .gitignore
├── .gitattributes
├── .editorconfig
├── .github/workflows/build.yml
├── db/
│   ├── schema.sql
│   ├── seed.sql
│   ├── sample-questions.sql
│   └── migrations/001_spec_38.sql
├── server/
│   ├── main.c
│   ├── network_engine.c / .h
│   ├── protocol_parser.c / .h
│   ├── auth_session.c / .h
│   ├── exam_manager.c / .h
│   ├── admin_manager.c / .h
│   ├── db_engine.c / .h
│   └── logger.c / .h
├── client/
│   ├── main.c
│   ├── client_network.c / .h
│   ├── ui_login.c
│   ├── ui_admin.c
│   ├── ui_teacher.c
│   ├── ui_student.c
│   ├── ui_exam.c
│   ├── ui_charts.c
│   └── ui_manager.h
├── common/
│   ├── protocol.h
│   ├── protocol.c
│   └── sha256.c / .h
├── scripts/              setup-ubuntu.sh, doctor.sh, run-server.sh, check.sh
├── tests/                kiểm thử core, TCP và GTK3
├── docs/                 development.md, protocol.md
├── build/                sản phẩm kiểm thử, không đưa lên Git
├── bin/
└── logs/
    └── server_activity.log
```

## 10. Kế hoạch cài đặt và chạy

> Có thể build và chạy chế độ kiểm tra kết nối ngay. Kết nối Supabase cần tự tạo project và điền cấu hình thật; không có thông tin truy cập mặc định. Ứng dụng hỗ trợ tạo ADMIN bằng CLI, đăng nhập và đổi mật khẩu tạm. Hướng dẫn chi tiết cho Windows/WSL ở [docs/development.md](docs/development.md).

### 10.1. Cài thư viện trên Ubuntu 22.04

```bash
sudo apt update
sudo apt install build-essential pkg-config libgtk-3-dev libpq-dev libssl-dev postgresql-client python3 xvfb xauth
```

Server liên kết `libpq`, OpenSSL, pthread và libm; client liên kết GTK3, pthread và libm. Cờ biên dịch gồm `-Wall -Wextra -Wpedantic -std=c11 -O2 -D_POSIX_C_SOURCE=200809L -Icommon`. Dùng `make doctor` để kiểm tra dependency; `bash scripts/check.sh` để build với `-Werror` và chạy các kiểm thử hiện có. Trên Windows, thực hiện trong Ubuntu WSL thay vì gcc native Windows.

### 10.2. Khởi tạo Supabase và cấu hình server

1. Tạo project Supabase.
2. Trong SQL Editor của project trống, chạy `db/schema.sql` một lần, sau đó `db/seed.sql`. Seed chỉ thêm môn, không tạo tài khoản/mật khẩu mặc định. Fixture tùy chọn cần một TEACHER và một ADMIN, tạo 120 câu cho IT4062 và IT3080, mỗi môn có 30 câu EXAM và 30 câu PRACTICE. Nếu đã có schema cũ, xem hướng dẫn migration tại `docs/development.md`, không chạy đè schema khởi tạo.
3. Lấy chuỗi kết nối PostgreSQL trực tiếp hoặc pooler **session mode** (theo đặc tả: cổng 5432), kèm `sslmode=require`.
4. Đặt chuỗi kết nối trên máy chủ qua biến môi trường:

```bash
# Thay các giá trị mẫu bằng thông tin dự án; không đưa thông tin thật lên Git.
export DATABASE_URL='postgresql://postgres.<project-ref>:<db-password>@<pooler-host>:5432/postgres?sslmode=require'
```

Nếu dùng file `.env`, sao chép từ `.env.example`, sửa cấu hình và đặt quyền `600`. File đã được loại khỏi Git. Chạy `bash scripts/run-server.sh` để nạp cấu hình shell tin cậy này; chương trình C chỉ đọc biến môi trường, không tự parse `.env`. Chỉ commit `.env.example` chứa giá trị mẫu. Không đưa `DATABASE_URL` hoặc mật khẩu DB vào mã nguồn/client.

### 10.3. Biên dịch và tạo ADMIN đầu tiên

```bash
make
./bin/exam_server --check-db
./bin/exam_server --create-admin admin01
```

Lệnh tạo ADMIN chạy cục bộ trên máy chủ và yêu cầu nhập mật khẩu. Không chỉnh file `users.txt` để cấp quyền như thiết kế lưu trữ cũ.

### 10.4. Chạy trong LAN

Ví dụ máy chủ có IP `192.168.1.100`, dùng cổng `8888`:

```bash
# Trên máy chủ, khi cần mở cổng qua UFW:
sudo ufw allow 8888/tcp

# Khởi chạy server sau khi đã cấu hình DATABASE_URL:
./bin/exam_server 8888
```

Trên mỗi máy trạm có môi trường GTK3:

```bash
./bin/exam_client 192.168.1.100 8888
```

Theo luồng mục tiêu sau khi triển khai: ADMIN tạo giảng viên; sinh viên tự đăng ký STUDENT. TEACHER soạn câu PRACTICE/EXAM và gửi duyệt, ADMIN duyệt; giảng viên tạo phòng rồi chỉ định thí sinh. Tài khoản mật khẩu tạm phải đổi lần đầu. Hiện chỉ có màn hình thử kết nối; server mặc định bind `127.0.0.1`, đặt `SERVER_HOST=0.0.0.0` khi chủ động chạy LAN.

## 11. Kế hoạch kiểm thử

`make test` hiện chạy kiểm thử core (wire format/checksum, SHA-256, parser, helper RBAC), TCP (phân mảnh/dính gói, payload tối đa, gói lỗi, 30 client và lỗi DB) và GTK smoke qua Xvfb. Không cần Supabase thật. Các ca dưới đây là tiêu chí nghiệm thu toàn hệ thống; những luồng nghiệp vụ chưa được triển khai chưa thể coi là đã vượt qua kiểm thử.

| Nhóm | Kịch bản | Kết quả mong đợi |
|---|---|---|
| Framing | Chia nhỏ header/payload qua nhiều lần gửi; ghép nhiều khung trong một lần gửi | Tái lập đúng từng khung, không thiếu hoặc xử lý lặp |
| Kiểm tra gói | Magic/version sai, payload quá 65.536 byte, checksum sai | Từ chối gói theo giao thức; trường hợp header không hợp lệ đóng kết nối, server không sập |
| Phát đề | Đề 50 câu bị chia nhiều TCP segment; thiếu chỉ số câu hoặc sai checksum | Client phát hiện thiếu/hỏng, yêu cầu gửi lại; chỉ ACK khi đủ đề hợp lệ |
| LAN nhiều client | 5-10 máy trạm đồng thời hoạt động | Giao diện phản hồi, không lẫn dữ liệu hoặc trạng thái |
| RBAC | STUDENT gửi opcode tạo phòng hoặc quản trị | `PERMISSION_DENIED` và có log |
| Sở hữu | Giảng viên thao tác phòng người khác; sinh viên xem kết quả người khác | Bị từ chối dù có quyền theo nhóm opcode |
| Kiểm duyệt | TEACHER duyệt câu bất kỳ hoặc bốc câu DRAFT/UNDER_REVIEW | Bị chặn; chỉ ADMIN duyệt, chỉ câu APPROVED được dùng |
| Mục đích câu hỏi | Bốc EXAM vào luyện tập hoặc PRACTICE vào phòng thi | Bị loại; hai nhóm câu tách riêng |
| Chỉ định và phạm vi | Hai giảng viên, hai sinh viên có danh sách phòng khác nhau | Mỗi giảng viên chỉ thấy phòng mình tạo; sinh viên chỉ thấy/vào phòng được chỉ định |
| Cấu hình phòng | Tổng cơ cấu sai hoặc không đủ câu đã duyệt | Từ chối tạo/bắt đầu với thông báo phù hợp |
| Thời gian và nộp bài | Nộp sớm, hết giờ; nộp tay đồng thời tự thu | Chấm đúng thang 10, chỉ một kết quả cho mỗi thí sinh trong phòng |
| Nộp đồng thời | 10 thí sinh nộp cùng lúc | Mỗi người một bản ghi, đúng điểm, không chặn vòng lặp mạng |
| Mất mạng client | Rút mạng 30 giây rồi nối lại | Đồng hồ đứng yên lúc mất mạng, nối lại tiếp tục từ số giây cũ; đáp án giữ nguyên |
| Giới hạn mất mạng | Hết 300 giây ân hạn hoặc mất mạng lần thứ tư | Tự nộp đáp án đã chọn, ghi AUTO_SUBMIT; không kéo dài bài thi vô hạn |
| Phiên quá hạn | Reconnect sau TTL hoặc dùng token đã thu hồi | Từ chối khôi phục; phiên thi quá hạn đã được tự nộp |
| ADMIN | Tạo giảng viên, khóa tài khoản, đổi vai trò, reset mật khẩu, ngắt phiên, đóng phòng | Quyền và trạng thái được cập nhật, thu hồi phiên theo chính sách, đầy đủ log |
| Bảo vệ ADMIN | Tự khóa/tự hạ quyền hoặc vô hiệu hóa ADMIN cuối cùng | Bị từ chối |
| Mất CSDL | Ngắt Internet máy chủ khi đang thi | Bài tiếp tục trong RAM; thao tác DB trả DB_ERROR khi thất bại, kết quả được ghi lại sau phục hồi |
| Khởi động lại server | Dừng/chạy lại giữa ca thi khi có snapshot | Nạp phiên còn hạn và phục hồi theo snapshot gần nhất |
| Giao diện | Nhận đề/truy vấn chậm trong lúc tương tác | GTK không treo, cập nhật widget qua GTK Main Loop |

Dùng công cụ kiểm thử có khả năng dựng header nhị phân, độ dài và checksum; không gửi lệnh văn bản thuần bằng `netcat` như thể đó là một khung hợp lệ. Wireshark hỗ trợ quan sát phân mảnh TCP.

## 12. Đối chiếu thang điểm trong đặc tả

Bảng này đối chiếu riêng theo PDF v2.0. Bảng phân công của nhóm ở mục 2 là **30 điểm**, gồm 27 điểm ban đầu và 3 điểm RBAC. Riêng tiêu chí phân loại câu hỏi, nhóm giữ **2 điểm** theo bảng được cung cấp, còn PDF ghi **3 điểm**; vì vậy không cộng tổng bảng PDF để thay cho tổng phân công của nhóm. Điểm và người thực hiện của nhóm được xác định tại mục 2.

| Tiêu chí | Điểm | Thành phần dự kiến |
|---|---|---|
| Xử lý truyền dòng | 1 | Header 16 byte, readn/writen, máy trạng thái ghép khung |
| Socket I/O server | 2 | select, non-blocking, self-pipe |
| Đăng ký và quản lý tài khoản | 2 | auth_session, admin_manager, users |
| Đăng nhập và quản lý phiên | 2 | Token, cache, reconnect, snapshots |
| Kiểm soát quyền truy cập | 1 | Bảng quyền opcode và kiểm tra sở hữu |
| Luyện tập | 1 | exam_manager, ui_student |
| Tạo phòng thi | 2 | exam_manager, ui_teacher, chỉ định thí sinh |
| Danh sách phòng | 1 | Lọc theo vai trò/sở hữu/chỉ định |
| Tham gia phòng | 2 | room_participants, ASSIGNED sang JOINED |
| Bắt đầu bài thi | 1 | Chuyển trạng thái nguyên tử, xáo đề, phát TCP unicast |
| Thay đổi phương án trả lời | 1 | REQ_UPDATE_ANS, Session Cache |
| Nộp bài và chấm điểm | 2 | Thang 10, exam_results, chống trùng |
| Xem kết quả các phòng | 1 | Phạm vi kết quả theo vai trò |
| Ghi log hoạt động | 1 | logger, activity_logs, file cục bộ |
| Phân loại câu hỏi | 3 | Chủ đề, độ khó, PRACTICE/EXAM, TEACHER soạn và ADMIN duyệt |
| Lưu trữ bài thi và đồ thị | 2 | exam_results, Cairo |
| Giao diện đồ họa | 3 | GTK3, tách luồng mạng và giao diện |
| Phân quyền theo vai trò | 3 | ADMIN/TEACHER/STUDENT, giao diện theo vai trò |
| Quản trị hệ thống | Nâng cao | Người dùng, nhật ký, thống kê, can thiệp khẩn cấp |
| Chịu lỗi CSDL và server | Nâng cao | Hàng đợi ghi lại, snapshot phiên |

## 13. Các điểm cần chốt khi triển khai

- **Tạo ADMIN bổ sung:** mục 4.3 ghi không có opcode tạo ADMIN từ xa, trong khi catalog `REQ_ADM_CREATE_USER` có trường role và mục 6.5 cho phép ADMIN tạo ADMIN khác. Cách tạo ADMIN đầu tiên bằng CLI đã rõ; chính sách tạo ADMIN bổ sung cần thống nhất.
- **Opcode bổ sung.** Các mã 0x55–0x59 cho sửa câu hỏi, môn học và xác nhận ghi được mô tả trong [docs/protocol.md](docs/protocol.md). Cần dùng cùng phiên bản client và server.
- **Payload luyện tập:** catalog mô tả `RES_PRACTICE` chứa đề kèm đáp án/giải thích, còn luồng nghiệp vụ mô tả nhận giải thích sau khi nộp. Cần chốt thời điểm gửi và giao thức nộp bài luyện tập.
- **Thời gian thi:** server chờ ACK tối đa 300 giây. Khi khởi động lại, phiên đang chạy được đóng băng từ mốc snapshot cuối. Phiên đã đóng băng dùng mốc `disconnected_at`.
- **Khôi phục đề cá nhân:** server đọc `question_ids`, `option_order` và `answers` để dựng lại đề theo thứ tự của thí sinh từ ngân hàng câu hỏi.
- **Quản lý môn học.** ADMIN thêm, đổi tên, ẩn và hiện lại môn. Giữ nguyên mã môn để bảo toàn liên kết với câu hỏi và lịch sử.
- **Mã hóa trường.** Header dùng big-endian. Mỗi yêu cầu đã đăng nhập đặt token ở đầu. Xem cách escape trong [docs/protocol.md](docs/protocol.md).

Khi triển khai cần xác nhận việc dùng Supabase phù hợp yêu cầu môn học, vì đề gốc được tài liệu nhắc đến sử dụng file text. Các khuyến nghị vận hành trong PDF là nội dung tham khảo cho nhóm, không phải các thao tác đã được thực hiện trong kho mã này.

## 14. Quy ước làm việc và tài liệu

- Thống nhất `common/protocol.h` trước khi tích hợp; thay đổi opcode, payload hoặc schema phải được cả nhóm cập nhật đồng bộ.
- Mỗi thành viên làm trên nhánh chức năng; tích hợp sau khi biên dịch sạch với `-Wall -Wextra` và vượt qua các ca kiểm thử liên quan.
- Không commit thông tin DB, mật khẩu, token phiên hoặc file `.env` thật.
- Cập nhật trạng thái README khi bổ sung mã nguồn, script SQL và kết quả kiểm thử thực tế.

Tài liệu chính: **Đặc tả thiết kế hệ thống thi trực tuyến phân tán qua mạng LAN, phiên bản 2.0**, gồm kiến trúc và giao thức (chương 1-3), Supabase và bảo mật/phiên (chương 4-5), nghiệp vụ và GTK3 (chương 6-7), triển khai/kiểm thử (chương 8), đối chiếu thang điểm (chương 9).

Tài liệu học tập bổ trợ từ README ban đầu: bài giảng Lập trình mạng IT4062; W. Richard Stevens, *UNIX Network Programming, Volume 1*, ấn bản 3; Michael Donahoo và Kenneth Calvert, *TCP/IP Sockets in C: Practical Guide for Programmers*.
