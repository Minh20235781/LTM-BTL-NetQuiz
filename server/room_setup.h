#ifndef NETQUIZ_ROOM_SETUP_H
#define NETQUIZ_ROOM_SETUP_H

#include <libpq-fe.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    ROOM_SETUP_OK,
    ROOM_SETUP_INVALID_INPUT,
    ROOM_SETUP_PERMISSION_DENIED,
    ROOM_SETUP_UNKNOWN_SUBJECT,
    ROOM_SETUP_NOT_ENOUGH_QUESTIONS,
    ROOM_SETUP_INVALID_STATE,
    ROOM_SETUP_INVALID_STUDENTS,
    ROOM_SETUP_DB_ERROR
} RoomSetupStatus;

typedef struct {
    const char *name;
    const char *subject_code;
    int questions, minutes;
    int easy, medium, hard;
} RoomSetupConfig;

typedef struct {
    int64_t id;
    char code[37];
    /* Khi thiếu câu, trả về số câu hiện có theo từng mức độ. */
    int available_easy, available_medium, available_hard;
} RoomSetupCreated;

/*
 * Gọi từ DB worker với kết nối riêng đang ngoài giao dịch.
 * teacher_id lấy từ phiên đã xác thực. Module kiểm tra lại vai trò/trạng thái trong DB.
 */
RoomSetupStatus room_setup_create(PGconn *conn, const char *teacher_id,
                                 const RoomSetupConfig *config, RoomSetupCreated *created);

/* Tìm theo username/họ tên, sắp theo username. Khi OK, caller PQclear(*students). */
RoomSetupStatus room_setup_list_students(PGconn *conn, const char *teacher_id,
                                        const char *search, int limit, int offset,
                                        PGresult **students);

/* Lưu toàn bộ danh sách được chọn. count == 0 nghĩa là gỡ hết thí sinh. */
RoomSetupStatus room_setup_assign(PGconn *conn, const char *teacher_id, int64_t room_id,
                                 const char *const *usernames, size_t count);

#endif
