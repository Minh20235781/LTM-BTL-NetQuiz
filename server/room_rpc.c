#include "room_rpc.h"
#include "room_setup.h"
#include "exam_manager.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int64_t number(const char *value, int64_t maximum) {
    if (!value || !*value || strspn(value, "0123456789") != strlen(value)) return -1;
    uintmax_t parsed = strtoumax(value, NULL, 10);
    return parsed <= (uintmax_t)maximum ? (int64_t)parsed : -1;
}

void rpc_error(DbResult *result, const char *code) {
    result->payload = strdup(code);
    if (!result->payload) return;
    result->opcode = RES_ERROR;
    result->payload_len = strlen(code);
    result->ok = 1;
}

static void room_reply(DbResult *result, uint8_t opcode, const char *const *fields, size_t count) {
    char buffer[MAX_PAYLOAD_SIZE + 1];
    size_t length;
    if (protocol_pack_fields(buffer, sizeof(buffer), fields, count, &length)) {
        rpc_error(result, "RESPONSE_TOO_LARGE");
        return;
    }
    result->payload = strdup(buffer);
    if (!result->payload) return;
    result->opcode = opcode;
    result->payload_len = length;
    result->ok = 1;
}

void rpc_rows(DbResult *result, uint8_t opcode, PGresult *rows) {
    enum { CAPACITY = 12 * 50 };
    const char *fields[CAPACITY];
    size_t count = 0;
    if (PQresultStatus(rows) != PGRES_TUPLES_OK) {
        rpc_error(result, "DB_ERROR");
        return;
    }
    char total[16];
    if (opcode == RES_LIST_QUESTIONS) {
        snprintf(total, sizeof(total), "%d", PQntuples(rows));
        fields[count++] = total;
    }
    for (int row = 0; row < PQntuples(rows); ++row) {
        for (int column = 0; column < PQnfields(rows); ++column) {
            if (count == CAPACITY) {
                rpc_error(result, "RESPONSE_TOO_LARGE");
                return;
            }
            fields[count++] = PQgetvalue(rows, row, column);
        }
    }
    room_reply(result, opcode, fields, count);
}

static const char *role_name(UserRole role) {
    switch (role) {
    case ROLE_ADMIN: return "ADMIN";
    case ROLE_TEACHER: return "TEACHER";
    case ROLE_STUDENT: return "STUDENT";
    default: return "";
    }
}

static void load_rooms(PGconn *conn, const DbJob *job, DbResult *result, const char *page) {
    if (!strcmp(page, "SUBJECTS") && job->room_role == ROLE_TEACHER) {
        result->audit.action = "LIST_SUBJECTS";
        PGresult *subjects = PQexec(conn, "SELECT code, name FROM public.subjects WHERE NOT hidden ORDER BY name, code");
        snprintf(result->audit_detail, sizeof(result->audit_detail), "subjects=%d", PQntuples(subjects));
        rpc_rows(result, RES_LIST_ROOMS, subjects);
        PQclear(subjects);
        return;
    }
    if (number(page, INT_MAX) < 0) {
        rpc_error(result, "INVALID_PAYLOAD");
        return;
    }
    const char *params[] = {job->room_user_id, page, role_name(job->room_role)};
    /* ID và vai trò lấy từ phiên. Không đưa danh sách thí sinh vào phản hồi STUDENT. */
    PGresult *rows = PQexecParams(conn,
        "SELECT r.id, r.name, s.name, r.num_questions, r.duration_min, r.easy_count, r.med_count,"
        " r.hard_count, r.status, CASE WHEN viewer.role <> 'STUDENT' THEN"
        " COALESCE((SELECT string_agg(u.username, ',' ORDER BY u.username)"
        " FROM public.room_participants p JOIN public.users u ON u.id = p.user_id"
        " WHERE p.room_id = r.id), '') ELSE '' END, owner.full_name,"
        " CASE WHEN viewer.role='STUDENT' AND r.status='RUNNING' AND r.closed_by IS NULL"
        " AND clock_timestamp() < " EXAM_CUTOFF_SQL
        " AND NOT EXISTS(SELECT 1 FROM public.exam_results e WHERE e.room_id=r.id AND e.user_id=viewer.id)"
        " AND NOT EXISTS(SELECT 1 FROM public.exam_session_snapshots x WHERE x.room_id=r.id AND x.user_id=viewer.id)"
        " THEN 'OPEN' WHEN viewer.role='ADMIN' THEN"
        " (SELECT count(*)::text FROM public.exam_results e WHERE e.room_id=r.id) ELSE '0' END"
        " FROM public.exam_rooms r JOIN public.subjects s ON s.code = r.subject_code"
        " JOIN public.users owner ON owner.id = r.created_by"
        " JOIN public.users viewer ON viewer.id = $1::uuid AND viewer.role = $3 AND viewer.status = 'ACTIVE'"
        " AND NOT viewer.must_change_pwd"
        " WHERE viewer.role = 'ADMIN' OR (viewer.role = 'TEACHER' AND r.created_by = viewer.id)"
        " OR (viewer.role = 'STUDENT' AND EXISTS (SELECT 1 FROM public.room_participants p"
        " WHERE p.room_id = r.id AND p.user_id = viewer.id))"
        " ORDER BY r.id DESC LIMIT 50 OFFSET $2::int",
        3, NULL, params, NULL, NULL, 0);
    const char *scope = job->room_role == ROLE_ADMIN ? "ALL" :
                        job->room_role == ROLE_TEACHER ? "OWNED" : "ASSIGNED";
    snprintf(result->audit_detail, sizeof(result->audit_detail), "scope=%s offset=%d rooms=%d",
             scope, (int)number(page, INT_MAX), PQntuples(rows));
    rpc_rows(result, RES_LIST_ROOMS, rows);
    PQclear(rows);
}

static const char *setup_error(RoomSetupStatus status) {
    switch (status) {
    case ROOM_SETUP_INVALID_INPUT: return "INVALID_PAYLOAD";
    case ROOM_SETUP_PERMISSION_DENIED: return "PERMISSION_DENIED";
    case ROOM_SETUP_UNKNOWN_SUBJECT: return "UNKNOWN_SUBJECT";
    case ROOM_SETUP_NOT_ENOUGH_QUESTIONS: return "NOT_ENOUGH_QUESTIONS";
    case ROOM_SETUP_INVALID_STATE: return "INVALID_STATE";
    case ROOM_SETUP_INVALID_STUDENTS: return "INVALID_STUDENTS";
    default: return "DB_ERROR";
    }
}

static void load_results(PGconn *conn, const DbJob *job, DbResult *result, const char *room, const char *offset) {
    const char *params[] = {job->room_user_id, role_name(job->room_role), room, offset};
    PGresult *rows = PQexecParams(conn,
        "SELECT r.id,r.name,u.username,to_char(e.submitted_at AT TIME ZONE 'Asia/Ho_Chi_Minh','YYYY-MM-DD'),"
        " e.correct_count,e.total_questions,e.score,e.time_taken_sec"
        " FROM public.exam_results e JOIN public.exam_rooms r ON r.id=e.room_id"
        " JOIN public.users u ON u.id=e.user_id"
        " JOIN public.users viewer ON viewer.id=$1::uuid AND viewer.role=$2 AND viewer.status='ACTIVE'"
        " AND NOT viewer.must_change_pwd"
        " WHERE r.id=$3::bigint"
        " AND (viewer.role='ADMIN' OR (viewer.role='TEACHER' AND r.created_by=viewer.id)"
        " OR (viewer.role='STUDENT' AND viewer.id=e.user_id AND r.status='FINISHED'))"
        " ORDER BY e.id LIMIT 50 OFFSET $4::int", 4, NULL, params, NULL, NULL, 0);
    rpc_rows(result, RES_VIEW_RESULTS, rows);
    PQclear(rows);
}

void room_rpc_run(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[MAX_PAYLOAD_SIZE + 1];
    const char *fields[MAX_PAYLOAD_SIZE / 4 + 1];
    size_t count;
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), fields,
                               sizeof(fields) / sizeof(fields[0]), &count)) {
        rpc_error(result, "INVALID_PAYLOAD");
        return;
    }
    RoomSetupStatus status = ROOM_SETUP_INVALID_INPUT;
    if (job->opcode == REQ_VIEW_RESULTS && (count == 1 || count == 2) &&
        number(fields[0], INT64_MAX) > 0 && (count == 1 || number(fields[1], INT_MAX) >= 0)) {
        load_results(conn, job, result, fields[0], count == 2 ? fields[1] : "0");
        return;
    }
    if (job->opcode == REQ_LIST_ROOMS && count == 1) {
        load_rooms(conn, job, result, fields[0]);
        return;
    }
    if (job->opcode == REQ_CREATE_ROOM && count == 7) {
        RoomSetupConfig config = {fields[0], fields[1],
            (int)number(fields[2], INT_MAX), (int)number(fields[3], INT_MAX),
            (int)number(fields[4], INT_MAX), (int)number(fields[5], INT_MAX), (int)number(fields[6], INT_MAX)};
        RoomSetupCreated created;
        status = room_setup_create(conn, job->room_user_id, &config, &created);
        if (status == ROOM_SETUP_NOT_ENOUGH_QUESTIONS) {
            char message[96];
            snprintf(message, sizeof(message), "NOT_ENOUGH_QUESTIONS|%d|%d|%d",
                     created.available_easy, created.available_medium, created.available_hard);
            rpc_error(result, message);
            return;
        }
        if (status == ROOM_SETUP_OK) {
            result->audit.room_id = created.id;
            snprintf(result->audit_detail, sizeof(result->audit_detail),
                     "state=WAITING questions=%d minutes=%d easy=%d medium=%d hard=%d",
                     config.questions, config.minutes, config.easy, config.medium, config.hard);
            char id[24];
            snprintf(id, sizeof(id), "%" PRId64, created.id);
            const char *reply[] = {id, created.code};
            room_reply(result, RES_CREATE_ROOM, reply, 2);
        }
    } else if (job->opcode == REQ_LIST_STUDENTS && count == 2) {
        PGresult *students;
        status = room_setup_list_students(conn, job->room_user_id, fields[0], 50,
                                          (int)number(fields[1], INT_MAX), &students);
        if (status == ROOM_SETUP_OK) {
            snprintf(result->audit_detail, sizeof(result->audit_detail), "scope=ACTIVE_STUDENT students=%d",
                     PQntuples(students));
            rpc_rows(result, RES_LIST_STUDENTS, students);
            PQclear(students);
        }
    } else if (job->opcode == REQ_ASSIGN_STUDENTS) {
        result->audit.room_id = number(fields[0], LONG_MAX);
        snprintf(result->audit_detail, sizeof(result->audit_detail), "scope=OWNED assigned=%zu", count - 1);
        status = room_setup_assign(conn, job->room_user_id, number(fields[0], INT64_MAX),
                                   fields + 1, count - 1);
        if (status == ROOM_SETUP_OK) room_reply(result, RES_ASSIGN_STUDENTS, NULL, 0);
    }
    if (status != ROOM_SETUP_OK) rpc_error(result, setup_error(status));
}
