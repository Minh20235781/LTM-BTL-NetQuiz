# NetQuiz - Hệ thống thi trắc nghiệm qua mạng LAN

Bài tập lớn môn **Lập trình mạng (IT4062)**. NetQuiz là hệ thống client-server viết bằng C trên Linux, phục vụ thi trắc nghiệm và luyện tập qua mạng LAN. Client sử dụng **GTK3**, giao tiếp với server bằng **TCP unicast**; server lưu dữ liệu trên **Supabase PostgreSQL** thông qua **libpq**.

README này được cập nhật theo **bản đặc tả v2.0 mới nhất, 38 trang** (tệp `Đặc-tả-hệ-thống-thi-trực-tuyến-mạng-LAN-C-Socket-GTK3-Supabase-Admin (1).pdf`). Bản này thay quy tắc kiểm duyệt, phân loại mục đích câu hỏi, chỉ định phòng thi và xử lý đồng hồ khi mất kết nối so với bản 34 trang trước.

> **Trạng thái kho mã:** đã dựng bộ khung theo mục 9, có Makefile, schema/seed SQL, server TCP non-blocking, nhóm luồng DB, client GTK3 kiểm tra kết nối và kiểm thử nền tảng. Các luồng tài khoản, phòng thi, luyện tập, quản trị và khôi phục phiên đầy đủ **chưa được triển khai**. Các mục nghiệp vụ bên dưới mô tả mục tiêu theo đặc tả; xem [trạng thái hiện thực và hướng dẫn phát triển](docs/development.md).

**Chạy thử nhanh trong Ubuntu 22.04/WSL:**

```bash
bash scripts/setup-ubuntu.sh
make doctor
make -j2
make test
./bin/exam_server --no-db 8888
# Mở terminal Ubuntu thứ hai:
./bin/exam_client 127.0.0.1 8888
```

Client hiện có nút kiểm tra kết nối TCP, chưa có đăng nhập/làm bài. Chưa cần Supabase để chạy thử này; cấu hình cloud được chuẩn bị trong `.env.example`.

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
<<<<<<< HEAD
| 4 | Đăng nhập và quản lý phiên | 2 | Võ Huy Hoàng | Xác thực, cấp token 32 ký tự hex, đăng xuất/thu hồi phiên. Mất mạng thì đóng băng đồng hồ cá nhân, nối lại tiếp tục từ remaining_sec; tối đa 3 lần, ân hạn 300 giây mỗi lần, vượt giới hạn tự nộp và ghi AUTO_SUBMIT. Ghi snapshot khoảng 10 giây; xử lý lockout và đổi mật khẩu tạm. | |
| 5 | Kiểm soát quyền truy cập | 1 | Võ Huy Hoàng | Kiểm tra token, trạng thái phiên và tính hợp lệ của yêu cầu trước khi xử lý nghiệp vụ; cho phép các lệnh xác thực/khôi phục theo trạng thái phù hợp. Từ chối truy cập trái phép bằng RES_ERROR, gồm PERMISSION_DENIED hoặc INVALID_STATE, và phối hợp ghi log. | |
| 6 | Tham gia chế độ luyện tập | 1 | Võ Huy Hoàng | Cho phép STUDENT và TEACHER chọn môn, độ khó, số câu và thời gian; chỉ bốc câu APPROVED có usage_type PRACTICE, không dùng câu EXAM. Chấm thang 10, trả số đúng và giải thích sau nộp; lưu mode PRACTICE, room_id NULL. Chi tiết opcode nộp bài cần chốt theo mục 13. | |
| 7 | Tạo phòng thi | 2 | Nguyễn Nhật Minh | TEACHER tạo phòng và chọn danh sách STUDENT đang ACTIVE qua REQ_LIST_STUDENTS/REQ_ASSIGN_STUDENTS. Kiểm tra cơ cấu, đủ câu APPROVED loại EXAM; lưu phòng WAITING và room_participants với join_status ASSIGNED. Chỉ thao tác phòng do mình tạo. | |
| 8 | Xem danh sách phòng thi | 1 | Nguyễn Nhật Minh | Server lọc theo danh tính trong session: STUDENT chỉ thấy phòng được chỉ định, TEACHER chỉ thấy phòng mình tạo, ADMIN thấy tất cả. Trả thông tin cấu hình, thành viên và trạng thái WAITING/RUNNING/FINISHED/CANCELLED. | |
| 9 | Tham gia vào phòng thi | 2 | Nguyễn Nhật Minh | Chỉ STUDENT đã được chỉ định được vào phòng WAITING; cập nhật bản ghi room_participants từ ASSIGNED sang JOINED và thời điểm joined_at. Không tự thêm thí sinh ngoài danh sách khi có yêu cầu tham gia. | |
| 10 | Bắt đầu bài thi | 1 | Nguyễn Nhật Minh | Chủ phòng chuyển WAITING sang RUNNING bằng cập nhật có điều kiện. Bốc câu APPROVED loại EXAM đúng cơ cấu, xáo câu/phương án riêng cho thí sinh đã vào sảnh, gửi TCP unicast; chỉ kích hoạt giờ cá nhân sau ACK hợp lệ. | |
| 11 | Thay đổi phương án trả lời trước đó | 1 | Nguyễn Nhật Minh | Xử lý REQ_UPDATE_ANS cho thí sinh thuộc phòng, còn thời gian và chưa nộp; cập nhật lựa chọn mới nhất trong Session Cache. Giữ nhất quán ánh xạ câu/phương án cá nhân và phối hợp snapshot để phục hồi bài thi. | |
| 12 | Nộp bài và chấm điểm | 2 | Nguyễn Nhật Minh | Server chấm khi nộp sớm, hết giờ cá nhân, hết ân hạn hoặc quá số lần mất mạng; tính số đúng/tổng câu × 10. Ghi kết quả chống trùng; phòng chỉ FINISHED khi mọi phiên đã nộp hoặc tự nộp, không thu theo hạn phòng chung với phiên đang đóng băng. Hỗ trợ ADMIN đóng/hủy cưỡng chế. | |
| 13 | Xem kết quả thi của các phòng thi | 1 | Lê Minh Trọng | Hiển thị điểm, số câu đúng/tổng câu và thời gian làm bài theo phạm vi: ADMIN xem mọi phòng, TEACHER xem phòng mình tạo, STUDENT chỉ xem kết quả cá nhân sau khi phòng kết thúc. Server lọc dữ liệu trước khi gửi, không phát bảng điểm chung cho mọi thí sinh. | |
| 14 | Ghi log hoạt động | 1 | Lê Minh Trọng | Ghi kết nối, xác thực, thao tác phòng/thi, lỗi và vi phạm quyền ra console, logs/server_activity.log và bảng activity_logs qua hàng đợi DB. Ghi đầy đủ người thực hiện, đối tượng, hành động, kết quả cho thao tác ADMIN; cung cấp dữ liệu nhật ký và thống kê giám sát theo quyền. | |
| 15 | Phân loại câu hỏi theo độ khó, chủ đề | 2 | Lê Minh Trọng | Lưu môn, chủ đề, độ khó 1-3 và usage_type PRACTICE/EXAM. TEACHER soạn DRAFT và gửi UNDER_REVIEW; chỉ ADMIN duyệt APPROVED hoặc từ chối về DRAFT kèm review_note, được cưỡng chế bởi trigger. Chỉ bốc câu APPROVED đúng mục đích; hỗ trợ danh mục môn. | |
=======
| 4 | Đăng nhập và quản lý phiên | 2 | Võ Huy Hoàng | Xác thực, cấp token ngẫu nhiên 32 ký tự hex, hỗ trợ đăng xuất và thu hồi phiên. Giữ phiên mất mạng tối đa 300 giây (tối đa 3 lần/ca thi), đóng băng đồng hồ thi khi mất kết nối và chạy tiếp khi khôi phục qua REQ_RECONNECT; ghi snapshot định kỳ khoảng 10 giây để hỗ trợ phục hồi sau khởi động lại. Khóa tài khoản sau 5 lần sai và xử lý yêu cầu đổi mật khẩu tạm lần đầu. | |
| 5 | Kiểm soát quyền truy cập | 1 | Võ Huy Hoàng | Kiểm tra token, trạng thái phiên và tính hợp lệ của yêu cầu trước khi xử lý nghiệp vụ; cho phép các lệnh xác thực/khôi phục theo trạng thái phù hợp. Từ chối truy cập trái phép bằng RES_ERROR, gồm PERMISSION_DENIED hoặc INVALID_STATE, và phối hợp ghi log. | |
| 6 | Tham gia chế độ luyện tập | 1 | Võ Huy Hoàng | Cho phép STUDENT và TEACHER chọn môn, độ khó hoặc ngẫu nhiên, số câu và thời gian; chỉ bốc câu APPROVED loại PRACTICE, sinh đề, chấm điểm thang 10, trả số câu đúng và giải thích theo luồng luyện tập. Lưu exam_results với mode PRACTICE, room_id NULL; chi tiết opcode nộp bài và thời điểm gửi giải thích cần chốt theo mục 13. | |
| 7 | Tạo phòng thi | 2 | Nguyễn Nhật Minh | Chỉ TEACHER tạo phòng với tên, môn, số câu, thời gian và cơ cấu dễ/trung bình/khó. Kiểm tra tổng cơ cấu và số câu APPROVED loại EXAM đủ dùng; lưu exam_rooms ở trạng thái WAITING, gán giảng viên tạo phòng làm chủ phòng và chỉ định danh sách thí sinh cho phòng (REQ_LIST_STUDENTS, REQ_ASSIGN_STUDENTS). | |
| 8 | Xem danh sách phòng thi | 1 | Nguyễn Nhật Minh | Hiển thị danh sách phòng lọc theo vai trò (STUDENT chỉ thấy phòng được chỉ định, TEACHER chỉ thấy phòng mình tạo, ADMIN thấy tất cả), cùng thông tin cấu hình, giảng viên tạo phòng, số người tham gia và trạng thái WAITING/RUNNING/FINISHED/CANCELLED. | |
| 9 | Tham gia vào phòng thi | 2 | Nguyễn Nhật Minh | Chỉ STUDENT được chỉ định mới được tham gia phòng WAITING; kiểm tra phiên, trạng thái và tư cách thành viên, cập nhật room_participants (ASSIGNED sang JOINED) và danh sách phòng chờ. Không cho phép tham gia mới khi phòng đã bắt đầu hoặc kết thúc. | |
| 10 | Bắt đầu bài thi | 1 | Nguyễn Nhật Minh | Chỉ giảng viên sở hữu phòng được bắt đầu; cập nhật WAITING sang RUNNING có điều kiện. Bốc câu APPROVED loại EXAM đúng cơ cấu, xáo thứ tự câu và phương án riêng từng thí sinh đã vào sảnh, phát bằng TCP unicast; kiểm tra ACK_EXAM_RCV trước khi kích hoạt thời gian thí sinh theo đặc tả. | |
| 11 | Thay đổi phương án trả lời trước đó | 1 | Nguyễn Nhật Minh | Xử lý REQ_UPDATE_ANS cho thí sinh thuộc phòng, còn thời gian và chưa nộp; cập nhật lựa chọn mới nhất trong Session Cache. Giữ nhất quán ánh xạ câu/phương án cá nhân và phối hợp snapshot để phục hồi bài thi. | |
| 12 | Nộp bài và chấm điểm | 2 | Nguyễn Nhật Minh | Server tự chấm khi thí sinh nộp sớm, hết giờ hoặc quá ân hạn/số lần mất kết nối, tính số đúng/tổng câu × 10 theo đề cá nhân. Ghi exam_results chống trùng bằng unique index theo phòng/người dùng; trả kết quả qua TCP theo quyền. Chuyển phòng FINISHED khi mọi người đã nộp hoặc bị tự nộp; triển khai xử lý đóng/hủy phòng cưỡng chế cho ADMIN. | |
| 13 | Xem kết quả thi của các phòng thi | 1 | Lê Minh Trọng | Hiển thị điểm, số câu đúng/tổng câu và thời gian làm bài theo phạm vi: ADMIN xem mọi phòng, TEACHER xem phòng mình tạo, STUDENT chỉ xem kết quả cá nhân sau khi phòng kết thúc. Server lọc dữ liệu trước khi gửi, không phát bảng điểm chung cho mọi thí sinh. | |
| 14 | Ghi log hoạt động | 1 | Lê Minh Trọng | Ghi kết nối, xác thực, thao tác phòng/thi, lỗi và vi phạm quyền ra console, logs/server_activity.log và bảng activity_logs qua hàng đợi DB. Ghi đầy đủ người thực hiện, đối tượng, hành động, kết quả cho thao tác ADMIN; cung cấp dữ liệu nhật ký và thống kê giám sát theo quyền. | |
| 15 | Phân loại câu hỏi theo độ khó, chủ đề | 2 | Lê Minh Trọng | Lưu questions theo môn, chủ đề, độ khó 1-3 và mục đích sử dụng (PRACTICE/EXAM); hỗ trợ bốc đề đúng cơ cấu. Triển khai quy trình DRAFT/UNDER_REVIEW/APPROVED: giảng viên soạn và gửi duyệt, ADMIN duyệt (hoặc từ chối kèm ghi chú trả về DRAFT), cưỡng chế bằng trigger CSDL. Phối hợp quản lý danh mục subjects theo quyền ADMIN. | |
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
| Xem ngân hàng câu hỏi | Tất cả câu, mọi trạng thái | Câu mình tạo và câu APPROVED | Không |
| Thêm/sửa câu DRAFT, chọn PRACTICE/EXAM | Không | Có | Không |
| Gửi câu DRAFT đi duyệt | Không | Chỉ câu mình tạo | Không |
| Phê duyệt/từ chối câu UNDER_REVIEW | Có, duy nhất | Không | Không |
| Tạo phòng và chỉ định thí sinh | Không | Chỉ phòng mình tạo | Không |
| Bắt đầu ca thi | Không | Chỉ phòng mình tạo | Không |
| Xem danh sách phòng | Tất cả | Phòng mình tạo | Phòng được chỉ định |
| Vào sảnh và làm bài thi chính thức | Xem trạng thái | Giám sát phòng mình | Chỉ phòng được chỉ định, vào sảnh khi WAITING |
| Luyện tập (chỉ câu PRACTICE) | Không | Có | Có |
=======
| Xem ngân hàng câu hỏi | Tất cả câu hỏi, mọi trạng thái (chỉ đọc) | Câu do mình tạo (mọi trạng thái) và câu APPROVED | Không |
| Thêm và sửa câu hỏi (DRAFT), chọn loại PRACTICE hoặc EXAM | Không | Có | Không |
| Gửi câu hỏi đi duyệt (DRAFT → UNDER_REVIEW) | Không | Có (câu của mình) | Không |
| Phê duyệt câu hỏi (APPROVED, hoặc từ chối kèm ghi chú) | Có (duy nhất) | Không | Không |
| Tạo phòng thi và chỉ định thí sinh | Không | Có | Không |
| Bắt đầu ca thi | Không | Chỉ phòng mình tạo | Không |
| Xem danh sách phòng thi | Tất cả phòng | Chỉ phòng do mình tạo | Chỉ phòng được chỉ định cho mình |
| Vào sảnh, làm bài thi chính thức | Xem trạng thái | Giám sát phòng mình | Có (phòng được chỉ định, trạng thái WAITING) |
| Luyện tập tự do (chỉ câu PRACTICE) | Không | Có | Có |
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
| Xem kết quả phòng | Tất cả phòng | Phòng mình tạo | Chỉ kết quả cá nhân, sau khi phòng kết thúc |
| Lịch sử và đồ thị | Toàn hệ thống | Phổ điểm theo phòng | Tiến độ cá nhân |

Server kiểm tra **hai lớp**: quyền theo opcode, sau đó kiểm tra sở hữu phòng hoặc tư cách thành viên trong handler. Giao diện chỉ hiển thị chức năng theo vai trò, không thay thế kiểm tra phía server. Lệnh trái quyền trả `RES_ERROR(PERMISSION_DENIED)` và được ghi log; opcode lạ bị từ chối mặc định.

ADMIN không được tự khóa, tự hạ quyền, hoặc khóa/hạ quyền ADMIN cuối cùng. Mọi thao tác quản trị phải ghi nhận người thực hiện, hành động, đối tượng và kết quả.

## 4. Chức năng và luồng nghiệp vụ

### 4.1. Thi chính thức

<<<<<<< HEAD
1. **Tạo phòng và chỉ định:** giảng viên cấu hình tên, môn, số câu, thời gian và cơ cấu độ khó; ngân hàng phải đủ câu `APPROVED` loại `EXAM`. Giảng viên tìm STUDENT đang ACTIVE và thêm/gỡ danh sách phòng của mình; server lưu `assigned_by`, `assigned_at`, `join_status = ASSIGNED`.
2. **Tham gia:** STUDENT chỉ thấy phòng được chỉ định; TEACHER chỉ thấy phòng mình tạo; ADMIN thấy tất cả. Sinh viên được chỉ định vào phòng `WAITING` thì server cập nhật `join_status = JOINED` và `joined_at`. Sinh viên ngoài danh sách bị từ chối dù biết ID phòng.
3. **Bắt đầu:** chủ phòng chuyển `WAITING` sang `RUNNING` bằng cập nhật có điều kiện, bốc câu `APPROVED` loại `EXAM`, xáo câu và phương án riêng cho từng thí sinh đã vào sảnh.
4. **Phát đề:** server gửi `NOTIFY_START_EXAM` qua từng kết nối TCP. Client kiểm tra checksum, tổng số câu và chỉ số câu; nhận đủ thì gửi `ACK_EXAM_RCV`. Theo mục 2.3 của đặc tả, bộ đếm giờ của thí sinh chỉ được kích hoạt sau ACK hợp lệ.
5. **Làm bài:** `REQ_UPDATE_ANS` cập nhật Session Cache. Server giữ đồng hồ riêng; khi mất mạng, đồng hồ cá nhân đóng băng và tiếp tục từ `remaining_sec` khi nối lại. Vượt 300 giây ân hạn hoặc quá 3 lần mất kết nối thì tự nộp và ghi `AUTO_SUBMIT`.
6. **Nộp/chấm:** sinh viên nộp sớm bằng `REQ_SUBMIT_EXAM`, hoặc server tự thu bài khi hết giờ và gửi `NOTIFY_TIME_OUT`. Điểm theo thang 10: `số câu đúng / tổng số câu × 10`.
7. **Lưu và kết thúc:** kết quả lưu vào `exam_results`, tránh ghi trùng theo phòng/thí sinh. Phòng chỉ chuyển `FINISHED` khi mọi phiên đã nộp hoặc bị tự nộp; kiểm tra hết giờ bỏ qua phiên đang đóng băng. Quyền xem kết quả tuân theo mục 3.
=======
1. **Tạo phòng và chỉ định thí sinh:** giảng viên cấu hình tên phòng, môn học, số câu, thời gian và số câu dễ/trung bình/khó. Tổng ba mức phải bằng số câu; ngân hàng phải đủ câu `APPROVED` loại `EXAM` theo cấu hình. Giảng viên chọn danh sách thí sinh (`REQ_LIST_STUDENTS`, `REQ_ASSIGN_STUDENTS`); server ghi `room_participants` với `join_status = 'ASSIGNED'`.
2. **Tham gia:** sinh viên chỉ thấy các phòng được chỉ định cho mình; nhấn tham gia phòng `WAITING` để vào sảnh (`join_status = 'JOINED'`). Server từ chối `REQ_JOIN_ROOM` nếu thí sinh không nằm trong danh sách phòng.
3. **Bắt đầu:** chủ phòng gửi yêu cầu; server chuyển `WAITING` sang `RUNNING` bằng cập nhật có điều kiện, bốc câu hỏi `APPROVED` loại `EXAM` và xáo trộn thứ tự câu cùng phương án A/B/C/D riêng cho từng thí sinh đã vào sảnh.
4. **Phát đề:** server gửi `NOTIFY_START_EXAM` qua từng kết nối TCP. Client kiểm tra checksum, tổng số câu và chỉ số câu; nhận đủ thì gửi `ACK_EXAM_RCV`. Theo mục 2.3 của đặc tả, bộ đếm giờ của thí sinh chỉ được kích hoạt sau ACK hợp lệ.
5. **Làm bài:** mỗi lần đổi lựa chọn, client gửi `REQ_UPDATE_ANS`; server cập nhật Session Cache trong RAM. Đồng hồ đếm ngược do server giữ; khi thí sinh mất kết nối, đồng hồ của riêng thí sinh đó **đóng băng** và chạy tiếp từ số giây còn lại sau khi kết nối lại (tối đa 3 lần mất kết nối và 300 giây ân hạn mỗi lần).
6. **Nộp/chấm:** sinh viên nộp sớm bằng `REQ_SUBMIT_EXAM`, hoặc server tự thu bài khi hết giờ (`NOTIFY_TIME_OUT`) hoặc khi quá ân hạn/số lần mất kết nối (`AUTO_SUBMIT`). Điểm theo thang 10: `số câu đúng / tổng số câu × 10`.
7. **Lưu và kết thúc:** kết quả lưu vào `exam_results`, tránh ghi trùng bằng ràng buộc duy nhất theo phòng và thí sinh. Phòng chuyển `FINISHED` khi mọi thí sinh đã nộp hoặc bị tự nộp; quyền xem kết quả tuân theo mục 3.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e

Trạng thái phòng:

```text
WAITING -> RUNNING -> FINISHED
    |          |
    +----------+----> CANCELLED (can thiệp quản trị)
```

Đề thi chính thức không gửi đáp án đúng cho thí sinh trong lúc làm bài. ADMIN có thể can thiệp đóng/hủy phòng khi có sự cố; đây không phải quyền kết thúc sớm thông thường của mọi chủ phòng.

### 4.2. Luyện tập

- Chọn môn, độ khó hoặc ngẫu nhiên, số câu (10, 20, 30) và thời gian.
<<<<<<< HEAD
- Chỉ bốc câu `APPROVED` có `usage_type = 'PRACTICE'`; câu `EXAM` không xuất hiện trong luyện tập.
- Gửi `REQ_PRACTICE`, làm bài, nhận điểm, số câu đúng và giải thích từng câu sau khi nộp theo luồng nghiệp vụ ở mục 6.2 của PDF.
=======
- Gửi `REQ_PRACTICE`; server chỉ bốc câu `APPROVED` loại `PRACTICE` (câu `EXAM` không bao giờ xuất hiện ở chế độ luyện tập), chấm điểm, trả số câu đúng và giải thích từng câu sau khi nộp theo luồng nghiệp vụ ở mục 6.2 của đặc tả.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
- Kết quả lưu trong `exam_results` với `mode = 'PRACTICE'`, `room_id = NULL`, phục vụ lịch sử và đồ thị tiến độ.
- STUDENT và TEACHER được luyện tập theo ma trận RBAC.

### 4.3. Ngân hàng câu hỏi và kiểm duyệt

<<<<<<< HEAD
Mỗi câu hỏi có môn, chủ đề, độ khó **1: Dễ, 2: Trung bình, 3: Khó**, `usage_type` **PRACTICE hoặc EXAM**, nội dung, bốn phương án, đáp án, giải thích, người tạo/duyệt và `review_note`.

```text
TEACHER: DRAFT --Gửi duyệt--> UNDER_REVIEW
ADMIN:                       UNDER_REVIEW --Phê duyệt--> APPROVED
                             UNDER_REVIEW --Từ chối + ghi chú--> DRAFT
```

Giảng viên không được duyệt bất kỳ câu hỏi nào. Chỉ ADMIN xử lý câu `UNDER_REVIEW`; từ chối trả về `DRAFT` kèm ghi chú, không tạo trạng thái lưu trữ `REJECTED`. Trigger CSDL từ chối bản ghi `APPROVED` có người duyệt không phải ADMIN.

Chỉ câu `APPROVED` được dùng, đúng mục đích: thi dùng `EXAM`, luyện tập dùng `PRACTICE`. Muốn dùng ở cả hai chế độ thì soạn hai câu riêng. ADMIN xem mọi câu; TEACHER xem câu mình tạo ở mọi trạng thái và câu đã duyệt.
=======
Mỗi câu hỏi có môn học, chủ đề, độ khó **1: Dễ, 2: Trung bình, 3: Khó**, mục đích sử dụng (`PRACTICE` hoặc `EXAM`), nội dung, bốn phương án, đáp án đúng, giải thích, ghi chú duyệt (`review_note`), người tạo và người duyệt.

```text
DRAFT --(TEACHER gửi duyệt)--> UNDER_REVIEW --(ADMIN phê duyệt)--> APPROVED
  ^                                  |
  +-----(ADMIN từ chối + ghi chú)----+
```

Chỉ câu `APPROVED` mới được sử dụng: phòng thi chỉ bốc câu `EXAM`, chế độ luyện tập chỉ bốc câu `PRACTICE`. Giảng viên soạn và gửi duyệt, **ADMIN là vai trò duy nhất được duyệt câu hỏi**; trigger `trg_question_approver` trong CSDL từ chối mọi bản ghi `APPROVED` có người duyệt không phải `ADMIN`.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e

### 4.4. Lịch sử và đồ thị

- Sinh viên xem lịch sử và biểu đồ đường thể hiện điểm theo thời gian.
- Giảng viên xem phổ điểm của phòng mình; ADMIN xem thống kê theo quyền.
- Biểu đồ cột chia phổ điểm thành các khoảng 0-2, 2-4, 4-6, 6-8, 8-10.
- Đồ thị dùng `GtkDrawingArea` và Cairo, có trục, nhãn giá trị và chú giải.

### 4.5. Quản trị hệ thống

- Danh sách người dùng có lọc vai trò, trạng thái, từ khóa và phân trang.
- Tạo tài khoản giảng viên, khóa/mở khóa, thay đổi vai trò, đặt lại mật khẩu tạm.
<<<<<<< HEAD
- Duyệt hoặc từ chối câu `UNDER_REVIEW` kèm ghi chú; ADMIN không soạn câu hỏi, không tạo/bắt đầu phòng và không làm bài.
=======
- Kiểm duyệt ngân hàng câu hỏi: xem hàng đợi câu `UNDER_REVIEW`, phê duyệt (`APPROVED`) hoặc từ chối kèm ghi chú (trả về `DRAFT`).
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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

Client dùng một Network Worker Thread cho kết nối và nhận dữ liệu. Luồng mạng không gọi GTK trực tiếp; mọi cập nhật giao diện chuyển qua `g_idle_add()` để chạy trên GTK Main Loop.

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
<<<<<<< HEAD
| `0x12` / `0x13` | `REQ_LIST_ROOMS` / `RES_LIST_ROOMS` | Lọc theo session: phòng được chỉ định/phòng mình tạo/tất cả |
| `0x14` / `0x15` | `REQ_JOIN_ROOM` / `RES_JOIN_ROOM` | Sinh viên đã được chỉ định vào phòng WAITING |
| `0x16` | `REQ_START_ROOM` | Chủ phòng bắt đầu ca thi |
| `0x17` | `NOTIFY_START_EXAM` | Server phát đề và thông tin ca thi |
| `0x18` | `ACK_EXAM_RCV` | Xác nhận đã nhận đủ đề hợp lệ |
| `0x19` / `0x1A` | `REQ_ASSIGN_STUDENTS` / `RES_ASSIGN_STUDENTS` | TEACHER thêm/gỡ danh sách thí sinh trong phòng mình tạo |
| `0x1B` / `0x1C` | `REQ_LIST_STUDENTS` / `RES_LIST_STUDENTS` | TEACHER tìm STUDENT đang ACTIVE; chỉ trả username và họ tên, có phân trang |
| `0x20` / `0x21` | `REQ_UPDATE_ANS` / `RES_UPDATE_ANS` | Cập nhật lựa chọn theo chỉ số câu |
| `0x22` / `0x23` | `REQ_SUBMIT_EXAM` / `RES_SUBMIT_EXAM` | Nộp bài; trả điểm, số đúng, tổng câu, thời gian |
| `0x24` | `NOTIFY_TIME_OUT` | Hết giờ, server tự thu bài |
| `0x30` / `0x31` | `REQ_PRACTICE` / `RES_PRACTICE` | Luyện tập, chỉ câu APPROVED loại PRACTICE |
| `0x40` / `0x41` | `REQ_VIEW_RESULTS` / `RES_VIEW_RESULTS` | Xem kết quả theo phạm vi vai trò và sở hữu |
| `0x42` / `0x43` | `REQ_VIEW_HISTORY` / `RES_VIEW_HISTORY` | Lịch sử bài làm |
| `0x50` | `REQ_ADD_QUESTION` | TEACHER thêm câu DRAFT, gồm usage_type PRACTICE/EXAM |
| `0x51` | `REQ_REVIEW_QUES` | Chỉ ADMIN duyệt/từ chối câu UNDER_REVIEW kèm ghi chú |
| `0x52` / `0x53` | `REQ_LIST_QUESTIONS` / `RES_LIST_QUESTIONS` | Lọc môn/chủ đề/độ khó/usage_type/status, áp dụng phạm vi ADMIN/TEACHER |
| `0x54` | `REQ_SUBMIT_REVIEW` | TEACHER gửi câu DRAFT của mình sang UNDER_REVIEW |
=======
| `0x12` / `0x13` | `REQ_LIST_ROOMS` / `RES_LIST_ROOMS` | Danh sách phòng (server lọc theo vai trò) |
| `0x14` / `0x15` | `REQ_JOIN_ROOM` / `RES_JOIN_ROOM` | Sinh viên tham gia phòng được chỉ định khi WAITING |
| `0x16` | `REQ_START_ROOM` | Chủ phòng bắt đầu ca thi |
| `0x17` | `NOTIFY_START_EXAM` | Server phát đề và thông tin ca thi |
| `0x18` | `ACK_EXAM_RCV` | Xác nhận đã nhận đủ đề hợp lệ |
| `0x19` / `0x1A` | `REQ_ASSIGN_STUDENTS` / `RES_ASSIGN_STUDENTS` | Giảng viên chỉ định/gỡ danh sách thí sinh cho phòng mình tạo |
| `0x1B` / `0x1C` | `REQ_LIST_STUDENTS` / `RES_LIST_STUDENTS` | Giảng viên tìm kiếm danh sách STUDENT đang ACTIVE để chỉ định |
| `0x20` / `0x21` | `REQ_UPDATE_ANS` / `RES_UPDATE_ANS` | Cập nhật lựa chọn theo chỉ số câu |
| `0x22` / `0x23` | `REQ_SUBMIT_EXAM` / `RES_SUBMIT_EXAM` | Nộp bài; trả điểm, số đúng, tổng câu, thời gian |
| `0x24` | `NOTIFY_TIME_OUT` | Hết giờ, server tự thu bài |
| `0x30` / `0x31` | `REQ_PRACTICE` / `RES_PRACTICE` | Luyện tập theo môn, độ khó, số câu, thời gian (chỉ câu APPROVED loại PRACTICE) |
| `0x40` / `0x41` | `REQ_VIEW_RESULTS` / `RES_VIEW_RESULTS` | Xem kết quả theo phạm vi vai trò và sở hữu |
| `0x42` / `0x43` | `REQ_VIEW_HISTORY` / `RES_VIEW_HISTORY` | Lịch sử bài làm |
| `0x50` | `REQ_ADD_QUESTION` | Giảng viên thêm câu DRAFT (có `usage_type` PRACTICE/EXAM) |
| `0x51` | `REQ_REVIEW_QUES` | ADMIN phê duyệt (`APPROVED`) hoặc từ chối kèm ghi chú (trả về `DRAFT`) câu `UNDER_REVIEW` |
| `0x52` / `0x53` | `REQ_LIST_QUESTIONS` / `RES_LIST_QUESTIONS` | Giảng viên/ADMIN xem danh sách câu hỏi có bộ lọc |
| `0x54` | `REQ_SUBMIT_REVIEW` | Giảng viên gửi câu hỏi của mình đi duyệt (`DRAFT` → `UNDER_REVIEW`) |
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
| `subjects` | Mã môn `code` là khóa chính, tên môn |
<<<<<<< HEAD
| `questions` | Môn, chủ đề, độ khó, usage_type PRACTICE/EXAM, A-D, đáp án/giải thích, trạng thái, review_note; trigger bắt buộc người duyệt APPROVED là ADMIN |
| `exam_rooms` | Mã phòng duy nhất, môn, số câu, thời gian, cơ cấu độ khó, trạng thái, người tạo/đóng; tổng cơ cấu bằng số câu |
| `room_participants` | Khóa `(room_id, user_id)`; assigned_by, assigned_at, join_status ASSIGNED/JOINED, joined_at có thể NULL |
| `exam_results` | Điểm, số đúng/tổng câu, thời gian, chi tiết đáp án JSONB, thời điểm nộp, mode EXAM/PRACTICE |
| `exam_session_snapshots` | Token, người dùng/phòng, câu/đáp án/option_order JSONB, remaining_sec, paused, disconnect_count, disconnected_at và updated_at |
=======
| `questions` | Môn, chủ đề, độ khó 1-3, `usage_type` (`PRACTICE`/`EXAM`), nội dung, A-D, đáp án, giải thích, `review_note`, trạng thái, người tạo/duyệt; trigger `trg_question_approver` bắt buộc người duyệt là `ADMIN` |
| `exam_rooms` | Mã phòng duy nhất, môn, số câu, thời gian, cơ cấu độ khó, trạng thái, người tạo/đóng; tổng cơ cấu bằng số câu |
| `room_participants` | Khóa chính ghép `(room_id, user_id)`, người chỉ định (`assigned_by`), thời điểm chỉ định/vào phòng và `join_status` (`ASSIGNED`/`JOINED`) |
| `exam_results` | Điểm, số đúng/tổng câu, thời gian, chi tiết đáp án JSONB, thời điểm nộp, mode EXAM/PRACTICE |
| `exam_session_snapshots` | Token là khóa chính, người dùng, phòng, danh sách câu, đáp án JSONB, `remaining_sec`, `paused`, `disconnect_count` và thời điểm cập nhật |
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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
<<<<<<< HEAD
2. RAM giữ token, vai trò, phòng, đề/đáp án cá nhân, `exam_end_at`, `remaining_sec`, `paused`, `disconnect_count` và thời điểm mất kết nối.
3. Mất mạng khi đang thi: tính `remaining_sec = max(0, exam_end_at - now)`, đặt `paused = 1`, socket `-1`, tăng số lần mất kết nối và bắt đầu ân hạn **300 giây**. Đồng hồ cá nhân dừng; thời gian offline không bị trừ.
4. `REQ_RECONNECT` hợp lệ trong giới hạn gắn socket mới, đặt `exam_end_at = now + remaining_sec`, `paused = 0`, trả đề, đáp án đã chọn và số giây như lúc đóng băng.
5. Tối đa **3 lần** mất mạng trong ca thi. Lần thứ tư hoặc hết ân hạn thì tự nộp với đáp án đã lưu và ghi `AUTO_SUBMIT`; ghi log các lần mất/nối lại kèm IP, thời lượng. Phòng chỉ FINISHED khi mọi phiên đã nộp/tự nộp.
6. Khoảng **10 giây**, ghi snapshot phiên thay đổi theo lô, gồm `remaining_sec`, `paused`, `disconnect_count`. Server khởi động lại nạp phiên còn hạn ở trạng thái đóng băng, chờ reconnect; cần giữ mốc ân hạn, không tự cấp lại thời gian không giới hạn.

Bộ khung đã có helper đóng băng/tiếp tục và kiểm tra giới hạn với kiểm thử thời gian. Registry phiên, handler reconnect, tự nộp thực tế và đọc/ghi snapshot vẫn cần được nối vào luồng mạng/DB.
=======
2. RAM giữ token, người dùng, vai trò, phòng, đề cá nhân, đáp án, `remaining_sec`, cờ đóng băng `paused`, `disconnect_count`, `exam_end_time` và thời điểm hoạt động.
3. Khi mất kết nối, server không hủy phiên mà **đóng băng đồng hồ thi** của riêng thí sinh (`remaining_sec = exam_end_time - now`, `paused = 1`, `socket_fd = -1`, tăng `disconnect_count`), giữ phiên với thời gian ân hạn **300 giây**; thời gian mất kết nối không bị trừ.
4. Client gửi `REQ_RECONNECT` kèm token và phòng; server gắn socket mới, cho đồng hồ chạy tiếp (`exam_end_time = now + remaining_sec`, `paused = 0`) và trả đề, đáp án đã chọn cùng `remaining_sec`. Mỗi ca thi cho phép tối đa **3 lần** mất kết nối; vượt ân hạn 300 giây hoặc vượt số lần sẽ tự nộp bài (`AUTO_SUBMIT`).
5. Khoảng **10 giây**, các phiên có thay đổi được ghi snapshot theo lô vào `exam_session_snapshots`. Sau khi server khởi động lại, phiên còn hạn được nạp ở trạng thái đóng băng chờ `REQ_RECONNECT`.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e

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

> Có thể build và chạy chế độ kiểm tra kết nối ngay. Kết nối Supabase cần tự tạo project và điền cấu hình thật; không có thông tin truy cập mặc định. Lệnh CLI tạo ADMIN đã có, nhưng ứng dụng chưa có luồng đăng nhập/đổi mật khẩu hoặc nghiệp vụ thi. Hướng dẫn chi tiết cho Windows/WSL ở [docs/development.md](docs/development.md).

### 10.1. Cài thư viện trên Ubuntu 22.04

```bash
sudo apt update
sudo apt install build-essential pkg-config libgtk-3-dev libpq-dev libssl-dev postgresql-client python3 xvfb xauth
```

Server liên kết `libpq`, OpenSSL, pthread và libm; client liên kết GTK3, pthread và libm. Cờ biên dịch gồm `-Wall -Wextra -Wpedantic -std=c11 -O2 -D_POSIX_C_SOURCE=200809L -Icommon`. Dùng `make doctor` để kiểm tra dependency; `bash scripts/check.sh` để build với `-Werror` và chạy các kiểm thử hiện có. Trên Windows, thực hiện trong Ubuntu WSL thay vì gcc native Windows.

### 10.2. Khởi tạo Supabase và cấu hình server

1. Tạo project Supabase.
<<<<<<< HEAD
2. Trong SQL Editor của project trống, chạy `db/schema.sql` một lần, sau đó `db/seed.sql`. Seed chỉ thêm môn, không tạo tài khoản/mật khẩu mặc định. Fixture tùy chọn cần một TEACHER và một ADMIN, tạo 60 câu chia EXAM/PRACTICE. Nếu đã có schema cũ, xem hướng dẫn migration tại `docs/development.md`, không chạy đè schema khởi tạo.
=======
2. Trong SQL Editor của project trống, chạy `db/schema.sql` một lần, sau đó `db/seed.sql`. Seed chỉ thêm môn, không tạo tài khoản/mật khẩu mặc định. Fixture câu hỏi tùy chọn và điều kiện tài khoản TEACHER + ADMIN được mô tả trong `docs/development.md`.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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

<<<<<<< HEAD
Theo luồng mục tiêu sau khi triển khai: ADMIN tạo giảng viên; sinh viên tự đăng ký STUDENT. TEACHER soạn câu PRACTICE/EXAM và gửi duyệt, ADMIN duyệt; giảng viên tạo phòng rồi chỉ định thí sinh. Tài khoản mật khẩu tạm phải đổi lần đầu. Hiện chỉ có màn hình thử kết nối; server mặc định bind `127.0.0.1`, đặt `SERVER_HOST=0.0.0.0` khi chủ động chạy LAN.
=======
Theo luồng mục tiêu sau khi triển khai nghiệp vụ: đăng nhập ADMIN để tạo giảng viên và duyệt câu hỏi; sinh viên tự đăng ký tài khoản STUDENT. Tài khoản có mật khẩu tạm phải đổi mật khẩu lần đầu. Hiện chỉ có màn hình thử kết nối; server mặc định bind `127.0.0.1`, đặt `SERVER_HOST=0.0.0.0` khi chủ động chạy LAN.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e

## 11. Kế hoạch kiểm thử

`make test` hiện chạy kiểm thử core (wire format/checksum, SHA-256, parser, helper RBAC), TCP (phân mảnh/dính gói, payload tối đa, gói lỗi, 30 client và lỗi DB) và GTK smoke qua Xvfb. Không cần Supabase thật. Các ca dưới đây là tiêu chí nghiệm thu toàn hệ thống; những luồng nghiệp vụ chưa được triển khai chưa thể coi là đã vượt qua kiểm thử.

| Nhóm | Kịch bản | Kết quả mong đợi |
|---|---|---|
| Framing | Chia nhỏ header/payload qua nhiều lần gửi; ghép nhiều khung trong một lần gửi | Tái lập đúng từng khung, không thiếu hoặc xử lý lặp |
| Kiểm tra gói | Magic/version sai, payload quá 65.536 byte, checksum sai | Từ chối gói theo giao thức; trường hợp header không hợp lệ đóng kết nối, server không sập |
| Phát đề | Đề 50 câu bị chia nhiều TCP segment; thiếu chỉ số câu hoặc sai checksum | Client phát hiện thiếu/hỏng, yêu cầu gửi lại; chỉ ACK khi đủ đề hợp lệ |
| LAN nhiều client | 5-10 máy trạm đồng thời hoạt động | Giao diện phản hồi, không lẫn dữ liệu hoặc trạng thái |
<<<<<<< HEAD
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
=======
| RBAC | STUDENT gửi opcode tạo phòng/quản trị; TEACHER gửi `REQ_REVIEW_QUES` | `PERMISSION_DENIED` và có log |
| Sở hữu | Giảng viên thao tác/xem phòng người khác; sinh viên vào phòng không được chỉ định hoặc xem kết quả người khác | Bị từ chối dù có quyền theo nhóm opcode |
| Kiểm duyệt | TEACHER cố duyệt câu hỏi; câu DRAFT/UNDER_REVIEW hoặc sai `usage_type` đưa vào đề | Bị chặn bởi RBAC và trigger `trg_question_approver`; thi chỉ dùng `EXAM`, luyện tập chỉ dùng `PRACTICE` đều ở trạng thái `APPROVED` |
| Cấu hình phòng | Tổng cơ cấu sai hoặc không đủ câu `APPROVED` loại `EXAM` | Từ chối tạo/bắt đầu với thông báo phù hợp |
| Thời gian và nộp bài | Nộp sớm, hết giờ; nộp tay đồng thời tự thu | Chấm đúng thang 10, chỉ một kết quả cho mỗi thí sinh trong phòng |
| Nộp đồng thời | 10 thí sinh nộp cùng lúc | Mỗi người một bản ghi, đúng điểm, không chặn vòng lặp mạng |
| Mất mạng client | Rút mạng 30 giây rồi nối lại; mất mạng quá 300 giây hoặc quá 3 lần | `REQ_RECONNECT` khôi phục bài và đóng băng đồng hồ (chạy tiếp từ `remaining_sec`); quá giới hạn thì tự nộp bài (`AUTO_SUBMIT`) |
| Phiên quá hạn | Reconnect sau TTL hoặc dùng token đã thu hồi | Không khôi phục trái chính sách phiên |
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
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

PDF có một số chỗ chưa thống nhất hoặc chưa mô tả đủ. README giữ nguyên yêu cầu và ghi rõ giới hạn thay vì tự gán thêm mã lệnh:

- **Tạo ADMIN bổ sung:** mục 4.3 ghi không có opcode tạo ADMIN từ xa, trong khi catalog `REQ_ADM_CREATE_USER` có trường role và mục 6.5 cho phép ADMIN tạo ADMIN khác. Cách tạo ADMIN đầu tiên bằng CLI đã rõ; chính sách tạo ADMIN bổ sung cần thống nhất.
- **Opcode còn thiếu:** chưa gán mã cho gửi lại đề/câu, đổi mật khẩu lần đầu, một số thao tác sửa câu hỏi và quản lý môn học. Không tự dùng lại opcode cũ hoặc tự coi chức năng đã có.
- **Payload luyện tập:** catalog mô tả `RES_PRACTICE` chứa đề kèm đáp án/giải thích, còn luồng nghiệp vụ mô tả nhận giải thích sau khi nộp. Cần chốt thời điểm gửi và giao thức nộp bài luyện tập.
<<<<<<< HEAD
- **Thời gian thi:** giờ cá nhân bắt đầu sau ACK và đóng băng khi mất mạng theo bản mới. Còn cần chốt thời hạn ACK muộn/không ACK và cách khởi tạo ân hạn cho snapshot đang hoạt động khi server khởi động lại; không dùng mốc end_time phòng để thu phiên đang đóng băng.
- **Khôi phục đề cá nhân:** schema bộ khung đã bổ sung `option_order` và `disconnected_at` cho snapshot; logic ghi/đọc và khôi phục đề cá nhân còn cần triển khai.
- **Quản lý môn học:** schema bộ khung bổ sung `subjects.is_active` để biểu diễn ẩn môn; handler/giao diện quản lý môn chưa triển khai.
=======
- **Thời gian thi:** đặc tả vừa có mốc thời gian phòng, vừa kích hoạt thời gian từng thí sinh sau ACK. Cần chốt quy tắc xử lý ACK muộn, không ACK và hạn kết thúc chung.
- **Khôi phục đề cá nhân:** bảng `exam_session_snapshots` khớp đúng đặc tả (`question_ids`, `answers`, `remaining_sec`, `paused`, `disconnect_count`); nếu cần giữ nguyên thứ tự phương án A-D đã xáo sau khi server khởi động lại thì lưu kèm trong JSON hoặc bổ sung cột `option_order`.
- **Quản lý môn học:** bảng `subjects` hiện gồm `(code, name)` khớp đặc tả; nếu triển khai tính năng ẩn môn thay vì xóa thì cân nhắc thêm cột `is_active`.
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
- **Chi tiết mã hóa:** header/checksum của bộ khung đã thống nhất big-endian, có vector kiểm thử tại `docs/protocol.md`. Định dạng payload nghiệp vụ, escape ký tự phân cách và cách gắn token vẫn cần chốt; chưa gán thêm opcode nghiệp vụ ngoài đặc tả.

Khi triển khai cần xác nhận việc dùng Supabase phù hợp yêu cầu môn học, vì đề gốc được tài liệu nhắc đến sử dụng file text. Các khuyến nghị vận hành trong PDF là nội dung tham khảo cho nhóm, không phải các thao tác đã được thực hiện trong kho mã này.

## 14. Quy ước làm việc và tài liệu

- Thống nhất `common/protocol.h` trước khi tích hợp; thay đổi opcode, payload hoặc schema phải được cả nhóm cập nhật đồng bộ.
- Mỗi thành viên làm trên nhánh chức năng; tích hợp sau khi biên dịch sạch với `-Wall -Wextra` và vượt qua các ca kiểm thử liên quan.
- Không commit thông tin DB, mật khẩu, token phiên hoặc file `.env` thật.
- Cập nhật trạng thái README khi bổ sung mã nguồn, script SQL và kết quả kiểm thử thực tế.

Tài liệu chính: **Đặc tả thiết kế hệ thống thi trực tuyến phân tán qua mạng LAN, phiên bản 2.0**, gồm kiến trúc và giao thức (chương 1-3), Supabase và bảo mật/phiên (chương 4-5), nghiệp vụ và GTK3 (chương 6-7), triển khai/kiểm thử (chương 8), đối chiếu thang điểm (chương 9).

Tài liệu học tập bổ trợ từ README ban đầu: bài giảng Lập trình mạng IT4062; W. Richard Stevens, *UNIX Network Programming, Volume 1*, ấn bản 3; Michael Donahoo và Kenneth Calvert, *TCP/IP Sockets in C: Practical Guide for Programmers*.
