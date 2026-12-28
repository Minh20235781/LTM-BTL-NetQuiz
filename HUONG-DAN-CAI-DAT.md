# Cài đặt NetQuiz và kết nối nhiều máy qua LAN

NetQuiz chạy trên Ubuntu 22.04 hoặc Ubuntu 22.04 trong WSL2. Mỗi máy trạm mở ứng dụng GTK3 và kết nối TCP tới cùng một máy chủ. Chỉ máy chủ kết nối PostgreSQL trên Supabase.

| Máy | Chạy gì | Địa chỉ ví dụ |
|---|---|---|
| A | Server NetQuiz, có thể mở thêm client quản trị hoặc giảng viên | `192.168.1.100` |
| B | Client giảng viên | `192.168.1.101` |
| C, D | Mỗi máy mở một client sinh viên | `192.168.1.102`, `192.168.1.103` |

Thay các IP ví dụ bằng địa chỉ thực tế. Trong hướng dẫn này, mạng LAN là `192.168.1.0/24` và cổng NetQuiz là TCP `8888`. Các máy cần liên lạc được với nhau qua Wi-Fi hoặc Ethernet. Máy A cần Internet để truy cập Supabase. Dùng mạng tin cậy vì kết nối giữa client và server truyền thông tin đăng nhập qua TCP chưa mã hóa.

## 1. Chuẩn bị Ubuntu trên từng máy

**Ubuntu 22.04** có sẵn thì mở Terminal và sang bước 2. Máy chạy client cần phiên đồ họa.

**Windows** chưa có WSL thì mở PowerShell với quyền quản trị và chạy

```powershell
wsl --install -d Ubuntu-22.04
```

Khởi động lại Windows nếu được yêu cầu, mở Ubuntu và tạo tên người dùng cùng mật khẩu Linux. Nếu đã có WSL, kiểm tra tên bản phân phối và phiên bản bằng `wsl -l -v`. Dùng WSL2 và cập nhật WSLg để mở cửa sổ GTK.

```powershell
wsl --update
wsl -d Ubuntu-22.04
```

Từ đây, chạy lệnh Bash trong Ubuntu. Chỉ dùng PowerShell ở các bước có ghi rõ. [Cài đặt WSL](https://learn.microsoft.com/en-us/windows/wsl/install) · [Ứng dụng đồ họa Linux trên WSL](https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps)

## 2. Tải mã nguồn và biên dịch

Trên từng máy, mở Ubuntu và chạy các lệnh sau. Nếu đã có mã nguồn, vào thư mục dự án và bắt đầu từ lệnh cài thư viện. Với WSL, nên lưu dự án trong thư mục Linux như `~/LTM-BTL-NetQuiz` để quản lý quyền file và biên dịch nhanh hơn.

```bash
sudo apt update
sudo apt install -y git
cd ~
git clone https://github.com/Minh20235781/LTM-BTL-NetQuiz.git
cd LTM-BTL-NetQuiz
bash scripts/setup-ubuntu.sh
make doctor
make -j2
```

Script cài GCC, Make, pkg-config, GTK3, libpq, OpenSSL, PostgreSQL client, Python 3, Xvfb và xauth. `make doctor` cần báo `[OK]` cho các công cụ và thư viện. Thông báo chưa đặt `DATABASE_URL` là bình thường ở bước này. Kiểm tra hai file thực thi và đối chiếu phiên bản giữa các máy.

```bash
ls -l bin/exam_server bin/exam_client
git rev-parse --short HEAD
```

Các lệnh tiếp theo chạy từ thư mục gốc dự án. Máy trạm chuyển thẳng đến bước 6 sau khi máy A khởi động server.

## 3. Chuẩn bị Supabase trên máy A

1. Tạo dự án Supabase hoặc mở dự án đã dùng cho NetQuiz.
2. Với **database mới, trống**, mở SQL Editor, dán và chạy toàn bộ [db/schema.sql](db/schema.sql), sau đó chạy [db/seed.sql](db/seed.sql). Seed thêm hai môn IT4062 và IT3080. Tài khoản và câu hỏi được tạo ở bước 7.
3. Với **database NetQuiz đã có dữ liệu**, giữ nguyên dữ liệu và kiểm tra schema ở bước 4. Nếu cần nâng cấp, đối chiếu [hướng dẫn migration](docs/development.md) với phiên bản đang dùng trước khi áp dụng. Tránh chạy lại schema khởi tạo trên các bảng đã tồn tại.
4. Trong Supabase, chọn **Connect** và lấy chuỗi kết nối PostgreSQL dạng URI. Với mạng IPv4, chọn **Session pooler**, cổng `5432`. Giữ đúng tên người dùng, host và tên database do Supabase cung cấp. [Kết nối PostgreSQL trên Supabase](https://supabase.com/docs/guides/database/connecting-to-postgres)

## 4. Cấu hình máy A

Chỉ tạo `.env` trên máy A. Nếu đã có file, mở để chỉnh sửa. Các lệnh dưới đây giữ lại cấu hình cũ nếu file tồn tại.

```bash
umask 077
test -f .env || cp .env.example .env
chmod 600 .env
nano .env
```

Ví dụ nội dung cho máy chủ nhận kết nối LAN

```dotenv
DATABASE_URL='postgresql://postgres.PROJECT_REF:DB_PASSWORD@POOLER_HOST:5432/postgres?sslmode=require&connect_timeout=5'
SERVER_HOST=0.0.0.0
SERVER_PORT=8888
```

Thay URI mẫu bằng URI thật. Dùng mật khẩu database, mã hóa phần mật khẩu theo URL nếu có ký tự đặc biệt như `@`, `#` hoặc `%`. Giữ dấu nháy đơn vì script đọc file bằng Bash. Nếu URI đã có tham số, nối thêm bằng `&` và tránh lặp tham số. Không gửi `.env` cho máy trạm hoặc đưa lên Git.

- `SERVER_HOST=0.0.0.0` cho phép server lắng nghe trên các địa chỉ IPv4 của máy. Chỉ chạy trên một máy thì dùng `127.0.0.1`.
- `SERVER_PORT` là cổng mặc định. Tham số cổng trên dòng lệnh được ưu tiên. Nếu đổi cổng, cập nhật cả tường lửa, chuyển tiếp WSL và client.

Kiểm tra kết nối và schema trước khi chạy.

```bash
bash scripts/run-server.sh --check-db
```

Kết quả cần có `Database connection: OK; latest schema: OK`. Nếu báo `MISSING/OUTDATED`, kiểm tra lại dự án và schema ở bước 3.

## 5. Khởi động server và mở đường kết nối LAN

Trên máy A, giữ terminal này mở trong suốt thời gian sử dụng.

```bash
bash scripts/run-server.sh 8888
```

Mở terminal Ubuntu thứ hai, vào thư mục dự án và kiểm tra cổng cùng giao thức NetQuiz.

```bash
ss -ltn 'sport = :8888'
./bin/exam_client --smoke 127.0.0.1 8888
```

Khi chạy LAN, cần thấy `0.0.0.0:8888`. Lệnh kiểm tra GTK và TCP sẽ in `TCP connection and 16-byte framing: OK` rồi tự thoát. Nếu máy chủ không có màn hình đồ họa, dùng `xvfb-run -a ./bin/exam_client --smoke 127.0.0.1 8888`.

### Máy A chạy Ubuntu trực tiếp

```bash
ip -4 -brief address
sudo ufw status
```

Chọn IPv4 của card Wi-Fi hoặc Ethernet đang nối với các máy trạm. Nếu UFW đang bật, cho phép mạng LAN thực tế truy cập cổng ứng dụng.

```bash
sudo ufw allow from 192.168.1.0/24 to any port 8888 proto tcp
```

### Máy A chạy Windows với WSL2

Trên Windows, dùng `ipconfig` để lấy IPv4 của Wi-Fi hoặc Ethernet. **Máy trạm dùng IP LAN của Windows**, ví dụ `192.168.1.100`. Với WSL2 chế độ NAT mặc định, cần chuyển tiếp cổng từ Windows vào Ubuntu. [Mạng WSL2 và chuyển tiếp cổng](https://learn.microsoft.com/en-us/windows/wsl/networking)

Mở PowerShell với quyền quản trị. Lấy IP WSL rồi kiểm tra các quy tắc có sẵn.

```powershell
wsl -d Ubuntu-22.04 hostname -I
netsh interface portproxy show v4tov4
Get-NetConnectionProfile
```

Ví dụ Windows có IP `192.168.1.100`, Ubuntu WSL có IP `172.30.98.229`. Thay cả hai địa chỉ trước khi chạy. Nếu có nhiều IP WSL, xem `ip -4 -brief address` trong Ubuntu để chọn IPv4 của `eth0`.

```powershell
$lanIp = '192.168.1.100'
$wslIp = '172.30.98.229'
netsh interface portproxy add v4tov4 listenaddress=$lanIp listenport=8888 connectaddress=$wslIp connectport=8888
New-NetFirewallRule -DisplayName 'NetQuiz TCP 8888 LAN' -Direction Inbound -Action Allow -Protocol TCP -LocalAddress $lanIp -LocalPort 8888 -RemoteAddress LocalSubnet -Profile Private
netsh interface portproxy show v4tov4
```

Quy tắc trên dành cho mạng tin cậy có hồ sơ Private. Nếu đã có quy tắc cùng địa chỉ và cổng, kiểm tra trước khi thêm. IP WSL có thể đổi sau khi khởi động lại. Khi đó cập nhật `$wslIp` và dùng `netsh interface portproxy set v4tov4 listenaddress=$lanIp listenport=8888 connectaddress=$wslIp connectport=8888`.

Nếu WSL đã cấu hình mạng mirrored, bỏ qua portproxy. Kiểm tra quyền nhận TCP 8888 của tường lửa Windows và Hyper-V theo [hướng dẫn mạng mirrored](https://learn.microsoft.com/en-us/windows/wsl/networking#mirrored-mode-networking).

## 6. Kết nối từ từng máy trạm

Trên B, C và D, thay `192.168.1.100` bằng IP LAN của máy A. Chạy trong Ubuntu.

```bash
./bin/exam_client --smoke 192.168.1.100 8888
./bin/exam_client 192.168.1.100 8888
```

Lệnh đầu kiểm tra kết nối rồi thoát. Lệnh thứ hai mở màn hình đăng nhập. Nếu chạy client ngay trong cùng Ubuntu với server, dùng `./bin/exam_client 127.0.0.1 8888`. Mỗi máy trạm đăng nhập bằng tài khoản riêng.

## 7. Tạo tài khoản và dữ liệu để sử dụng

Nếu hệ thống chưa có ADMIN, mở terminal Ubuntu thứ hai trên máy A và tạo tài khoản quản trị đầu tiên. Nhập mật khẩu khi được hỏi.

```bash
bash scripts/run-server.sh --create-admin admin01
```

1. Đăng nhập bằng ADMIN, mở **Người dùng**, tạo tài khoản TEACHER, ví dụ `teacher01`. Giảng viên đăng nhập và đổi mật khẩu tạm theo yêu cầu.
2. Trên các máy sinh viên, chọn **Đăng ký**, tạo tài khoản riêng rồi đăng nhập.
3. Giảng viên soạn câu hỏi, chọn mục đích EXAM hoặc PRACTICE và gửi duyệt. ADMIN duyệt câu hỏi trước khi sử dụng.
4. Để kiểm tra kết nối giữa các máy, giảng viên tạo phòng với số câu và cơ cấu độ khó phù hợp, chỉ định sinh viên. Sinh viên làm mới danh sách, vào phòng và chờ giảng viên bắt đầu.

**Dữ liệu mẫu tùy chọn cho database thử nghiệm.** Nếu đã có TEACHER và ADMIN đang ACTIVE, có thể nạp bộ câu hỏi đã duyệt cho hai môn mặc định. Thay tên tài khoản trong lệnh bằng tên thực tế. Chạy trên máy A trong một Bash riêng để cấu hình chỉ có hiệu lực trong tiến trình con.

```bash
bash -c 'source .env && PGDATABASE="$DATABASE_URL" psql -X -v ON_ERROR_STOP=1 -v creator=teacher01 -v reviewer=admin01 -f db/sample-questions.sql'
```

Mỗi môn có 30 câu EXAM và 30 câu PRACTICE, mỗi loại có 10 câu ở từng mức khó. Có thể thử phòng IT4062 với 3 câu, mỗi mức 1 câu.

## 8. Xử lý lỗi kết nối

| Hiện tượng | Cách kiểm tra |
|---|---|
| `No GTK display` | Mở terminal trong phiên đồ họa Ubuntu. Trên Windows, kiểm tra WSL2 và WSLg bằng `wsl --version`. Xvfb chỉ phù hợp cho kiểm thử tự động. |
| `--check-db` thất bại | Kiểm tra Internet máy A, URI, mật khẩu, cổng 5432, TLS và schema. Chạy qua `scripts/run-server.sh` để nạp `.env`. |
| Máy A kết nối được, máy trạm không vào được | Kiểm tra `SERVER_HOST`, IP LAN, cổng, tường lửa và portproxy. Tránh Wi-Fi khách có chế độ cô lập thiết bị. Trên Windows ở máy trạm chạy `Test-NetConnection 192.168.1.100 -Port 8888` và xem `TcpTestSucceeded`. |
| `Address already in use` | Kiểm tra `ss -ltnp 'sport = :8888'` để xác định tiến trình đang giữ cổng. Dùng server đang chạy hoặc chọn cổng khác đồng bộ trên các máy. |
| Sinh viên không thấy phòng | Kiểm tra tài khoản đăng nhập, danh sách được chỉ định và trạng thái phòng. Làm mới danh sách trên máy sinh viên. |
| Thiếu câu hỏi | Kiểm tra môn, độ khó, số câu đã duyệt và đúng mục đích EXAM hoặc PRACTICE. |

Khi kết thúc, đăng xuất trên các máy trạm rồi nhấn `Ctrl+C` tại terminal server. Lần sau chỉ cần khởi động lại server và mở client. Kiểm tra lại IP LAN và IP WSL nếu mạng thay đổi.
