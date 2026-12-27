#include "room_rpc.h"
#include "room_setup.h"
#include "question.h"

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

static void room_error(DbResult *result, const char *code) {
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
        room_error(result, "RESPONSE_TOO_LARGE");
        return;
    }
    result->payload = strdup(buffer);
    if (!result->payload) return;
    result->opcode = opcode;
    result->payload_len = length;
    result->ok = 1;
}

static void reply_rows(DbResult *result, uint8_t opcode, PGresult *rows) {
    enum { CAPACITY = 12 * 50 };
    const char *fields[CAPACITY];
    size_t count = 0;
    if (PQresultStatus(rows) != PGRES_TUPLES_OK) {
        room_error(result, "DB_ERROR");
        return;
    }
    for (int row = 0; row < PQntuples(rows); ++row) {
        for (int column = 0; column < PQnfields(rows); ++column) {
            if (count == CAPACITY) {
                room_error(result, "RESPONSE_TOO_LARGE");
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
        PGresult *subjects = PQexec(conn, "SELECT code, name FROM public.subjects ORDER BY name, code");
        snprintf(result->audit_detail, sizeof(result->audit_detail), "subjects=%d", PQntuples(subjects));
        reply_rows(result, RES_LIST_ROOMS, subjects);
        PQclear(subjects);
        return;
    }
    if (number(page, INT_MAX) < 0) {
        room_error(result, "INVALID_PAYLOAD");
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
        " (SELECT count(*) FROM public.exam_results e WHERE e.room_id = r.id AND viewer.role = 'ADMIN')"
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
    reply_rows(result, RES_LIST_ROOMS, rows);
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

static void load_results(PGconn *conn, const DbJob *job, DbResult *result, const char *room) {
    const char *params[] = {job->room_user_id, role_name(job->room_role), room};
    PGresult *rows = PQexecParams(conn,
        "SELECT r.id,r.name,u.username,to_char(e.submitted_at,'YYYY-MM-DD'),"
        " e.correct_count,e.total_questions,e.score,e.time_taken_sec"
        " FROM public.exam_results e JOIN public.exam_rooms r ON r.id=e.room_id"
        " JOIN public.users u ON u.id=e.user_id"
        " JOIN public.users viewer ON viewer.id=$1::uuid AND viewer.role=$2 AND viewer.status='ACTIVE'"
        " AND NOT viewer.must_change_pwd"
        " WHERE r.id=$3::bigint"
        " AND (viewer.role='ADMIN' OR (viewer.role='TEACHER' AND r.created_by=viewer.id)"
        " OR (viewer.role='STUDENT' AND viewer.id=e.user_id AND r.status='FINISHED'))"
        " ORDER BY e.submitted_at DESC,e.id DESC LIMIT 50", 3, NULL, params, NULL, NULL, 0);
    reply_rows(result, RES_VIEW_RESULTS, rows);
    PQclear(rows);
}

static void list_questions(PGconn *conn, const DbJob *job, DbResult *result, const char *offset) {
    const char *params[] = {job->room_user_id, role_name(job->room_role), offset};
    PGresult *rows = PQexecParams(conn,
        "SELECT q.subject_code,q.topic,q.difficulty,q.usage_type,q.content,q.opt_a,q.opt_b,"
        " q.opt_c,q.opt_d,q.correct_opt,q.explanation,q.id,q.status,q.review_note,c.username,s.name"
        " FROM public.questions q JOIN public.users c ON c.id=q.created_by"
        " JOIN public.subjects s ON s.code=q.subject_code"
        " JOIN public.users u ON u.id=$1::uuid AND u.role=$2 AND u.status='ACTIVE' AND NOT u.must_change_pwd"
        " WHERE u.role='ADMIN' OR (u.role='TEACHER' AND (q.created_by=u.id OR q.status='APPROVED'))"
        " ORDER BY (q.status='UNDER_REVIEW') DESC,q.id DESC LIMIT 8 OFFSET $3::int",
        3, NULL, params, NULL, NULL, 0);
    reply_rows(result, RES_LIST_QUESTIONS, rows);
    PQclear(rows);
}

static const char *save_questions(PGconn *conn, const DbJob *job, const char **fields, size_t count) {
    if (count < 1 + Q_FIELDS || (count - 1) % Q_FIELDS || count > 1 + Q_FIELDS * Q_BATCH)
        return "INVALID_PAYLOAD";
    int send = !strcmp(fields[0], "SEND");
    int edit = !send && strcmp(fields[0], "0") != 0;
    if (edit && (count != 1 + Q_FIELDS || number(fields[0], INT64_MAX) <= 0))
        return "INVALID_PAYLOAD";
    for (size_t i = 1; i < count; i += Q_FIELDS)
        if (!question_valid(fields + i)) return "INVALID_PAYLOAD";
    const char *params[2 + Q_FIELDS * Q_BATCH] = {job->room_user_id, fields[0]};
    memcpy(params + 2, fields + 1, (count - 1) * sizeof(*fields));
    char insert[16384];
    const char *sql =
        "UPDATE public.questions SET subject_code=$3,topic=$4,difficulty=$5::smallint,usage_type=$6,"
        " content=$7,opt_a=$8,opt_b=$9,opt_c=$10,opt_d=$11,correct_opt=$12,explanation=$13"
        " WHERE id=$2::bigint AND created_by=$1::uuid AND status='DRAFT'"
        " AND EXISTS (SELECT 1 FROM public.users WHERE id=$1::uuid AND role='TEACHER'"
        " AND status='ACTIVE' AND NOT must_change_pwd)";
    if (!edit) {
        size_t used = (size_t)snprintf(insert, sizeof(insert),
            "INSERT INTO public.questions(created_by,status,subject_code,topic,difficulty,usage_type,"
            " content,opt_a,opt_b,opt_c,opt_d,correct_opt,explanation)"
            " SELECT u.id,CASE WHEN $2='SEND' THEN 'UNDER_REVIEW' ELSE 'DRAFT' END,q.*"
            " FROM public.users u CROSS JOIN (VALUES ");
        for (size_t i = 1; i < count; i += Q_FIELDS) {
            int written = snprintf(insert + used, sizeof(insert) - used,
                "%s($%zu::text,$%zu::text,$%zu::smallint,$%zu::text,$%zu::text,$%zu::text,"
                "$%zu::text,$%zu::text,$%zu::text,$%zu::char(1),$%zu::text)",
                i == 1 ? "" : ",", i+2, i+3, i+4, i+5, i+6, i+7, i+8, i+9, i+10, i+11, i+12);
            if (written < 0 || (size_t)written >= sizeof(insert) - used) return "DB_ERROR";
            used += (size_t)written;
        }
        const char *suffix = ") q WHERE u.id=$1::uuid AND u.role='TEACHER' AND u.status='ACTIVE' AND NOT u.must_change_pwd";
        if (strlen(suffix) >= sizeof(insert) - used) return "DB_ERROR";
        strcpy(insert + used, suffix);
        sql = insert;
    }
    PGresult *row = PQexecParams(conn, sql, (int)count + 1, NULL, params, NULL, NULL, 0);
    const char *error = NULL;
    if (PQresultStatus(row) != PGRES_COMMAND_OK) {
        const char *state = PQresultErrorField(row, PG_DIAG_SQLSTATE);
        error = state && !strcmp(state, "23503") ? "UNKNOWN_SUBJECT" : "DB_ERROR";
    } else if (strtoul(PQcmdTuples(row), NULL, 10) != (count - 1) / Q_FIELDS) {
        error = "QUESTION_STATE";
    }
    PQclear(row);
    return error;
}

static const char *review_question(PGconn *conn, const DbJob *job, const char **f, size_t count) {
    int submit = job->opcode == REQ_SUBMIT_REVIEW;
    if (count != (submit ? 1 : 3) || number(f[0], INT64_MAX) <= 0) return "INVALID_PAYLOAD";
    if (!submit && (strlen(f[2]) > 1600 || (strcmp(f[1], "APPROVED") &&
        (strcmp(f[1], "DRAFT") || !f[2][strspn(f[2], " \t\r\n")])))) return "INVALID_PAYLOAD";
    const char *params[] = {job->room_user_id, f[0], submit ? NULL : f[1], submit ? NULL : f[2]};
    const char *sql = submit ?
        "UPDATE public.questions SET status='UNDER_REVIEW',review_note=NULL"
        " WHERE id=$2::bigint AND created_by=$1::uuid AND status='DRAFT'"
        " AND EXISTS (SELECT 1 FROM public.users WHERE id=$1::uuid AND role='TEACHER'"
        " AND status='ACTIVE' AND NOT must_change_pwd)" :
        "UPDATE public.questions SET status=$3,review_note=nullif($4,''),"
        " approved_by=CASE WHEN $3='APPROVED' THEN $1::uuid END,"
        " approved_at=CASE WHEN $3='APPROVED' THEN now() END"
        " WHERE id=$2::bigint AND status='UNDER_REVIEW'"
        " AND EXISTS (SELECT 1 FROM public.users WHERE id=$1::uuid AND role='ADMIN'"
        " AND status='ACTIVE' AND NOT must_change_pwd)";
    PGresult *row = PQexecParams(conn, sql, submit ? 2 : 4, NULL, params, NULL, NULL, 0);
    const char *error = PQresultStatus(row) != PGRES_COMMAND_OK ? "DB_ERROR" :
                        strcmp(PQcmdTuples(row), "1") ? "QUESTION_STATE" : NULL;
    PQclear(row);
    return error;
}

void room_rpc_run(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[MAX_PAYLOAD_SIZE + 1];
    const char *fields[MAX_PAYLOAD_SIZE / 4 + 1];
    size_t count;
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), fields,
                               sizeof(fields) / sizeof(fields[0]), &count)) {
        room_error(result, "INVALID_PAYLOAD");
        return;
    }
    RoomSetupStatus status = ROOM_SETUP_INVALID_INPUT;
    if (job->opcode == REQ_LIST_QUESTIONS && count == 1 && number(fields[0], INT_MAX) >= 0) {
        list_questions(conn, job, result, fields[0]);
        return;
    }
    if (job->opcode == REQ_ADD_QUESTION || job->opcode == REQ_SUBMIT_REVIEW ||
        job->opcode == REQ_REVIEW_QUES) {
        const char *error = job->opcode == REQ_ADD_QUESTION ?
            save_questions(conn, job, fields, count) : review_question(conn, job, fields, count);
        if (error) room_error(result, error);
        else {
            snprintf(result->audit_detail, sizeof(result->audit_detail), "question=%s count=%zu",
                     fields[0], job->opcode == REQ_ADD_QUESTION ? (count - 1) / Q_FIELDS : 1);
            room_reply(result, job->opcode, NULL, 0);
        }
        return;
    }
    if (job->opcode == REQ_VIEW_RESULTS && count == 1 && number(fields[0], INT64_MAX) > 0) {
        load_results(conn, job, result, fields[0]);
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
            room_error(result, message);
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
            reply_rows(result, RES_LIST_STUDENTS, students);
            PQclear(students);
        }
    } else if (job->opcode == REQ_ASSIGN_STUDENTS) {
        result->audit.room_id = number(fields[0], LONG_MAX);
        snprintf(result->audit_detail, sizeof(result->audit_detail), "scope=OWNED assigned=%zu", count - 1);
        status = room_setup_assign(conn, job->room_user_id, number(fields[0], INT64_MAX),
                                   fields + 1, count - 1);
        if (status == ROOM_SETUP_OK) room_reply(result, RES_ASSIGN_STUDENTS, NULL, 0);
    }
    if (status != ROOM_SETUP_OK) room_error(result, setup_error(status));
}
