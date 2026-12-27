#include "dashboard_rpc.h"
#include "room_rpc.h"
#include "question_bank.h"
#include "question.h"
#include <stdio.h>
#include <string.h>

/* Chỉ luồng DB gọi các hàm trong file này. Mọi giá trị từ client đều là tham số SQL. */
static int digits(const char *value, size_t max) {
    return *value && strlen(value) <= max && strspn(value, "0123456789") == strlen(value);
}

static void load_logs(PGconn *conn, DbResult *out, const char **args, size_t count) {
    /* Con trỏ là ID cuối trang trước. Log mới không làm lặp dòng khi bấm xem tiếp. */
    if (count != 6 || !digits(args[5], 19)) {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    if (*args[0] && *args[1] && strcmp(args[0], args[1]) > 0) {
        rpc_error(out, "INVALID_DATE");
        return;
    }
    PGresult *rows = PQexecParams(conn,
        "SELECT id, to_char(ts AT TIME ZONE 'Asia/Ho_Chi_Minh','YYYY-MM-DD HH24:MI:SS'),"
        " username, ip, action, result, detail FROM public.activity_logs"
        " WHERE ($1='' OR ts >= (NULLIF($1,'')::date::timestamp AT TIME ZONE 'Asia/Ho_Chi_Minh'))"
        " AND ($2='' OR ts < ((NULLIF($2,'')::date + 1)::timestamp AT TIME ZONE 'Asia/Ho_Chi_Minh'))"
        " AND ($3='' OR username=$3) AND ($4='' OR action=upper($4)) AND ($5='' OR result=upper($5))"
        " AND ($6::bigint=0 OR id<$6::bigint) ORDER BY id DESC LIMIT 20",
        6, NULL, args, NULL, NULL, 0);
    const char *state = PQresultErrorField(rows, PG_DIAG_SQLSTATE);
    if (state && !strncmp(state, "22", 2)) rpc_error(out, "INVALID_DATE");
    else rpc_rows(out, RES_ADM_VIEW_LOGS, rows);
    PQclear(rows);
}

static void notifications(PGconn *conn, const DbJob *job, DbResult *out, const char **args, size_t count) {
    if (count > 1 || (count && !digits(args[0], 19))) {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    const char *params[] = {job->room_user_id, count ? args[0] : "0"};
    PGresult *rows = PQexecParams(conn,
        "WITH seen AS (UPDATE public.notifications SET read_at=now()"
        " WHERE recipient=$1::uuid AND id<=$2::bigint AND read_at IS NULL RETURNING id)"
        " SELECT id, to_char(created_at AT TIME ZONE 'Asia/Ho_Chi_Minh','DD/MM HH24:MI'), message,"
        " count(*) FILTER (WHERE read_at IS NULL AND id>$2::bigint) OVER ()"
        " FROM public.notifications WHERE recipient=$1::uuid ORDER BY id DESC LIMIT 20",
        2, NULL, params, NULL, NULL, 0);
    rpc_rows(out, RES_NOTIFICATIONS, rows);
    PQclear(rows);
}

static void load_stats(PGconn *conn, const DbJob *job, DbResult *out) {
    char online[16];
    snprintf(online, sizeof(online), "%d", job->online_sessions);
    const char *params[] = {online};
    PGresult *rows = PQexecParams(conn,
        "SELECT count(*) FILTER (WHERE role='ADMIN'), count(*) FILTER (WHERE role='TEACHER'),"
        " count(*) FILTER (WHERE role='STUDENT'), $1::int,"
        " (SELECT count(*) FROM public.exam_rooms WHERE status='RUNNING'),"
        " (SELECT count(*) FROM public.exam_results WHERE (submitted_at AT TIME ZONE 'Asia/Ho_Chi_Minh')::date"
        " = (now() AT TIME ZONE 'Asia/Ho_Chi_Minh')::date),"
        " (SELECT count(*) FROM public.questions WHERE status='UNDER_REVIEW') FROM public.users",
        1, NULL, params, NULL, NULL, 0);
    rpc_rows(out, RES_ADM_STATS, rows);
    PQclear(rows);
}

void dashboard_rpc_run(PGconn *conn, const DbJob *job, DbResult *out) {
    char scratch[MAX_PAYLOAD_SIZE + 1];
    const char *args[1 + Q_BATCH * Q_FIELDS];
    size_t count;
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), args, sizeof(args) / sizeof(*args), &count)) {
        rpc_error(out, "INVALID_PAYLOAD");
        return;
    }
    if (!job->payload_len) count = 0;
    switch (job->opcode) {
    case REQ_NOTIFICATIONS:
        notifications(conn, job, out, args, count);
        break;
    case REQ_ADM_VIEW_LOGS:
        load_logs(conn, out, args, count);
        break;
    case REQ_ADM_STATS:
        if (count) rpc_error(out, "INVALID_PAYLOAD");
        else load_stats(conn, job, out);
        break;
    default:
        question_bank_run(conn, job, out, args, count);
    }
}
