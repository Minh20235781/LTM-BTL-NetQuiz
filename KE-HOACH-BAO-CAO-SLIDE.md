# NetQuiz · Kế hoạch báo cáo, slide và bảo vệ IT4062

## 1. Kết luận đối chiếu ngày 28/12/2026

**Chưa đủ bằng chứng để xác nhận đáp ứng toàn bộ đặc tả 2.0.** Luồng thi chính qua TCP, phân quyền, chấm điểm và khôi phục phiên đã chạy qua kiểm thử. Hai ca cần kiểm tra lại là đăng nhập sau nhiều lần ngắt kết nối và mở bài luyện tập trên GTK. Phần LAN nhiều máy, Supabase thật và một số tình huống chịu lỗi còn chờ nghiệm thu.

Đối chiếu [đặc tả 2.0](./Đặc%20tả%20hệ%20thống%20thi%20trực%20tuyến%20mạng%20LAN%20%28C%20Socket%20GTK3%20%2B%20Supabase%20%2B%20Admin%29.md) với [README](README.md), [giao thức](docs/protocol.md) và mã nguồn. Demo tự động chạy server C, nhiều client TCP và GTK3 qua Xvfb trên Ubuntu 22.04 WSL2, localhost, PostgreSQL 14.25 tạm qua Unix socket. Biên dịch lại từ bản sao mã nguồn. Kết quả bên dưới chỉ áp dụng cho môi trường này.

| Lệnh đã chạy | Kết quả và bằng chứng |
|---|---|
| `make -j4 test` | Qua core, TCP và GTK. Kiểm tra header, checksum, phân mảnh, dính gói, giới hạn 65.536 byte, gói lỗi, 30 client, từ chối quyền, cô lập lỗi DB, cửa sổ và bố cục rộng/hẹp. |
| `psql -X -v ON_ERROR_STOP=1 -f tests/test_schema.sql` sau schema và seed | Qua kiểm tra ràng buộc, trigger duyệt, RLS, snapshot, trạng thái tham gia và chống trùng. |
| `make test-dashboard-db` | Qua kiểm tra ba vai trò, môn học, câu nháp, duyệt đồng thời, bộ lọc, thông báo, nhật ký, thống kê, lịch sử và tự cập nhật bảng quản trị GTK. |
| `python3 tests/test_exam_db.py` | Qua kịch bản TCP. Đề 3 câu, đúng 1 được 3,33. Nộp lại trả cùng kết quả. Phòng vẫn RUNNING khi còn người làm. Nối lại giữ đề, đáp án và số giây đóng băng. Có thử khởi động lại ở bước chuẩn bị, xử lý vắng mặt, đóng và hủy phòng. |
| `python3 tests/test_auth_db.py` | Một lượt qua toàn bộ, gồm quản trị tài khoản, luyện tập, giải thích và lịch sử. Hai lượt dừng ở dòng 146. Khi tái hiện bằng debugger, yêu cầu đăng nhập ngay sau 280 lượt gửi rồi ngắt nhận `0xFF SERVER_BUSY` ở seq 300. Chưa xác định nguyên nhân. |
| `make test-exam-db` | Hai lượt dừng ở GTK sau khi đã nộp bài thi chính thức. Log ghi PRACTICE FAIL rồi báo `Missing widget: exam-submit`. Kiểm tra phản hồi yêu cầu luyện tập và dữ liệu môn, mức độ, số câu trước khi kết luận lỗi giao diện. |

## 2. Bảng phân công dùng ngay ở đầu buổi

Theo README §2.2–2.3. **Đề xuất đăng ký demo, trình bày và vấn đáp cho mọi dòng**. Nhóm xác nhận từng dòng trước buổi bảo vệ. Nếu chọn chỉ demo và trình bày, ghi rõ ngay trên slide đầu và thông báo bằng lời. Mức tối đa khi đó là 30% điểm của chính tính năng ấy. Người phụ trách trực tiếp thao tác và giải thích. Ba dòng 18 là ba phần của cùng tiêu chí RBAC.

| STT | Tính năng và bằng chứng cần mở | Thành viên | Hình thức đề xuất | Đối chiếu |
|---|---|---|---|---|
| 1 | Truyền dòng, header 16 byte, ghép khung | Võ Huy Hoàng | Demo và vấn đáp | Qua TCP. Cần thử đề 50 câu trên LAN |
| 2 | select, socket non-blocking, hàng đợi DB, self-pipe | Võ Huy Hoàng | Demo và vấn đáp | Qua 30 client. Cần đo khi DB chậm |
| 3 | Đăng ký STUDENT, quản lý tài khoản, khóa và đổi mật khẩu | Võ Huy Hoàng | Demo và vấn đáp | Qua một lượt tích hợp. Cần lặp lại |
| 4 | Đăng nhập, token, giữ phiên, đóng băng, snapshot | Võ Huy Hoàng | Demo và vấn đáp | Qua nối lại và kiểm tra giới hạn ở core. Có SERVER_BUSY khi thử tải |
| 5 | Kiểm tra phiên, từ chối yêu cầu sai quyền hoặc trạng thái | Võ Huy Hoàng | Demo và vấn đáp | Qua kiểm thử quyền và trạng thái |
| 6 | Luyện tập, chấm điểm, giải thích | Võ Huy Hoàng | Demo và vấn đáp | Qua TCP. GTK cần kiểm tra lại |
| 7 | Tạo phòng, cơ cấu độ khó, chỉ định thí sinh | Nguyễn Nhật Minh | Demo và vấn đáp | Qua tích hợp phòng thi |
| 8 | Danh sách phòng theo vai trò | Nguyễn Nhật Minh | Demo và vấn đáp | Qua với hai giảng viên, sinh viên và admin |
| 9 | Vào, rời sảnh, kiểm tra tư cách | Nguyễn Nhật Minh | Demo và vấn đáp | Qua, có khác biệt về thời điểm vào |
| 10 | Bắt đầu, chuẩn bị, phát đề riêng, ACK | Nguyễn Nhật Minh | Demo và vấn đáp | Qua đề 3 câu và ACK sai. Khác mốc tính giờ |
| 11 | Đổi đáp án, ánh xạ phương án cá nhân | Nguyễn Nhật Minh | Demo và vấn đáp | Qua kiểm tra đáp án sau nối lại |
| 12 | Nộp, chấm, kết thúc, đóng hoặc hủy | Nguyễn Nhật Minh | Demo và vấn đáp | Qua nộp lặp và can thiệp. Cần thử tranh chấp hết giờ |
| 13 | Bảng điểm theo phạm vi | Lê Minh Trọng | Demo và vấn đáp | Qua kiểm tra trước và sau FINISHED |
| 14 | Nhật ký, giám sát, thống kê | Lê Minh Trọng | Demo và vấn đáp | Qua đối chiếu console và DB. Kiểm tra thêm file log |
| 15 | Phân loại, danh mục môn, gửi duyệt, duyệt và trả nháp | Lê Minh Trọng | Demo và vấn đáp | Qua dashboard và trigger |
| 16 | Lưu kết quả, lịch sử, phổ điểm, tiến độ | Lê Minh Trọng | Demo và vấn đáp | Qua SQL, lịch sử và bố cục GTK. Cần đối chiếu số liệu biểu đồ |
| 17 | GTK3, điều hướng, phản hồi, cập nhật từ luồng mạng | Lê Minh Trọng | Demo và vấn đáp | Qua smoke và dashboard. Luồng luyện tập còn lỗi kiểm thử |
| 18a | RBAC theo opcode, thu hồi phiên, bảo vệ ADMIN cuối | Võ Huy Hoàng | Demo và vấn đáp | Qua kiểm tra quyền. Cần diễn tập khóa phiên đang mở |
| 18b | RBAC theo chủ phòng, danh sách được chỉ định, can thiệp | Nguyễn Nhật Minh | Demo và vấn đáp | Qua kiểm thử phòng và kết quả |
| 18c | RBAC theo giao diện, ngân hàng câu hỏi, dữ liệu trả về | Lê Minh Trọng | Demo và vấn đáp | Qua kiểm thử dashboard và lọc dữ liệu |

**Chốt cách tính điểm với thầy trước khi in.** Chương 9 của đặc tả cộng thành 31 điểm ở 18 tiêu chí, mục phân loại câu hỏi ghi 3. README ghi mục này 2 điểm, tổng 30 và chia 10 mỗi người. Giữ bảng phân công theo README, để điểm ngoài slide cho đến khi xác nhận. Hỏi thêm việc chấp nhận PostgreSQL/Supabase nếu đề giao ban đầu yêu cầu lưu file text.

## 3. Các khác biệt cần trình bày đúng

| Đặc tả | Hành vi hiện tại và cách trình bày |
|---|---|
| §2.4, §5.3, §6.1 chỉ vào khi WAITING | Cho phép người được chỉ định vào trong 300 giây đầu RUNNING. Có `NOTIFY_EXAM_PREP`, `REQ_EXAM_READY`, tự phát đề khi hết chuẩn bị và ghi 0 điểm cho người vắng. Xin xác nhận quy tắc này. |
| §2.3 bắt đầu đếm giờ sau ACK | Theo docs/protocol.md, giờ cá nhân bắt đầu khi sẵn sàng hoặc hết chuẩn bị. ACK xác nhận đề để cho phép làm bài. Tách thời gian chuẩn bị, thời gian làm bài và ân hạn mất mạng trên sơ đồ. |
| §2.3 yêu cầu gửi lại đề lỗi hoặc câu thiếu | Client kiểm tra cấu trúc, chỉ số, checksum và ACK. Chưa thấy `REQ_RESEND_EXAM` hay `REQ_RETRY_QUESTION` trong danh sách opcode. Ghi là khoảng trống, phân biệt với nối lại cả phiên. |
| §2.4 mô tả luyện tập cho STUDENT, §5.3 cho cả TEACHER | Mã server và GTK cho cả hai vai trò. Trình bày theo ma trận §5.3. Chỉ lấy APPROVED loại PRACTICE, tách EXAM. |
| §7.1 dùng g_idle_add | Đăng nhập dùng g_idle_add. Trong ca thi, worker chuyển sự kiện qua GAsyncQueue, GTK nhận bằng g_timeout_add. Minh họa cả hai đường. |
| §4.3 và §6.5 về tạo ADMIN | Phân biệt bootstrap ADMIN đầu tiên bằng CLI với ADMIN đã xác thực tạo tài khoản khác. Kiểm tra kịch bản trên DB demo riêng. |

## 4. Kế hoạch viết báo cáo

**Mục tiêu 70 trang A4**, tính cả phần đầu, tài liệu tham khảo và phụ lục. Dành 24 trang cho phân tích yêu cầu và mô hình hóa nghiệp vụ. Bố cục dưới đây là đề xuất theo hướng báo cáo phân tích, thiết kế và triển khai hệ thống của ITSS. Kho mã chưa có mẫu báo cáo ITSS của lớp để đối chiếu. Khi có mẫu, nhóm căn lại thứ tự chương, định dạng và cách tính trang theo mẫu đó.

### 4.1. Mục lục và phân bổ trang

| Trang dự kiến | Số trang | Phần | Nội dung và người phụ trách |
|---|---:|---|---|
| 1–5 | 5 | Phần đầu | Bìa, tóm tắt, phân công, mục lục, danh mục hình, bảng và chữ viết tắt. Trọng tổng hợp |
| 6–9 | 4 | Chương 1. Giới thiệu | Bài toán thi qua LAN, phạm vi, đối tượng sử dụng, mục tiêu và tiêu chí nghiệm thu. Cả nhóm |
| 10–17 | 8 | Chương 2. Phân tích yêu cầu | Ba tác nhân, quy tắc nghiệp vụ, yêu cầu chức năng và phi chức năng, ma trận quyền, 4 sơ đồ use case. Mỗi người viết phần mình phụ trách |
| 18–33 | 16 | Chương 3. Đặc tả và mô hình hóa nghiệp vụ | 8 trang đặc tả use case trọng tâm, 6 trang sơ đồ hoạt động, 2 trang sơ đồ trạng thái. Hoàng, Minh, Trọng chia theo §4.2–4.3 |
| 34–43 | 10 | Chương 4. Thiết kế hệ thống | 2 trang kiến trúc và triển khai, 2 trang giao thức TCP, 3 trang sơ đồ tuần tự, 3 trang ERD và từ điển dữ liệu. Hoàng phụ trách mạng, Minh phụ trách luồng thi, Trọng phụ trách dữ liệu |
| 44–57 | 14 | Chương 5. Cài đặt | Hoàng 5 trang về socket, phiên, tài khoản và luyện tập. Minh 5 trang về phòng, phát đề, đáp án và chấm. Trọng 4 trang về GTK, duyệt câu hỏi, quản trị và thống kê |
| 58–65 | 8 | Chương 6. Kiểm thử và đánh giá | Môi trường, dữ liệu, ca theo vai trò, kiểm thử TCP, đồng thời, chịu lỗi, kết quả và sai khác đặc tả. Mỗi người viết ca của mình |
| 66–67 | 2 | Chương 7. Kết luận | Kết quả theo mục tiêu, giới hạn, hướng hoàn thiện và bài học cá nhân. Cả nhóm |
| 68 | 1 | Tài liệu tham khảo | Đặc tả 2.0, tài liệu giao thức, tài liệu kỹ thuật đã sử dụng. Trích dẫn tại vị trí sử dụng |
| 69–70 | 2 | Phụ lục | Hướng dẫn chạy, bảng tra opcode và vị trí mã theo STT. Dẫn tới bộ ca kiểm thử đầy đủ trong kho |
| **Tổng** | **70** | | **62 trang nội dung chính, 8 trang đầu và cuối** |

### 4.2. Sơ đồ use case theo ba vai trò

Vẽ một sơ đồ tổng quan và ba sơ đồ chi tiết. Đặt tác nhân ngoài biên hệ thống NetQuiz. Sơ đồ tổng quan chỉ giữ các nhóm nghiệp vụ chính và chức năng dùng chung. Mỗi sơ đồ chi tiết ghi mã use case để tra được đặc tả ở chương 3.

| Hình | Tác nhân | Nhóm use case cần thể hiện |
|---|---|---|
| 2.1 | ADMIN, TEACHER, STUDENT | Đăng nhập, đăng xuất, đổi mật khẩu và các nhóm nghiệp vụ riêng. Nối TEACHER và STUDENT với luyện tập |
| 2.2 | ADMIN | Quản lý tài khoản, thu hồi phiên, quản lý môn, duyệt hoặc trả nháp, giám sát, xem log, xem kết quả, đóng hoặc hủy phòng |
| 2.3 | TEACHER | Soạn và sửa nháp, gửi duyệt, tạo phòng, chỉ định thí sinh, bắt đầu ca thi, theo dõi phòng, xem phổ điểm và luyện tập |
| 2.4 | STUDENT | Tự đăng ký, xem phòng được chỉ định, vào hoặc rời sảnh, sẵn sàng, làm bài, đổi đáp án, nộp, nối lại, luyện tập và xem lịch sử |

Chỉ dùng quan hệ «include» cho hành vi bắt buộc được dùng lại và «extend» cho hành vi bổ sung có điều kiện. Ví dụ, khôi phục phiên chỉ phát sinh khi mất kết nối. Ghi quyền sở hữu phòng và trạng thái phòng trong điều kiện nghiệp vụ. Đối chiếu từng đường nối với ma trận §5.3 của đặc tả và quyền thực tế trong `server/auth_session.c`.

### 4.3. Danh mục đặc tả và sơ đồ cần vẽ

Chọn 8 use case để viết chi tiết, mỗi ca khoảng một trang. Các ca còn lại có bảng tóm tắt ở chương 2. Mỗi đặc tả ghi mã, mục tiêu, tác nhân, điều kiện trước, sự kiện kích hoạt, luồng chính đánh số, nhánh thay thế, ngoại lệ, điều kiện sau và mã ca kiểm thử. Nhánh ngoại lệ phải chỉ rõ quay lại bước nào hoặc kết thúc ở trạng thái nào.

| Mã | Use case trọng tâm | Người viết | Nhánh cần làm rõ |
|---|---|---|---|
| UC01 | Đăng nhập và mở giao diện theo vai trò | Hoàng | Sai mật khẩu, khóa tài khoản, mật khẩu tạm, SERVER_BUSY |
| UC02 | Quản lý tài khoản và thu hồi phiên | Hoàng | Thay đổi quyền, khóa người đang online, bảo vệ ADMIN cuối |
| UC03 | Khôi phục bài thi | Hoàng | Token hợp lệ, hết ân hạn, lần ngắt thứ tư, khôi phục snapshot |
| UC04 | Luyện tập | Hoàng | Thiếu câu phù hợp, nộp bài, xem giải thích và lịch sử |
| UC05 | Soạn, gửi và duyệt câu hỏi | Trọng | Trả nháp kèm ghi chú, sửa rồi gửi lại, từ chối tự duyệt |
| UC06 | Tạo phòng và chỉ định thí sinh | Minh | Sai cơ cấu, thiếu câu EXAM, sai chủ phòng |
| UC07 | Tham gia và nhận đề | Minh | Vào muộn, hết thời gian chuẩn bị, ACK sai, vắng mặt |
| UC08 | Làm bài, nộp và xem kết quả | Minh và Trọng | Đổi đáp án, hết giờ, nộp lặp, giới hạn xem điểm theo vai trò |

**Sáu sơ đồ hoạt động** dùng các làn theo người thao tác, client GTK, server và DB khi có tương tác. Vẽ điều kiện trên nhánh quyết định và điểm kết thúc cho cả luồng lỗi.

| Hình | Nghiệp vụ | Điểm cần thể hiện |
|---|---|---|
| 3.1 | Đăng nhập và phân quyền | Xác thực, trạng thái tài khoản, cấp phiên, chọn giao diện |
| 3.2 | Soạn và duyệt câu hỏi | Hai làn TEACHER và ADMIN, vòng sửa và gửi lại |
| 3.3 | Tạo phòng đến phát đề | Chỉ định, vào sảnh, chuẩn bị, sẵn sàng hoặc hết hạn, ACK |
| 3.4 | Đổi đáp án và nộp bài | Nộp tay hoặc tự thu, chấm, ghi kết quả, kiểm tra còn người làm |
| 3.5 | Mất kết nối và phục hồi | Đóng băng, kiểm tra số lần và TTL, nối lại hoặc tự nộp |
| 3.6 | Luyện tập | Lọc câu PRACTICE đã duyệt, đủ hoặc thiếu câu, làm bài, xem giải thích |

**Hai sơ đồ trạng thái** mô tả vòng đời phòng và phiên thi cá nhân. Sơ đồ phòng ghi WAITING, RUNNING, FINISHED, CANCELLED. Sơ đồ phiên ghi LOBBY, PREPARING, WAIT_ACK, ACTIVE, tạm dừng và đã nộp. Ghi rõ sự kiện chuyển trạng thái, phân biệt tên trạng thái giao thức với cờ `paused` trong mã.

**Chương 4** cần sơ đồ thành phần, sơ đồ triển khai máy chủ và máy trạm, ba sơ đồ tuần tự cho đăng nhập, phát đề–ACK–đổi đáp án và nối lại. Trên sơ đồ tuần tự ghi opcode, chiều gửi, phản hồi lỗi và mốc cập nhật RAM hoặc DB. ERD lấy từ `db/schema.sql`, thể hiện 8 bảng chính và `notifications`, khóa chính, khóa ngoại, bội số và ràng buộc chống trùng. Với C, dùng sơ đồ module và cấu trúc dữ liệu để giải thích quan hệ giữa các thành phần.

### 4.4. Cách viết, kiểm tra chéo và chuyển sang slide

Mỗi tính năng ở chương 5 cần chỉ ra hàm xử lý chính, dữ liệu đầu vào, điều kiện kiểm tra, trạng thái thay đổi và phản hồi. Hoàng minh họa header theo offset 0/2/3/4/8/12/14 và cách ghép khung. Minh dùng ví dụ 1/3 câu đúng được 3,33. Trọng đối chiếu ảnh ba giao diện với dữ liệu trả về và biểu đồ. Mỗi người ghi một khó khăn thực tế, cách kiểm chứng và bài học.

Chương 6 dùng bảng truy vết để nối yêu cầu → use case → sơ đồ → mã → ca kiểm thử → kết quả. Ví dụ, §5.2 → UC03 → Hình 3.5 → `server/auth_session.c` và `server/exam_db.c` → `tests/test_exam_db.py` → giữ nguyên đáp án và số giây khi nối lại qua TCP. Tách riêng ca rút dây mạng thật và khởi động lại khi ACTIVE để ghi kết quả sau diễn tập.

Nhóm lưu bản vẽ có thể chỉnh sửa, đánh số hình theo chương, đặt chú thích và dẫn hình trong đoạn phân tích. Hoàng rà lại opcode, Minh kiểm tra các mốc thời gian, Trọng kiểm tra quyền và dữ liệu hiển thị. Che thông tin đăng nhập trong ảnh và log. Khi đưa lên slide, trích phần sơ đồ liên quan trực tiếp tới câu hỏi, ghi số hình và trang báo cáo để mở nhanh khi vấn đáp.

## 5. Slide và thời lượng bảo vệ

Mục tiêu 18 phút. Dành 1 phút 30 giây giới thiệu, 2 phút 30 giây kiến trúc, 9 phút demo theo lựa chọn của thầy, 5 phút vấn đáp. Nếu chỉ có 15 phút, rút demo còn 7 phút và vấn đáp 4 phút. Nếu có 20 phút, dành thêm 2 phút cho yêu cầu phát sinh.

| Slide | Thời gian | Nội dung và người nói |
|---|---|---|
| 1 | 0:00–0:30 | Tên nhóm, mục tiêu, ba vai trò, tuyên bố hình thức đánh giá chung và ngoại lệ nếu có |
| 2–4 | 0:30–1:30 | Mỗi người giới thiệu 6 mục và phần RBAC của mình. Hiện cột hình thức trên từng dòng |
| 5 | 1:30–2:15 | Hoàng trình bày GTK3 → TCP unicast → server C → libpq → PostgreSQL. Chỉ server truy cập DB |
| 6 | 2:15–3:10 | Hoàng minh họa header, bộ đệm mỗi socket, select, worker DB và pipe trả kết quả |
| 7 | 3:10–4:00 | Minh theo dấu một lần đổi đáp án từ GTK đến session RAM, snapshot, chấm và lưu. Trọng chỉ vị trí cập nhật giao diện |
| 8 | 4:00–13:00 | Bảng chọn demo theo STT, nhảy trực tiếp tới màn hình hoặc minh chứng tương ứng |
| 9 | 13:00–18:00 | Bảng kết quả thực nghiệm và giới hạn. Mở báo cáo, mã nguồn hoặc slide phụ theo câu hỏi |

Slide phụ theo STT gồm ảnh luồng, một đoạn mã ngắn, log hoặc gói tin, ngoại lệ và đường dẫn file. Dùng hình 16:9, chữ đủ đọc từ cuối phòng. Thầy cho phép kết hợp báo cáo, ảnh minh họa và code. Ưu tiên logic backend C. Với UI, cho thấy thao tác dễ tìm, phản hồi lỗi rõ và cách trở lại màn hình trước.

## 6. Chuẩn bị demo theo lựa chọn của thầy

Máy A chạy server, terminal log, giảng viên và ADMIN. Máy B chạy sinh viên S1. Máy C chạy S2 và tài khoản ngoài danh sách S3. Nếu chỉ có hai máy, mở thêm client trên A. Dùng tài khoản thử riêng cho thao tác khóa, ngắt phiên và hủy phòng. Chuẩn bị sẵn phòng chờ, phòng có kết quả và phòng riêng để hủy. Có thêm giảng viên T2 để đối chiếu sở hữu.

Trên Ubuntu, chạy `make doctor`, `make -j4`, `bash scripts/run-server.sh --check-db` rồi `bash scripts/run-server.sh 8888`. Kiểm tra địa chỉ lắng nghe và kết nối từ máy trạm. Chạy `./bin/exam_client IP_MAY_CHU 8888`. Kiểm tra Internet và TLS của server tới Supabase. Chuẩn bị PostgreSQL cục bộ đã nạp dữ liệu riêng để dự phòng. Chỉ chạy các bộ test ghi dữ liệu với TEST_DATABASE_URL dành riêng cho kiểm thử.

| Người | Thao tác ngắn, có thể chọn độc lập | Mã cần mở |
|---|---|---|
| Hoàng | Đăng ký, thử trùng, đăng nhập. ADMIN khóa tài khoản thử đang online. Gửi opcode quản trị bằng STUDENT, xem PERMISSION_DENIED. Khi S1 đã chọn đáp án, ngắt kết nối 30 giây, đối chiếu số giây và lựa chọn khi nối lại. Luyện tập với môn đã kiểm tra đủ câu | common/protocol.h, common/protocol.c, server/protocol_parser.c, network_engine.c, auth_session.c, main.c, db_engine.c, admin_manager.c, client/ui_student.c |
| Minh | Tạo phòng 3 câu, mỗi mức 1 câu. Chỉ định S1 và S2. So sánh danh sách T2 và S3. Cho S1 sẵn sàng, đổi đáp án, nộp sớm. S2 nộp sau, kiểm tra FINISHED. Dùng phòng riêng để phân biệt đóng và hủy | server/room_setup.c, room_rpc.c, exam_manager.c, exam_rpc.c, exam_db.c, client/exam_network.c, ui_exam.c |
| Trọng | Giảng viên tạo nháp, gửi duyệt. ADMIN trả về có ghi chú rồi duyệt sau khi sửa. Mở bảng điểm theo ba vai trò, lịch sử, đồ thị, log và thống kê. Chỉ ra thao tác xác nhận và thông báo lỗi | server/question_bank.c, dashboard_rpc.c, logger.c, room_audit.c, db/schema.sql, client/ui_questions.c, ui_admin.c, ui_charts.c, ui_results.c |

Để minh họa truyền dòng, mở Wireshark với bộ lọc `tcp.port == 8888` trên phiên thử đã đăng nhập. Dùng gói PING/PONG để chỉ magic TE, opcode, seq, độ dài và checksum. Với đề lớn, so sánh số segment với số khung ứng dụng và tổng câu nhận được. Chỉ chiếu phần dữ liệu đã che thông tin phiên.

## 7. Nghiệm thu còn thiếu và lịch hoàn thành

| Ưu tiên | Người phụ trách | Điều kiện chốt |
|---|---|---|
| P0 | Hoàng | Lặp ca 280 lượt ngắt, ghi mã phản hồi và thời gian hồi phục. Kiểm tra đăng nhập ngay và sau khi hàng đợi đã xử lý. Tách kết quả tải đột biến khỏi đăng nhập thông thường |
| P0 | Hoàng và Trọng | Chạy lại GTK luyện tập sau khi nộp thi. Ghi môn, mức, số câu, phản hồi server và trạng thái nút nộp. Xác nhận điểm, giải thích và lịch sử bằng thao tác thật |
| P1 | Minh và Hoàng | LAN 5–10 máy, đề 50 câu đủ cơ cấu, 10 người nộp đồng thời, nộp sát hết giờ. Đối chiếu đúng một kết quả mỗi người. Kiểm tra lần ngắt thứ tư, quá 300 giây và AUTO_SUBMIT |
| P1 | Hoàng và Minh | Rút mạng 30 giây, khởi động lại server khi ACTIVE sau khi lưu snapshot. Ngắt Internet máy chủ khi thi, kiểm tra DB_ERROR, khả năng tiếp tục và ghi lại kết quả khi mạng phục hồi |
| P1 | Trọng | So sánh console, file và activity_logs. Kiểm tra biểu đồ ở điểm biên 0 và 10, số liệu lịch sử, bộ lọc, thao tác nguy hiểm và độ dễ dùng trên màn hình trình chiếu |

**T−14 ngày** chốt mẫu báo cáo, mục lục, mã use case và phân công sơ đồ. **T−10 ngày** hoàn thành chương 1–3 và rà soát chéo các luồng. **T−7 ngày** hoàn thành chương 4–5, chụp ảnh và kiểm tra liên kết giữa sơ đồ và mã. **T−5 ngày** chốt quy tắc với thầy, chạy P0. **T−3 ngày** chạy P1, hoàn thành chương 6–7 và slide phụ. **T−2 ngày** ghép tài liệu, kiểm tra mục lục, số trang, hình và bằng chứng. **T−1 ngày** diễn tập 15 và 20 phút theo thứ tự ngẫu nhiên, in báo cáo, lưu slide PDF và bản trình chiếu. **Trước giờ bảo vệ 30 phút** kiểm tra máy, LAN, DB, tài khoản, dữ liệu và chuyển màn hình.

Mỗi người tập trả lời trong 30–45 giây theo thứ tự yêu cầu → kiểm tra → thay đổi trạng thái → phản hồi → ngoại lệ. Hoàng giải thích vì sao một lần read có thể thiếu khung và cách DB trả kết quả. Minh giải thích vì sao nộp lặp vẫn chỉ có một bản ghi và khi nào phòng kết thúc. Trọng giải thích vì sao cần kiểm tra quyền ở server, trigger duyệt và cách dữ liệu lên biểu đồ. Cả ba cần chỉ được đường đi của một yêu cầu từ GTK đến DB và trở về.
