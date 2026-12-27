#ifndef NETQUIZ_DB_ENGINE_H
#define NETQUIZ_DB_ENGINE_H
#include <libpq-fe.h>
#include <stddef.h>
#include <stdint.h>
#include "protocol.h"
#include "room_audit.h"

typedef struct DbEngine DbEngine;

/* Phân loại công việc CSDL gửi từ luồng mạng sang nhóm 4 luồng DB phụ. */
typedef enum {
    DB_JOB_HEALTH = 0,          /* Kiểm tra kết nối DB (SELECT 1) */
    DB_JOB_LOG_EVENT = 1,       /* Ghi bất đồng bộ nhật ký hoạt động vào activity_logs */
    DB_JOB_REGISTER = 2,        /* Tự đăng ký tài khoản STUDENT */
    DB_JOB_LOGIN = 3,           /* Xác thực đăng nhập + cập nhật failed_attempts / lockout */
    DB_JOB_CHANGE_PWD = 4,      /* Đổi mật khẩu (kể cả mật khẩu tạm lần đầu) */
    DB_JOB_ADM_LIST_USERS = 5,  /* ADMIN liệt kê danh sách tài khoản có lọc/phân trang */
    DB_JOB_ADM_CREATE_USER = 6, /* ADMIN tạo tài khoản mới (TEACHER/STUDENT/ADMIN) */
    DB_JOB_ADM_UPDATE_USER = 7, /* ADMIN khóa/mở khóa hoặc đổi vai trò trong transaction */
    DB_JOB_ADM_RESET_PWD = 8,   /* ADMIN đặt lại mật khẩu tạm */
    DB_JOB_LIST_SUBJECTS = 9,   /* Lấy danh mục môn học kèm số câu PRACTICE đã duyệt */
    DB_JOB_START_PRACTICE = 10, /* Bốc câu hỏi APPROVED loại PRACTICE ngẫu nhiên cho phiên luyện tập */
    DB_JOB_SUBMIT_PRACTICE = 11,/* Lưu kết quả luyện tập / auto-submit vào exam_results và lấy giải thích */
    DB_JOB_VIEW_HISTORY = 12,   /* Lấy lịch sử điểm và bài nộp của người dùng */
    DB_JOB_ROOM = 13,
    DB_JOB_EXAM = 14,
    DB_JOB_DASHBOARD = 15
} DbJobType;

/* Công việc đẩy vào hàng đợi để luồng DB xử lý; mang kèm client_fd + generation để đối chiếu khi trả kết quả. */
typedef struct {
    DbJobType type;
    int client_fd;
    uint64_t client_generation;
    uint32_t seq_id;
    uint8_t opcode;
    uint64_t epoch;       /* Mốc phiên bản quản trị lúc gửi job để phát hiện login cũ sau cập nhật/khóa */
    char client_ip[46];
    char actor_name[64];
    char *payload;
    size_t payload_len;
    char room_user_id[37];
    UserRole room_role;
    int online_sessions;
    RoomAudit audit;
    long exam_room;
    char exam_token[33];
} DbJob;

/* Kết quả luồng DB trả về luồng chính qua hàng đợi + self-pipe; luồng DB không bao giờ ghi trực tiếp ra socket. */
typedef struct {
    DbJobType type;
    int client_fd;
    uint64_t client_generation;
    uint32_t seq_id;
    uint8_t opcode;
    uint64_t epoch;
    int ok;
    char client_ip[46];
    char actor_name[64];
    long exam_room;
    char exam_token[33];
    const char *exam_error;
    RoomAudit audit;
    char audit_detail[160];
    int room_finished;
    time_t ready_until;
    char *join_reply;
    size_t join_reply_len;
    char *payload;
    size_t payload_len;
} DbResult;

/* Mở kết nối libpq đơn lẻ tới PostgreSQL/Supabase kèm timeout 5 giây. */
PGconn *db_connect(const char *url);
/* Kiểm tra kết nối và đối chiếu đủ bảng/cột/trigger theo schema v2.0 (--check-db). */
int db_check(const char *url);
/* Tạo tài khoản ADMIN đầu tiên từ CLI cục bộ với mật khẩu ẩn trên terminal (--create-admin). */
int db_create_admin(const char *url, const char *username);
/* Khởi tạo self-pipe và nhóm 4 luồng worker giữ kết nối PGconn riêng. */
DbEngine *db_engine_start(const char *url);
/* Trả về đầu đọc của self-pipe để đưa vào tập readfds của select(). */
int db_engine_notify_fd(const DbEngine *db);
/* Đẩy công việc vào hàng đợi (tự sao chép job->payload nếu khác NULL; hàm gọi vẫn giữ quyền giải phóng buffer gốc). */
int db_engine_submit(DbEngine *db, const DbJob *job);
int db_engine_submit_health(DbEngine *db, int fd, uint64_t generation, uint32_t seq);
/* Gửi bản ghi nhật ký kiểu fire-and-forget (client_fd = -1) vào bảng activity_logs. */
int db_engine_submit_log(DbEngine *db, const char *ip, const char *username,
                         const char *action, const char *result, const char *detail);
/* Lấy 1 kết quả đã xong từ hàng đợi (không chặn); trả về 1 nếu có kết quả, 0 nếu rỗng. */
int db_engine_pop(DbEngine *db, DbResult *result);
/* Giải phóng vùng nhớ payload bên trong DbResult sau khi luồng chính xử lý xong. */
void db_result_clear(DbResult *result);
/* Dừng nhóm luồng DB, thu hồi toàn bộ job/result còn tồn và đóng self-pipe. */
void db_engine_stop(DbEngine *db);
#endif
