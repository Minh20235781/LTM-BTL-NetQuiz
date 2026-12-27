#include "question_bank.h"
#include "question.h"
#include "room_rpc.h"
#include <stdio.h>
#include <string.h>

static int required(const char *s, size_t max_bytes) {
    return s[strspn(s, " \t\r\n")] != 0 && strlen(s) <= max_bytes;
}

static int number(const char *s, size_t max_digits) {
    return *s && strlen(s) <= max_digits && strspn(s, "0123456789") == strlen(s);
}

/* Các lệnh ghi dùng RETURNING để biết chính xác dòng nào vừa thay đổi.
 * Nếu có 2 người cùng duyệt, chỉ UPDATE đầu tiên còn khớp trạng thái chờ. */
static void saved(DbResult *out, PGresult *rows, const char *action, const char *empty_error) {
    if (PQresultStatus(rows) != PGRES_TUPLES_OK) {
        rpc_error(out, "DB_ERROR");
    } else if (PQntuples(rows) == 0) {
        rpc_error(out, empty_error);
    } else {
        snprintf(out->audit_detail, sizeof(out->audit_detail), "%s target=%s",
                 action, PQgetvalue(rows, 0, 0));
        rpc_rows(out, RES_SAVED, rows);
    }
    PQclear(rows);
}

static void list_subjects(PGconn *conn, const DbJob *job, DbResult *out, const char *offset) {
    const char *params[] = {job->room_role == ROLE_ADMIN ? "true" : "false", offset};
    PGresult *rows = PQexecParams(conn,
        "SELECT code,name,hidden FROM public.subjects WHERE $1::boolean OR NOT hidden"
        " ORDER BY code LIMIT 50 OFFSET $2::int", 2, NULL, params, NULL, NULL, 0);
    rpc_rows(out, RES_LIST_SUBJECTS, rows);
    PQclear(rows);
}

static void save_subject(PGconn *conn, DbResult *out, const char **f) {
    /* action, code, name. Mã môn là khóa ngoại nên chỉ đổi tên hoặc ẩn/hiện. */
    if (!required(f[1], 32) || strspn(f[1], "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") != strlen(f[1]) ||
        ((!strcmp(f[0], "ADD") || !strcmp(f[0], "RENAME")) && !required(f[2], 300))) {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    PGresult *rows;
    if (!strcmp(f[0], "ADD")) {
        rows = PQexecParams(conn, "INSERT INTO public.subjects(code,name) VALUES ($1,$2)"
            " ON CONFLICT(code) DO NOTHING RETURNING code", 2, NULL, f + 1, NULL, NULL, 0);
        saved(out, rows, "ADD", "SUBJECT_EXISTS");
        return;
    }
    if (!strcmp(f[0], "RENAME")) {
        rows = PQexecParams(conn, "UPDATE public.subjects SET name=$2 WHERE code=$1 RETURNING code",
                            2, NULL, f + 1, NULL, NULL, 0);
    } else if (!strcmp(f[0], "HIDE") || !strcmp(f[0], "SHOW")) {
        rows = PQexecParams(conn, "UPDATE public.subjects SET hidden=($1='HIDE') WHERE code=$2 RETURNING code",
                            2, NULL, f, NULL, NULL, 0);
    } else {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    saved(out, rows, f[0], "UNKNOWN_SUBJECT");
}

static void list_questions(PGconn *conn, const DbJob *job, DbResult *out, const char **f) {
    const char *params[] = {job->room_user_id, job->room_role == ROLE_ADMIN ? "true" : "false",
                            f[0], f[1], f[2], f[3], f[4], f[5]};
    /* Lọc phạm vi trên server trước khi áp dụng bộ lọc từ giao diện. */
    PGresult *rows = PQexecParams(conn,
        "SELECT q.id,q.subject_code,q.topic,q.difficulty,q.usage_type,q.content,"
        " q.opt_a,q.opt_b,q.opt_c,q.opt_d,q.correct_opt,q.explanation,q.status,q.review_note,u.username"
        " FROM public.questions q JOIN public.users u ON u.id=q.created_by"
        " WHERE ($2::boolean OR q.created_by=$1::uuid OR q.status='APPROVED')"
        " AND ($3='' OR q.subject_code=$3) AND ($4='' OR strpos(lower(q.topic),lower($4))>0)"
        " AND ($5='' OR q.difficulty::text=$5) AND ($6='' OR q.usage_type=$6)"
        " AND ($7='' OR q.status=$7) ORDER BY q.id DESC LIMIT 5 OFFSET $8::int",
        8, NULL, params, NULL, NULL, 0);
    rpc_rows(out, RES_LIST_QUESTIONS, rows);
    PQclear(rows);
}

static void save_draft(PGconn *conn, const DbJob *job, DbResult *out, const char **f, const char *id) {
    /* Môn, chủ đề, độ khó, loại, nội dung, A-D, đáp án đúng, giải thích. */
    if (!required(f[0], 32) || !required(f[1], 300) || strlen(f[2]) != 1 || !strchr("123", f[2][0]) ||
        (strcmp(f[3], "EXAM") && strcmp(f[3], "PRACTICE")) || !required(f[4], 1200) ||
        !required(f[5], 400) || !required(f[6], 400) || !required(f[7], 400) || !required(f[8], 400) ||
        strlen(f[9]) != 1 || !strchr("ABCD", f[9][0]) || strlen(f[10]) > 1200) {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    const char *params[] = {f[0],f[1],f[2],f[3],f[4],f[5],f[6],f[7],f[8],f[9],f[10], job->room_user_id, id};
    if (!id) {
        PGresult *rows = PQexecParams(conn,
            "INSERT INTO public.questions(subject_code,topic,difficulty,usage_type,content,"
            " opt_a,opt_b,opt_c,opt_d,correct_opt,explanation,created_by)"
            " SELECT code,$2,$3::smallint,$4,$5,$6,$7,$8,$9,$10,$11,$12::uuid"
            " FROM public.subjects WHERE code=$1 AND NOT hidden RETURNING id",
            12, NULL, params, NULL, NULL, 0);
        saved(out, rows, "DRAFT", "UNKNOWN_SUBJECT");
    } else {
        PGresult *rows = PQexecParams(conn,
            "UPDATE public.questions SET subject_code=$1,topic=$2,difficulty=$3::smallint,usage_type=$4,"
            " content=$5,opt_a=$6,opt_b=$7,opt_c=$8,opt_d=$9,correct_opt=$10,explanation=$11"
            " WHERE id=$13::bigint AND created_by=$12::uuid AND status='DRAFT'"
            " AND EXISTS (SELECT 1 FROM public.subjects WHERE code=$1 AND NOT hidden) RETURNING id",
            13, NULL, params, NULL, NULL, 0);
        saved(out, rows, "EDIT", "INVALID_STATE");
    }
}

static void submit_review(PGconn *conn, const DbJob *job, DbResult *out, const char *id) {
    const char *params[] = {id, job->room_user_id};
    PGresult *rows = PQexecParams(conn,
        "UPDATE public.questions q SET status='UNDER_REVIEW', review_note=NULL"
        " WHERE q.id=$1::bigint AND q.created_by=$2::uuid AND q.status='DRAFT'"
        " AND EXISTS (SELECT 1 FROM public.subjects WHERE code=q.subject_code AND NOT hidden) RETURNING id",
        2, NULL, params, NULL, NULL, 0);
    saved(out, rows, "UNDER_REVIEW", "INVALID_STATE");
}

static void review(PGconn *conn, const DbJob *job, DbResult *out, const char **f) {
    PGresult *rows;
    if (!strcmp(f[1], "APPROVED")) {
        const char *params[] = {f[0], job->room_user_id};
        rows = PQexecParams(conn,
            "UPDATE public.questions SET status='APPROVED',approved_by=$2::uuid,"
            " approved_at=now(),review_note=NULL WHERE id=$1::bigint AND status='UNDER_REVIEW'"
            " AND created_by<>$2::uuid RETURNING id", 2, NULL, params, NULL, NULL, 0);
    } else if (!strcmp(f[1], "REJECTED") && required(f[2], 600)) {
        const char *params[] = {f[0], f[2], job->room_user_id};
        rows = PQexecParams(conn,
            "UPDATE public.questions SET status='DRAFT',review_note=$2,approved_by=NULL,approved_at=NULL"
            " WHERE id=$1::bigint AND status='UNDER_REVIEW' AND created_by<>$3::uuid RETURNING id",
            3, NULL, params, NULL, NULL, 0);
    } else {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    saved(out, rows, f[1], "INVALID_STATE");
}

static void import_questions(PGconn *conn, const DbJob *job, DbResult *out, const char **f, size_t n) {
    const char *params[1 + Q_BATCH * Q_FIELDS] = {job->room_user_id};
    memcpy(params + 1, f + 1, (n - 1) * sizeof(*f));
    char sql[16384];
    size_t used = snprintf(sql, sizeof(sql),
        "INSERT INTO public.questions(created_by,status,subject_code,topic,difficulty,usage_type,"
        " content,opt_a,opt_b,opt_c,opt_d,correct_opt,explanation)"
        " SELECT $1::uuid,'UNDER_REVIEW',"
        " (SELECT code FROM public.subjects WHERE code=q.subject AND NOT hidden),"
        " q.topic,q.level::smallint,q.usage,q.content,q.a,q.b,q.c,q.d,q.answer,q.explanation FROM (VALUES ");
    for (size_t i = 1; i < n; i += Q_FIELDS) {
        if (!question_valid(f + i)) {
            rpc_error(out, "INVALID_PAYLOAD");
            return;
        }
        int written = snprintf(sql + used, sizeof(sql) - used,
            "%s($%zu::text,$%zu,$%zu,$%zu,$%zu,$%zu,$%zu,$%zu,$%zu,$%zu,$%zu)",
            i == 1 ? "" : ",", i+1,i+2,i+3,i+4,i+5,i+6,i+7,i+8,i+9,i+10,i+11);
        if (written < 0 || (size_t)written >= sizeof(sql) - used) {
            rpc_error(out, "DB_ERROR");
            return;
        }
        used += (size_t)written;
    }
    snprintf(sql + used, sizeof(sql) - used,
        ") q(subject,topic,level,usage,content,a,b,c,d,answer,explanation) RETURNING id");
    PGresult *rows = PQexecParams(conn, sql, (int)n, NULL, params, NULL, NULL, 0);
    const char *state = PQresultErrorField(rows, PG_DIAG_SQLSTATE);
    if (state && !strcmp(state, "23502")) {
        PQclear(rows);
        rpc_error(out, "UNKNOWN_SUBJECT");
        return;
    }
    saved(out, rows, "IMPORT", "INVALID_STATE");
}

void question_bank_run(PGconn *conn, const DbJob *job, DbResult *out, const char **f, size_t n) {
    switch (job->opcode) {
    case REQ_LIST_SUBJECTS:
        if (n == 1 && number(f[0], 9)) {
            list_subjects(conn, job, out, f[0]);
            return;
        }
        break;
    case REQ_ADM_SAVE_SUBJECT:
        if (n == 3) {
            save_subject(conn, out, f);
            return;
        }
        break;
    case REQ_LIST_QUESTIONS:
        if (n == 6 && number(f[5], 9)) {
            list_questions(conn, job, out, f);
            return;
        }
        break;
    case REQ_ADD_QUESTION:
        if (n > 1 && n <= 1 + Q_BATCH * Q_FIELDS && (n - 1) % Q_FIELDS == 0 && !strcmp(f[0], "SEND")) {
            import_questions(conn, job, out, f, n);
            return;
        }
        if (n == 11) {
            save_draft(conn, job, out, f, NULL);
            return;
        }
        break;
    case REQ_EDIT_QUESTION:
        if (n == 12 && number(f[0], 19)) {
            save_draft(conn, job, out, f + 1, f[0]);
            return;
        }
        break;
    case REQ_SUBMIT_REVIEW:
        if (n == 1 && number(f[0], 19)) {
            submit_review(conn, job, out, f[0]);
            return;
        }
        break;
    case REQ_REVIEW_QUES:
        if (n == 1 && !strcmp(f[0], "APPROVE_ALL")) {
            const char *params[] = {job->room_user_id};
            PGresult *rows = PQexecParams(conn,
                "WITH approved AS (UPDATE public.questions SET status='APPROVED',approved_by=$1::uuid,"
                " approved_at=now(),review_note=NULL WHERE status='UNDER_REVIEW' AND created_by<>$1::uuid"
                " RETURNING id) SELECT count(*) FROM approved", 1, NULL, params, NULL, NULL, 0);
            saved(out, rows, "APPROVE_ALL", "INVALID_STATE");
            return;
        }
        if (n == 3 && number(f[0], 19)) {
            review(conn, job, out, f);
            return;
        }
        break;
    }
    rpc_error(out, "INVALID_PAYLOAD");
}
