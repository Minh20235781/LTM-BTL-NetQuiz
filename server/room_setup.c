#include "room_setup.h"
#include "auth_session.h"
#include "exam_manager.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Giới hạn hiện tại của màn hình tạo phòng và bộ nhớ bài thi của UserSession. */
#define ROOM_SETUP_MAX_QUESTIONS 100

static int db_command(PGconn *conn, const char *sql) {
    PGresult *result = PQexec(conn, sql);
    int ok = PQresultStatus(result) == PGRES_COMMAND_OK;
    PQclear(result);
    return ok;
}

static RoomSetupStatus finish_transaction(PGconn *conn, RoomSetupStatus status) {
    if (status == ROOM_SETUP_OK) {
        return db_command(conn, "COMMIT") ? ROOM_SETUP_OK : ROOM_SETUP_DB_ERROR;
    }
    return db_command(conn, "ROLLBACK") ? status : ROOM_SETUP_DB_ERROR;
}

/* Giữ khóa chia sẻ đến khi giao dịch kết thúc để vai trò không đổi giữa chừng. */
static RoomSetupStatus check_teacher(PGconn *conn, const char *teacher_id) {
    PGresult *result = PQexecParams(conn,
        "SELECT 1 FROM public.users WHERE id = $1::uuid"
        " AND role = 'TEACHER' AND status = 'ACTIVE' AND NOT must_change_pwd FOR SHARE",
        1, NULL, &teacher_id, NULL, NULL, 0);
    RoomSetupStatus status = ROOM_SETUP_DB_ERROR;
    if (PQresultStatus(result) == PGRES_TUPLES_OK) {
        status = PQntuples(result) == 1 ? ROOM_SETUP_OK : ROOM_SETUP_PERMISSION_DENIED;
    }
    PQclear(result);
    return status;
}

RoomSetupStatus room_setup_create(PGconn *conn, const char *teacher_id,
                                 const RoomSetupConfig *config, RoomSetupCreated *created) {
    if (!conn || !teacher_id || !config || !created || !config->name || !config->subject_code ||
        config->name[strspn(config->name, " \t\r\n")] == '\0' ||
        !*config->subject_code ||
        config->questions > ROOM_SETUP_MAX_QUESTIONS ||
        !exam_config_valid(config->questions, config->minutes, config->easy, config->medium, config->hard)) {
        return ROOM_SETUP_INVALID_INPUT;
    }
    if (!db_command(conn, "BEGIN")) return ROOM_SETUP_DB_ERROR;
    RoomSetupStatus status = check_teacher(conn, teacher_id);
    if (status != ROOM_SETUP_OK) return finish_transaction(conn, status);

    char questions[16], minutes[16], easy[16], medium[16], hard[16];
    snprintf(questions, sizeof(questions), "%d", config->questions);
    snprintf(minutes, sizeof(minutes), "%d", config->minutes);
    snprintf(easy, sizeof(easy), "%d", config->easy);
    snprintf(medium, sizeof(medium), "%d", config->medium);
    snprintf(hard, sizeof(hard), "%d", config->hard);
    const char *params[] = {teacher_id, config->name, config->subject_code, questions, minutes,
                            easy, medium, hard};

    /* Đếm và tạo trong cùng một câu SQL để dùng cùng ảnh chụp dữ liệu. */
    PGresult *result = PQexecParams(conn,
        "WITH bank AS ("
        " SELECT count(*) FILTER (WHERE difficulty = 1) AS easy,"
        "        count(*) FILTER (WHERE difficulty = 2) AS medium,"
        "        count(*) FILTER (WHERE difficulty = 3) AS hard"
        " FROM public.questions WHERE subject_code = $3 AND usage_type = 'EXAM' AND status = 'APPROVED'"
        "), subject AS (SELECT code FROM public.subjects WHERE code = $3 AND NOT hidden), created AS ("
        " INSERT INTO public.exam_rooms"
        " (room_code, name, subject_code, num_questions, duration_min, easy_count, med_count, hard_count,"
        "  status, created_by)"
        " SELECT gen_random_uuid()::text, $2, subject.code, $4::int, $5::int, $6::int, $7::int, $8::int,"
        "        'WAITING', $1::uuid"
        " FROM subject CROSS JOIN bank WHERE bank.easy >= $6::int AND bank.medium >= $7::int"
        " AND bank.hard >= $8::int RETURNING id, room_code"
        ") SELECT id, room_code, EXISTS (SELECT 1 FROM subject), bank.easy, bank.medium, bank.hard"
        " FROM bank LEFT JOIN created ON true",
        8, NULL, params, NULL, NULL, 0);

    RoomSetupCreated room = {0};
    status = ROOM_SETUP_DB_ERROR;
    if (PQresultStatus(result) == PGRES_TUPLES_OK && PQntuples(result) == 1) {
        if (PQgetvalue(result, 0, 2)[0] == 'f') {
            status = ROOM_SETUP_UNKNOWN_SUBJECT;
        } else if (PQgetisnull(result, 0, 0)) {
            room.available_easy = atoi(PQgetvalue(result, 0, 3));
            room.available_medium = atoi(PQgetvalue(result, 0, 4));
            room.available_hard = atoi(PQgetvalue(result, 0, 5));
            status = ROOM_SETUP_NOT_ENOUGH_QUESTIONS;
        } else {
            room.id = strtoimax(PQgetvalue(result, 0, 0), NULL, 10);
            snprintf(room.code, sizeof(room.code), "%s", PQgetvalue(result, 0, 1));
            status = ROOM_SETUP_OK;
        }
    }
    PQclear(result);
    status = finish_transaction(conn, status);
    if (status == ROOM_SETUP_OK || status == ROOM_SETUP_NOT_ENOUGH_QUESTIONS) *created = room;
    return status;
}

RoomSetupStatus room_setup_list_students(PGconn *conn, const char *teacher_id,
                                        const char *search, int limit, int offset,
                                        PGresult **students) {
    if (!conn || !teacher_id || !search || !students || limit <= 0 || limit > 100 || offset < 0) {
        return ROOM_SETUP_INVALID_INPUT;
    }
    if (!db_command(conn, "BEGIN")) return ROOM_SETUP_DB_ERROR;
    RoomSetupStatus status = check_teacher(conn, teacher_id);
    if (status != ROOM_SETUP_OK) return finish_transaction(conn, status);

    char limit_text[16], offset_text[16];
    snprintf(limit_text, sizeof(limit_text), "%d", limit);
    snprintf(offset_text, sizeof(offset_text), "%d", offset);
    const char *params[] = {search, limit_text, offset_text};
    PGresult *result = PQexecParams(conn,
        "SELECT username, full_name FROM public.users WHERE role = 'STUDENT' AND status = 'ACTIVE'"
        " AND (strpos(lower(username), lower($1)) > 0 OR strpos(lower(full_name), lower($1)) > 0)"
        " ORDER BY username LIMIT $2::int OFFSET $3::int",
        3, NULL, params, NULL, NULL, 0);
    status = finish_transaction(conn,
        PQresultStatus(result) == PGRES_TUPLES_OK ? ROOM_SETUP_OK : ROOM_SETUP_DB_ERROR);
    if (status == ROOM_SETUP_OK) {
        *students = result;
    } else {
        PQclear(result);
    }
    return status;
}

static RoomSetupStatus lock_waiting_room(PGconn *conn, const char *teacher_id, const char *room_id) {
    const char *params[] = {room_id, teacher_id};
    PGresult *result = PQexecParams(conn,
        "SELECT status FROM public.exam_rooms WHERE id = $1::bigint AND created_by = $2::uuid FOR UPDATE",
        2, NULL, params, NULL, NULL, 0);
    RoomSetupStatus status = ROOM_SETUP_DB_ERROR;
    if (PQresultStatus(result) == PGRES_TUPLES_OK) {
        if (PQntuples(result) == 0) status = ROOM_SETUP_PERMISSION_DENIED;
        else if (strcmp(PQgetvalue(result, 0, 0), "WAITING") != 0) status = ROOM_SETUP_INVALID_STATE;
        else status = ROOM_SETUP_OK;
    }
    PQclear(result);
    return status;
}

static RoomSetupStatus save_students(PGconn *conn, const char *teacher_id, const char *room_id,
                                    const char *list, size_t count) {
    const char *params[] = {list, room_id, teacher_id};

    /* Chèn người mới và giữ nguyên trạng thái của người đã có trong danh sách. */
    PGresult *result = PQexecParams(conn,
        "WITH students AS MATERIALIZED ("
        " SELECT id FROM public.users WHERE username = ANY(string_to_array($1, ','))"
        " AND role = 'STUDENT' AND status = 'ACTIVE' ORDER BY id FOR SHARE"
        "), added AS ("
        " INSERT INTO public.room_participants (room_id, user_id, assigned_by, join_status)"
        " SELECT $2::bigint, id, $3::uuid, 'ASSIGNED' FROM students"
        " ON CONFLICT (room_id, user_id) DO NOTHING"
        ") SELECT count(*) FROM students",
        3, NULL, params, NULL, NULL, 0);
    RoomSetupStatus status = ROOM_SETUP_DB_ERROR;
    if (PQresultStatus(result) == PGRES_TUPLES_OK && PQntuples(result) == 1) {
        /* Trùng username hoặc chứa tài khoản sai thì rollback cả danh sách. */
        status = strtoumax(PQgetvalue(result, 0, 0), NULL, 10) == count
                 ? ROOM_SETUP_OK : ROOM_SETUP_INVALID_STUDENTS;
    }
    PQclear(result);
    if (status != ROOM_SETUP_OK) return status;

    result = PQexecParams(conn,
        "DELETE FROM public.room_participants AS p USING public.users AS u"
        " WHERE p.room_id = $2::bigint AND p.user_id = u.id"
        " AND NOT (u.username = ANY(string_to_array($1, ','))) RETURNING p.join_status",
        2, NULL, params, NULL, NULL, 0);
    status = PQresultStatus(result) == PGRES_TUPLES_OK ? ROOM_SETUP_OK : ROOM_SETUP_DB_ERROR;
    for (int i = 0; status == ROOM_SETUP_OK && i < PQntuples(result); ++i)
        if (!strcmp(PQgetvalue(result, i, 0), "JOINED")) status = ROOM_SETUP_INVALID_STATE;
    PQclear(result);
    return status;
}

RoomSetupStatus room_setup_assign(PGconn *conn, const char *teacher_id, int64_t room_id,
                                 const char *const *usernames, size_t count) {
    if (!conn || !teacher_id || room_id <= 0 || (count && !usernames) || count > (SIZE_MAX - 1) / 33) {
        return ROOM_SETUP_INVALID_INPUT;
    }
    char *list = malloc(count * 33 + 1);
    if (!list) return ROOM_SETUP_DB_ERROR;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *name = usernames[i];
        if (!name || !auth_username_valid(name)) {
            free(list);
            return ROOM_SETUP_INVALID_STUDENTS;
        }
        if (i > 0) list[used++] = ',';
        size_t length = strlen(name);
        memcpy(list + used, name, length);
        used += length;
    }
    list[used] = '\0';

    char room_text[24];
    snprintf(room_text, sizeof(room_text), "%" PRId64, room_id);
    RoomSetupStatus status = ROOM_SETUP_DB_ERROR;
    if (db_command(conn, "BEGIN")) {
        status = check_teacher(conn, teacher_id);
        if (status == ROOM_SETUP_OK) status = lock_waiting_room(conn, teacher_id, room_text);
        if (status == ROOM_SETUP_OK) status = save_students(conn, teacher_id, room_text, list, count);
        status = finish_transaction(conn, status);
    }
    free(list);
    return status;
}
