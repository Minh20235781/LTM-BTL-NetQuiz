#ifndef NETQUIZ_AUTH_SESSION_H
#define NETQUIZ_AUTH_SESSION_H
#include "protocol.h"
#include <stddef.h>
#include <time.h>

#define MAX_SESSIONS 256

typedef enum { EXAM_IDLE, EXAM_PREPARING, EXAM_ACTIVE, EXAM_SUBMITTED, EXAM_WAIT_ACK, EXAM_SUBMITTING } ExamStatus;

typedef struct {
    int active;
    char token[33];
    char user_id[37];
    char username[33];
    char ip[46];
    char full_name[101];
    UserRole role;
    int must_change_pwd;
    int socket_fd;
    uint64_t socket_gen;
    long room_id;           /* 0 nếu là luyện tập (PRACTICE), > 0 nếu là phòng thi chính thức */
    time_t last_active_time;
    time_t disconnected_at;
    time_t exam_end_at;
    time_t ready_until;
    ExamStatus exam_status;
    int remaining_sec;
    int paused;
    int disconnect_count;
    int duration_sec;
    int total_questions;
    struct ExamPaper *paper;
    long left_room_id;       /* Xác nhận lại nếu mất phản hồi rời sảnh. */
    int pending;
    int saving;
    uint32_t submit_seq;
    const char *submit_reason;
    time_t saved_at;
    char result[80];
    char answers[100];
    int question_ids[100];
    char correct_opts[100];
    int dirty;
} UserSession;

/* Bảng quản lý phiên hoạt động trong RAM (chỉ luồng chính truy cập nên không cần mutex). */
typedef struct {
    UserSession items[MAX_SESSIONS];
    int restored;
    int restoring;
    time_t next_cutoff;
    int expiring;
} SessionRegistry;

int auth_can_execute(uint8_t opcode, UserRole role);
int auth_username_valid(const char *username);
int auth_password_valid(const char *password);
int auth_fullname_valid(const char *fullname, char *trimmed_out, size_t capacity);
/* Kiểm tra khóa tài khoản khi sai mật khẩu: bảo vệ ADMIN đang ACTIVE cuối cùng không bị tự khóa. */
int auth_should_lock_on_failure(UserRole role, int failed_attempts_after, int active_admins);
/*
 * Kiểm tra truy cập 2 lớp cho mỗi gói tin đến:
 * - Lớp 1: opcode + vai trò (trả PERMISSION_DENIED nếu trái quyền hoặc opcode lạ).
 * - Lớp 2: trạng thái phiên + token + ngữ cảnh thi/luyện tập (trả INVALID_STATE hoặc PERMISSION_DENIED).
 * Trả về 0 nếu hợp lệ, -1 nếu bị từ chối (gán err_code).
 */
int auth_check_request(uint8_t opcode, const UserSession *sess,
                       const char *payload_token, const char **err_code);

/* Quản lý danh sách phiên trên luồng chính: cấp token, tra cứu và thu hồi phiên. */
void session_registry_init(SessionRegistry *reg);
UserSession *session_registry_create(SessionRegistry *reg, const char *user_id,
                                     const char *username, const char *full_name,
                                     UserRole role, int must_change_pwd,
                                     int fd, uint64_t gen, time_t now,
                                     char token_out[33]);
/* Khôi phục nạp lại slot phiên từ snapshot hoặc kiểm tra phiên rảnh quá hạn. */
UserSession *session_registry_restore(SessionRegistry *reg, const char *token,
                                      const char *user_id, const char *username,
                                      const char *full_name, UserRole role,
                                      long room_id, int remaining_sec,
                                      int disconnect_count, const int *question_ids,
                                      const char *answers, const char *correct_opts,
                                      int total_questions, time_t now);
UserSession *session_registry_find_by_fd(SessionRegistry *reg, int fd, uint64_t gen);
UserSession *session_registry_find_by_token(SessionRegistry *reg, const char *token);
int session_registry_is_user_online(const SessionRegistry *reg, const char *user_id);
/* Thu hồi mọi phiên của user_id; trả về số kết nối đang mở cần đóng qua fds_out/gens_out. */
size_t session_registry_revoke_user(SessionRegistry *reg, const char *user_id,
                                    int *fds_out, uint64_t *gens_out, size_t max_out);
void session_registry_remove(SessionRegistry *reg, UserSession *session);
void session_registry_remove_by_fd(SessionRegistry *reg, int fd, uint64_t gen);
int session_update_answer(UserSession *session, int q_index_1based, char option);
int session_grade_answers(const UserSession *session, int *correct_out);

/* Main-thread helpers; timestamps are supplied by the caller for deterministic behavior. */
int session_remaining(const UserSession *session, time_t now);
int session_autosubmit_due(const UserSession *session, time_t now);
/* freeze: -1 invalid state, 0 paused, 1 caller must AUTO_SUBMIT. */
int session_freeze(UserSession *session, time_t now);
/* resume returns remaining seconds, or -1 for expired/invalid sessions. */
int session_resume(UserSession *session, int new_fd, time_t now);
#endif
