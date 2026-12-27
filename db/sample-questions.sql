-- Optional psql seed after an active TEACHER and ADMIN exist.
-- Usage: psql -v creator=teacher01 -v reviewer=admin01 -f db/sample-questions.sql
-- Tạo 10 câu mỗi mức, mỗi chế độ cho từng môn trong db/seed.sql. Chạy lại không thêm câu trùng.
BEGIN;
CREATE TEMP TABLE seed_authors ON COMMIT DROP AS
SELECT c.id AS creator_id, r.id AS reviewer_id
FROM public.users c CROSS JOIN public.users r
WHERE c.username = :'creator' AND r.username = :'reviewer'
  AND c.role = 'TEACHER' AND r.role = 'ADMIN'
  AND c.status = 'ACTIVE' AND r.status = 'ACTIVE' AND c.id <> r.id;
DO $$ BEGIN
    IF (SELECT count(*) FROM seed_authors) <> 1 THEN
        RAISE EXCEPTION 'Need an active TEACHER creator and ADMIN reviewer';
    END IF;
END $$;
-- Mỗi tình huống có dữ liệu riêng cho bài thi và bài luyện tập.
WITH cases AS (
    SELECT code, usage_type, difficulty, n,
           2 + n + 10 * (difficulty - 1) + CASE WHEN usage_type='EXAM' THEN 30 ELSE 0 END AS k
    FROM public.subjects
    CROSS JOIN (VALUES ('PRACTICE'), ('EXAM')) AS modes(usage_type)
    CROSS JOIN generate_series(1, 3) difficulty
    CROSS JOIN generate_series(1, 10) n
    WHERE code IN ('IT4062','IT3080') AND NOT hidden
), problems AS (
    SELECT code, usage_type, difficulty, n, k, problem, answer, unit, explanation
    FROM cases CROSS JOIN LATERAL (VALUES
        ('IT4062',1,format('Một thông điệp có %s byte dữ liệu và header 16 byte. Tổng kích thước là bao nhiêu?',k),k+16,'byte','Cộng độ dài header và payload.'),
        ('IT4062',2,format('Một máy chủ nhận %s kết nối, mỗi kết nối cần một socket riêng. Tính cả socket lắng nghe có bao nhiêu socket?',k),k+1,'socket','Mỗi kết nối có một socket và máy chủ giữ một socket lắng nghe.'),
        ('IT4062',3,format('Client gửi %s khung, mỗi khung có header 16 byte. Tổng số byte header là bao nhiêu?',k),k*16,'byte','Nhân số khung với kích thước header.'),
        ('IT4062',4,format('Một bộ đệm TCP có %s byte. Sau khi đọc 2 byte, còn bao nhiêu byte chưa đọc?',k),k-2,'byte','Trừ số byte đã đọc.'),
        ('IT4062',5,format('Một khung dài %s byte, gồm header 16 byte. Payload dài bao nhiêu?',k+16),k,'byte','Lấy độ dài khung trừ header.'),
        ('IT4062',6,format('Ứng dụng đọc tối đa 4 byte mỗi lần. Cần ít nhất bao nhiêu lần đọc để nhận đủ %s byte?',k), (k+3)/4,'lần','Chia cho 4 và làm tròn lên.'),
        ('IT4062',7,format('Máy chủ có %s client. Mỗi client gửi một yêu cầu và nhận một phản hồi. Có bao nhiêu khung?',k),2*k,'khung','Mỗi lượt trao đổi có hai khung.'),
        ('IT4062',8,format('Bộ đếm thứ tự bắt đầu ở 1. Sau %s yêu cầu liên tiếp, số thứ tự của yêu cầu kế tiếp là bao nhiêu?',k),k+1,'','Tăng số thứ tự sau mỗi yêu cầu.'),
        ('IT4062',9,format('Gửi %s byte theo từng khối 8 byte. Khối cuối có bao nhiêu byte nếu không đệm?',k),1+(k-1)%8,'byte','Lấy phần dư, nếu chia hết thì khối cuối đủ 8 byte.'),
        ('IT4062',10,format('Gửi %s byte dữ liệu trong các khung chứa tối đa 8 byte payload và 16 byte header. Tổng số byte gửi tối thiểu là bao nhiêu?',k),k+16*((k+7)/8),'byte','Cộng payload với 16 byte cho mỗi khung.'),
        ('IT3080',1,format('Một gói có %s byte dữ liệu. Dữ liệu đó tương ứng bao nhiêu bit?',k),8*k,'bit','Một byte có 8 bit.'),
        ('IT3080',2,format('Liên kết truyền %s Mbit trong 2 giây. Tốc độ trung bình là bao nhiêu?',2*k),k,'Mbit/s','Chia lượng dữ liệu cho thời gian.'),
        ('IT3080',3,format('Một đường truyền %s Mbit/s hoạt động liên tục 4 giây. Truyền được bao nhiêu Mbit?',k),4*k,'Mbit','Nhân tốc độ với thời gian.'),
        ('IT3080',4,format('Gửi %s gói, mất 2 gói. Đích nhận được bao nhiêu gói?',k),k-2,'gói','Trừ số gói thất lạc.'),
        ('IT3080',5,format('Đường đi qua %s liên kết, mỗi liên kết có độ trễ 2 ms. Tổng độ trễ là bao nhiêu?',k),2*k,'ms','Cộng độ trễ các liên kết.'),
        ('IT3080',6,format('Một mạng có %s máy trạm, mỗi máy dùng một cổng switch. Cần thêm một cổng uplink. Tổng số cổng tối thiểu là bao nhiêu?',k),k+1,'cổng','Cộng một cổng uplink.'),
        ('IT3080',7,format('Một tệp %s MB truyền qua đường 8 Mbit/s. Bỏ qua overhead, mất bao nhiêu giây?',k),k,'giây','8 Mbit/s tương đương 1 MB/s.'),
        ('IT3080',8,format('Một luồng 10 Mbit/s đi qua liên kết có năng lực %s Mbit/s. Còn bao nhiêu băng thông?',k+10),k,'Mbit/s','Lấy năng lực trừ lưu lượng đang dùng.'),
        ('IT3080',9,format('Một gói %s byte chia thành các phần tối đa 8 byte dữ liệu. Cần tối thiểu bao nhiêu phần?',k),(k+7)/8,'phần','Chia cho 8 rồi làm tròn lên.'),
        ('IT3080',10,format('Đường truyền có độ trễ một chiều %s ms. Máy đích xử lý 4 ms rồi phản hồi. Tổng thời gian khứ hồi là bao nhiêu?',k),2*k+4,'ms','Cộng độ trễ hai chiều và thời gian xử lý.')
    ) AS q(subject,variant,problem,answer,unit,explanation)
    WHERE subject=code AND variant=n
), ready AS (
    SELECT *, array[answer,answer+1,answer+2,answer+3] AS options,
           (k + difficulty) % 4 AS shift
    FROM problems
)
INSERT INTO public.questions(subject_code, topic, difficulty, usage_type, content,
    opt_a, opt_b, opt_c, opt_d, correct_opt, explanation, status,
    created_by, approved_by, approved_at)
SELECT code, CASE code WHEN 'IT4062' THEN 'TCP và đóng khung' ELSE 'Truyền dữ liệu' END,
    difficulty, usage_type, problem,
    concat_ws(' ',options[1+shift],unit), concat_ws(' ',options[1+(shift+1)%4],unit),
    concat_ws(' ',options[1+(shift+2)%4],unit), concat_ws(' ',options[1+(shift+3)%4],unit),
    substr('ABCD',1+(4-shift)%4,1), explanation, 'APPROVED', creator_id, reviewer_id, now()
FROM ready CROSS JOIN seed_authors
WHERE NOT EXISTS (SELECT 1 FROM public.questions q WHERE q.subject_code=ready.code
    AND q.usage_type=ready.usage_type AND q.content=ready.problem);
COMMIT;
