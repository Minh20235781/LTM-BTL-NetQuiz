#include "db_engine.h"
#include "admin_manager.h"
#include "auth_session.h"
#include "protocol.h"
#include "sha256.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define DB_WORKERS 4       /* Số luồng worker DB cố định theo đặc tả mục 3.4 */
#define DB_QUEUE_CAP 128   /* Sức chứa vòng đệm hàng đợi công việc/kết quả */
#define DB_MAX_RETRIES 3   /* Số lần thử nối lại tối đa khi mất kết nối Supabase */

struct DbEngine {
    char *url;
    int pipefd[2];         /* Self-pipe: [0] đưa vào select() ở luồng chính, [1] worker ghi để đánh thức */
    pthread_t workers[DB_WORKERS];
    size_t worker_count;
    pthread_mutex_t lock;
    pthread_cond_t ready;
    pthread_cond_t result_space;
    DbJob jobs[DB_QUEUE_CAP];
    DbResult results[DB_QUEUE_CAP];
    size_t job_head, job_count, result_head, result_count;
    int stopping;
};

static void db_job_clear(DbJob *job) {
    if (!job) return;
    free(job->payload);
    job->payload = NULL;
    job->payload_len = 0;
}

void db_result_clear(DbResult *result) {
    if (!result) return;
    free(result->payload);
    result->payload = NULL;
    result->payload_len = 0;
}

static void sleep_ms(long ms) {
    struct timespec req = {ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&req, &req) < 0 && errno == EINTR) {}
}

PGconn *db_connect(const char *url) {
    if (!url || !*url) return NULL;
    const char *keys[] = { "dbname", "connect_timeout", "application_name", "options", NULL };
    const char *values[] = { url, "5", "netquiz", "-c statement_timeout=5000", NULL };
    PGconn *conn = PQconnectdbParams(keys, values, 1);
    if (!conn || PQstatus(conn) != CONNECTION_OK) {
        /* Do not print conninfo or driver messages which might contain secrets. */
        if (conn) PQfinish(conn);
        return NULL;
    }
    return conn;
}

/* Đảm bảo PGconn sẵn sàng: nếu mất kết nối, thử PQreset()/kết nối lại tối đa 3 lần với thời gian chờ tăng dần. */
static int db_ensure_connected(DbEngine *db, PGconn **conn_ptr) {
    if (*conn_ptr && PQstatus(*conn_ptr) == CONNECTION_OK) return 0;
    for (int attempt = 0; attempt < DB_MAX_RETRIES; ++attempt) {
        pthread_mutex_lock(&db->lock);
        int stopping = db->stopping;
        pthread_mutex_unlock(&db->lock);
        if (stopping) return -1;
        if (*conn_ptr) {
            PQreset(*conn_ptr);
        } else {
            *conn_ptr = db_connect(db->url);
        }
        if (*conn_ptr && PQstatus(*conn_ptr) == CONNECTION_OK) return 0;
        if (attempt + 1 < DB_MAX_RETRIES) sleep_ms(50L << attempt); /* Chờ tăng dần: 50ms, 100ms */
    }
    if (*conn_ptr) {
        PQfinish(*conn_ptr);
        *conn_ptr = NULL;
    }
    return -1;
}

int db_check(const char *url) {
    PGconn *conn = db_connect(url);
    if (!conn) { fprintf(stderr, "DB_ERROR: connection failed; check DATABASE_URL/network/TLS.\n"); return 1; }
    PGresult *r = PQexecParams(conn,
        "SELECT to_regclass('public.users'), to_regclass('public.exam_rooms'), "
        "to_regclass('public.exam_results'), to_regclass('public.exam_session_snapshots')",
        0, NULL, NULL, NULL, NULL, 0);
    int ok = r && PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1;
    for (int i = 0; ok && i < 4; ++i) if (PQgetisnull(r, 0, i)) ok = 0;
    PQclear(r);
    if (ok) {
        r = PQexecParams(conn,
            "SELECT (SELECT count(*) FROM information_schema.columns WHERE table_schema='public' "
            "AND (table_name,column_name) IN (( 'questions','usage_type'),('questions','review_note'),"
            "('room_participants','assigned_by'),('room_participants','assigned_at'),('room_participants','join_status'),"
            "('exam_session_snapshots','remaining_sec'),('exam_session_snapshots','paused'),"
            "('exam_session_snapshots','disconnect_count'),('exam_session_snapshots','option_order'),"
            "('exam_session_snapshots','disconnected_at'))) = 10 "
            "AND EXISTS (SELECT 1 FROM pg_trigger WHERE tgrelid='public.questions'::regclass "
            "AND tgname='trg_question_approver' AND tgenabled <> 'D')",
            0, NULL, NULL, NULL, NULL, 0);
        ok = r && PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1 &&
            !strcmp(PQgetvalue(r, 0, 0), "t");
        PQclear(r);
    }
    printf("Database connection: OK; latest (38-page) schema: %s\n", ok ? "OK" : "MISSING/OUTDATED (see db/schema.sql and migrations)");
    PQfinish(conn);
    return ok ? 0 : 1;
}
int db_create_admin(const char *url, const char *username) {
    if (!auth_username_valid(username)) { fprintf(stderr, "Invalid username (3-32 ASCII letters/digits/_.-).\n"); return 1; }
    struct termios original, hidden;
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &original)) {
        fprintf(stderr, "Use an interactive terminal to enter the password.\n"); return 1;
    }
    hidden = original; hidden.c_lflag &= (tcflag_t)~ECHO;
    char password[256] = {0}, confirm[256] = {0}, salt[17], hash[65];
    sigset_t blocked, previous;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT); sigaddset(&blocked, SIGTERM);
    sigaddset(&blocked, SIGHUP); sigaddset(&blocked, SIGTSTP);
    if (sigprocmask(SIG_BLOCK, &blocked, &previous)) return 1;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden)) {
        sigprocmask(SIG_SETMASK, &previous, NULL); return 1;
    }
    fprintf(stderr, "Temporary password (8-128 characters): "); fflush(stderr);
    int ok = fgets(password, sizeof(password), stdin) != NULL;
    fprintf(stderr, "\nConfirm password: "); fflush(stderr);
    ok = fgets(confirm, sizeof(confirm), stdin) != NULL && ok;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
    /* Restore terminal echo before delivering any pending termination signal. */
    sigprocmask(SIG_SETMASK, &previous, NULL);
    fprintf(stderr, "\n");
    password[strcspn(password, "\r\n")] = '\0';
    confirm[strcspn(confirm, "\r\n")] = '\0';
    ok = ok && strlen(password) >= 8 && strlen(password) <= 128 && secure_equal(password, confirm);
    if (!ok || random_hex(8, salt, sizeof(salt)) || password_hash(password, salt, hash)) {
        OPENSSL_cleanse(password, sizeof(password)); OPENSSL_cleanse(confirm, sizeof(confirm));
        fprintf(stderr, "Password validation failed.\n"); return 1;
    }
    OPENSSL_cleanse(password, sizeof(password)); OPENSSL_cleanse(confirm, sizeof(confirm));
    PGconn *conn = db_connect(url);
    if (!conn) { OPENSSL_cleanse(hash, sizeof(hash)); fprintf(stderr, "DB_ERROR: cannot connect.\n"); return 1; }
    const char *params[] = { username, salt, hash };
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.users(username,salt,password_hash,full_name,role,must_change_pwd) "
        "VALUES($1,$2,$3,$1,'ADMIN',true) RETURNING id", 3, NULL, params, NULL, NULL, 0);
    ok = r && PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1;
    OPENSSL_cleanse(hash, sizeof(hash));
    PQclear(r); PQfinish(conn);
    fprintf(stderr, "%s\n", ok ? "ADMIN created. First-login password change remains to be implemented." :
        "DB_ERROR: admin was not created (check schema and duplicate username).");
    return ok ? 0 : 1;
}

/* Giải nén 5 trường chuỗi kết thúc bằng '\0' và thực thi INSERT có tham số ($1..$5) chống SQL Injection. */
static int run_log_event_job(PGconn *conn, const DbJob *job) {
    if (!job->payload || !job->payload_len) return 0;
    const char *fields[5] = {NULL, NULL, NULL, NULL, NULL};
    size_t offset = 0;
    for (int i = 0; i < 5; ++i) {
        if (offset >= job->payload_len) return 0;
        const char *field = job->payload + offset;
        size_t max_len = job->payload_len - offset;
        size_t flen = strnlen(field, max_len);
        if (flen == max_len) return 0;
        fields[i] = *field ? field : NULL;
        offset += flen + 1;
    }
    if (!fields[2] || !fields[3]) return 0;
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.activity_logs(ip, username, action, result, detail) "
        "VALUES($1, $2, $3, $4, $5)",
        5, NULL, fields, NULL, NULL, 0);
    int ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
    PQclear(r);
    return ok;
}

static void insert_audit_log(PGconn *conn, const char *ip, const char *username,
                             const char *action, const char *result, const char *detail) {
    const char *params[5] = {
        (ip && *ip) ? ip : NULL,
        (username && *username) ? username : NULL,
        action,
        result,
        (detail && *detail) ? detail : NULL
    };
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.activity_logs(ip, username, action, result, detail) "
        "VALUES($1, $2, $3, $4, $5)",
        5, NULL, params, NULL, NULL, 0);
    PQclear(r);
}

static int set_result_fields(DbResult *result, int ok, const char *const *fields, size_t count) {
    char *buf = malloc(MAX_PAYLOAD_SIZE + 1);
    if (!buf) { result->ok = 0; return -1; }
    size_t len = 0;
    if (protocol_pack_fields(buf, MAX_PAYLOAD_SIZE + 1, fields, count, &len) != 0) {
        free(buf);
        result->ok = 0;
        return -1;
    }
    result->payload = buf;
    result->payload_len = len;
    result->ok = ok;
    return 0;
}

static int run_register_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[2048];
    const char *f[5];
    size_t n = 0;
    /* Payload: ip | username | salt | password_hash | full_name */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 5, &n) != 0 || n != 5) {
        const char *err[] = {"2", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *params[4] = {f[1], f[2], f[3], f[4]};
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.users(username, salt, password_hash, full_name, role, status) "
        "VALUES($1, $2, $3, $4, 'STUDENT', 'ACTIVE') RETURNING id",
        4, NULL, params, NULL, NULL, 0);
    if (!r) return -1;
    ExecStatusType st = PQresultStatus(r);
    if (st == PGRES_TUPLES_OK && PQntuples(r) == 1) {
        PQclear(r);
        insert_audit_log(conn, f[0], f[1], "REGISTER", "OK", "Self-registered STUDENT");
        const char *ok_fields[] = {"0", "OK"};
        return set_result_fields(result, 1, ok_fields, 2);
    }
    const char *sqlstate = PQresultErrorField(r, PG_DIAG_SQLSTATE);
    int dup = sqlstate && strcmp(sqlstate, "23505") == 0;
    PQclear(r);
    if (dup) {
        insert_audit_log(conn, f[0], f[1], "REGISTER", "FAIL", "Duplicate username");
        const char *dup_fields[] = {"1", "USERNAME_EXISTS"};
        return set_result_fields(result, 1, dup_fields, 2);
    }
    if (PQstatus(conn) != CONNECTION_OK) return -1;
    const char *err_fields[] = {"2", "DB_ERROR"};
    return set_result_fields(result, 1, err_fields, 2);
}

static int run_login_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[1024];
    const char *f[3];
    size_t n = 0;
    /* Payload: ip | username | password */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 3, &n) != 0 || n != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *err[] = {"3", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }

    /* Sao chép ip và username sang buffer riêng để không bị mất khi xóa sạch scratch chứa password. */
    char ip[64], username[33];
    snprintf(ip, sizeof(ip), "%s", f[0]);
    snprintf(username, sizeof(username), "%s", f[1]);

    PGresult *tr = PQexec(conn, "BEGIN");
    if (!tr || PQresultStatus(tr) != PGRES_COMMAND_OK) {
        if (tr) PQclear(tr);
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return -1;
    }
    PQclear(tr);

    /* Khóa dòng user bằng FOR UPDATE để giữ nhất quán role/status/hash suốt giao dịch đăng nhập. */
    const char *params[1] = {username};
    PGresult *r = PQexecParams(conn,
        "SELECT id::text, salt, password_hash, full_name, role, status, "
        "failed_attempts, must_change_pwd::int "
        "FROM public.users WHERE username = $1 FOR UPDATE",
        1, NULL, params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        PQclear(PQexec(conn, "ROLLBACK"));
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return -1;
    }
    if (PQntuples(r) != 1) {
        PQclear(r);
        PQclear(PQexec(conn, "ROLLBACK"));
        insert_audit_log(conn, ip, username, "LOGIN", "FAIL", "Unknown username");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *bad[] = {"1", "INVALID_CREDENTIALS"};
        return set_result_fields(result, 1, bad, 2);
    }

    char user_id[37], salt[32], stored_hash[65], full_name[128], role_str[16], status_str[16];
    snprintf(user_id, sizeof(user_id), "%s", PQgetvalue(r, 0, 0));
    snprintf(salt, sizeof(salt), "%s", PQgetvalue(r, 0, 1));
    snprintf(stored_hash, sizeof(stored_hash), "%s", PQgetvalue(r, 0, 2));
    snprintf(full_name, sizeof(full_name), "%s", PQgetvalue(r, 0, 3));
    snprintf(role_str, sizeof(role_str), "%s", PQgetvalue(r, 0, 4));
    snprintf(status_str, sizeof(status_str), "%s", PQgetvalue(r, 0, 5));
    int failed_attempts = atoi(PQgetvalue(r, 0, 6));
    const char *must_change = atoi(PQgetvalue(r, 0, 7)) ? "1" : "0";
    PQclear(r);

    if (strcmp(status_str, "LOCKED") == 0) {
        PQclear(PQexec(conn, "ROLLBACK"));
        insert_audit_log(conn, ip, username, "LOGIN", "DENIED", "Account locked");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *locked[] = {"2", "ACCOUNT_LOCKED"};
        return set_result_fields(result, 1, locked, 2);
    }
    if (strcmp(status_str, "PENDING") == 0) {
        PQclear(PQexec(conn, "ROLLBACK"));
        insert_audit_log(conn, ip, username, "LOGIN", "DENIED", "Account pending");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *pending[] = {"2", "ACCOUNT_PENDING"};
        return set_result_fields(result, 1, pending, 2);
    }

    char computed_hash[65];
    int hash_ok = password_hash(f[2], salt, computed_hash) == 0 &&
                  secure_equal(computed_hash, stored_hash);
    OPENSSL_cleanse(computed_hash, sizeof(computed_hash));
    OPENSSL_cleanse(scratch, sizeof(scratch));

    UserRole cur_role = admin_role_from_str(role_str);
    if (!hash_ok) {
        int active_admins = 0;
        int latest_failed = failed_attempts;
        int already_locked = 0;
        if (cur_role == ROLE_ADMIN) {
            /* Nhả khóa dòng đơn và khóa toàn bộ ADMIN + dòng đích theo thứ tự id để đồng bộ với ADM_UPDATE_USER, tránh deadlock. */
            PQclear(PQexec(conn, "ROLLBACK"));
            PGresult *tr2 = PQexec(conn, "BEGIN");
            if (!tr2 || PQresultStatus(tr2) != PGRES_COMMAND_OK) {
                if (tr2) PQclear(tr2);
                return -1;
            }
            PQclear(tr2);
            const char *ap[1] = {user_id};
            PGresult *ar = PQexecParams(conn,
                "SELECT id::text, role, status, failed_attempts FROM public.users "
                "WHERE role = 'ADMIN' OR id = $1::uuid ORDER BY id FOR UPDATE",
                1, NULL, ap, NULL, NULL, 0);
            if (!ar || PQresultStatus(ar) != PGRES_TUPLES_OK) {
                if (ar) PQclear(ar);
                PQclear(PQexec(conn, "ROLLBACK"));
                return -1;
            }
            int arows = PQntuples(ar);
            for (int i = 0; i < arows; ++i) {
                const char *aid = PQgetvalue(ar, i, 0);
                const char *arole = PQgetvalue(ar, i, 1);
                const char *ast = PQgetvalue(ar, i, 2);
                if (strcmp(arole, "ADMIN") == 0 && strcmp(ast, "ACTIVE") == 0) ++active_admins;
                if (strcmp(aid, user_id) == 0) {
                    cur_role = admin_role_from_str(arole);
                    if (strcmp(ast, "LOCKED") == 0) already_locked = 1;
                    latest_failed = atoi(PQgetvalue(ar, i, 3));
                }
            }
            PQclear(ar);
        }
        if (already_locked) {
            PQclear(PQexec(conn, "ROLLBACK"));
            insert_audit_log(conn, ip, username, "LOGIN", "DENIED", "Account locked");
            const char *locked[] = {"2", "ACCOUNT_LOCKED"};
            return set_result_fields(result, 1, locked, 2);
        }

        int next_failed = latest_failed + 1;
        int should_lock = auth_should_lock_on_failure(cur_role, next_failed, active_admins);
        const char *lock_flag = should_lock ? "1" : "0";
        const char *u_params[2] = {user_id, lock_flag};
        PGresult *ur = PQexecParams(conn,
            "UPDATE public.users "
            "SET failed_attempts = failed_attempts + 1, "
            "    status = CASE WHEN $2::int = 1 THEN 'LOCKED' ELSE status END "
            "WHERE id = $1::uuid",
            2, NULL, u_params, NULL, NULL, 0);
        if (!ur || PQresultStatus(ur) != PGRES_COMMAND_OK) {
            if (ur) PQclear(ur);
            PQclear(PQexec(conn, "ROLLBACK"));
            return -1;
        }
        PQclear(ur);

        const char *reason = should_lock ? "Wrong password (locked after 5 attempts)"
            : (cur_role == ROLE_ADMIN && next_failed >= 5 && active_admins <= 1)
                ? "Wrong password (last active ADMIN protected from lockout)"
                : "Wrong password";
        insert_audit_log(conn, ip, username, "LOGIN", "FAIL", reason);

        PGresult *cr = PQexec(conn, "COMMIT");
        if (!cr || PQresultStatus(cr) != PGRES_COMMAND_OK) {
            if (cr) PQclear(cr);
            PQclear(PQexec(conn, "ROLLBACK"));
            return -1;
        }
        PQclear(cr);

        const char *res_f[] = {should_lock ? "2" : "1",
                               should_lock ? "ACCOUNT_LOCKED" : "INVALID_CREDENTIALS"};
        return set_result_fields(result, 1, res_f, 2);
    }

    const char *u_params[1] = {user_id};
    PGresult *ur = PQexecParams(conn,
        "UPDATE public.users SET failed_attempts = 0, last_login_at = now() "
        "WHERE id = $1::uuid AND status = 'ACTIVE'",
        1, NULL, u_params, NULL, NULL, 0);
    if (!ur || PQresultStatus(ur) != PGRES_COMMAND_OK) {
        if (ur) PQclear(ur);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    int updated = atoi(PQcmdTuples(ur));
    PQclear(ur);
    if (updated != 1) {
        PQclear(PQexec(conn, "ROLLBACK"));
        const char *bad[] = {"2", "ACCOUNT_LOCKED"};
        return set_result_fields(result, 1, bad, 2);
    }

    insert_audit_log(conn, ip, username, "LOGIN", "OK", role_str);
    PGresult *cr = PQexec(conn, "COMMIT");
    if (!cr || PQresultStatus(cr) != PGRES_COMMAND_OK) {
        if (cr) PQclear(cr);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(cr);

    char role_num[8];
    snprintf(role_num, sizeof(role_num), "%d", (int)cur_role);
    const char *ok_fields[] = {"0", user_id, username, role_num, must_change, full_name};
    return set_result_fields(result, 1, ok_fields, 6);
}

static int run_change_pwd_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[1024];
    const char *f[6];
    size_t n = 0;
    /* Payload: ip | user_id | username | old_password | new_salt | new_hash */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 6, &n) != 0 || n != 6) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *err[] = {"2", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *ip = f[0], *user_id = f[1], *username = f[2];
    const char *old_pwd = f[3], *new_salt = f[4], *new_hash = f[5];
    const char *q_params[1] = {user_id};
    PGresult *r = PQexecParams(conn,
        "SELECT salt, password_hash FROM public.users WHERE id = $1::uuid",
        1, NULL, q_params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK || PQntuples(r) != 1) {
        if (r) PQclear(r);
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return -1;
    }
    char cur_salt[32], cur_hash[65], check_old[65], check_same[65];
    snprintf(cur_salt, sizeof(cur_salt), "%s", PQgetvalue(r, 0, 0));
    snprintf(cur_hash, sizeof(cur_hash), "%s", PQgetvalue(r, 0, 1));
    PQclear(r);

    int ok_old = password_hash(old_pwd, cur_salt, check_old) == 0 &&
                 secure_equal(check_old, cur_hash);
    int same_pwd = password_hash(old_pwd, new_salt, check_same) == 0 &&
                   secure_equal(check_same, new_hash);
    OPENSSL_cleanse(check_old, sizeof(check_old));
    OPENSSL_cleanse(check_same, sizeof(check_same));

    if (!ok_old) {
        insert_audit_log(conn, ip, username, "CHANGE_PWD", "FAIL", "WRONG_OLD_PASSWORD");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *bad[] = {"1", "WRONG_OLD_PASSWORD"};
        return set_result_fields(result, 1, bad, 2);
    }
    if (same_pwd) {
        insert_audit_log(conn, ip, username, "CHANGE_PWD", "FAIL", "PASSWORD_UNCHANGED");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *bad[] = {"1", "PASSWORD_UNCHANGED"};
        return set_result_fields(result, 1, bad, 2);
    }
    const char *u_params[3] = {new_salt, new_hash, user_id};
    PGresult *ur = PQexecParams(conn,
        "UPDATE public.users SET salt = $1, password_hash = $2, must_change_pwd = false "
        "WHERE id = $3::uuid",
        3, NULL, u_params, NULL, NULL, 0);
    if (!ur || PQresultStatus(ur) != PGRES_COMMAND_OK) {
        if (ur) PQclear(ur);
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return -1;
    }
    PQclear(ur);
    insert_audit_log(conn, ip, username, "CHANGE_PWD", "OK", "Password updated");
    OPENSSL_cleanse(scratch, sizeof(scratch));
    const char *ok_f[] = {"0", "OK"};
    return set_result_fields(result, 1, ok_f, 2);
}

static int run_adm_list_users_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[512];
    const char *f[5];
    size_t n = 0;
    /* Payload: role_filter | status_filter | keyword | limit | offset */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 5, &n) != 0 || n != 5) {
        const char *err[] = {"1", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *role_f = f[0], *status_f = f[1], *keyword = f[2];
    long lim = strtol(f[3], NULL, 10);
    long off = strtol(f[4], NULL, 10);
    if (lim <= 0 || lim > 100) lim = 100;
    if (off < 0) off = 0;
    if (off > 1000000000L) off = 1000000000L;
    char lim_str[32], off_str[32];
    snprintf(lim_str, sizeof(lim_str), "%ld", lim);
    snprintf(off_str, sizeof(off_str), "%ld", off);

    const char *c_params[3] = {role_f, status_f, keyword};
    PGresult *cr = PQexecParams(conn,
        "SELECT count(*) FROM public.users "
        "WHERE ($1 = '' OR $1 = 'ALL' OR role = $1) "
        "  AND ($2 = '' OR $2 = 'ALL' OR status = $2) "
        "  AND ($3 = '' OR username ILIKE '%' || $3 || '%' OR full_name ILIKE '%' || $3 || '%')",
        3, NULL, c_params, NULL, NULL, 0);
    if (!cr || PQresultStatus(cr) != PGRES_TUPLES_OK || PQntuples(cr) != 1) {
        if (cr) PQclear(cr);
        return -1;
    }
    char total_str[32];
    snprintf(total_str, sizeof(total_str), "%s", PQgetvalue(cr, 0, 0));
    PQclear(cr);

    const char *q_params[5] = {role_f, status_f, keyword, lim_str, off_str};
    PGresult *qr = PQexecParams(conn,
        "SELECT id::text, username, full_name, role, status, must_change_pwd::int, "
        "       COALESCE(to_char(last_login_at AT TIME ZONE 'UTC', 'YYYY-MM-DD HH24:MI'), '') "
        "FROM public.users "
        "WHERE ($1 = '' OR $1 = 'ALL' OR role = $1) "
        "  AND ($2 = '' OR $2 = 'ALL' OR status = $2) "
        "  AND ($3 = '' OR username ILIKE '%' || $3 || '%' OR full_name ILIKE '%' || $3 || '%') "
        "ORDER BY CASE role WHEN 'ADMIN' THEN 1 WHEN 'TEACHER' THEN 2 ELSE 3 END, created_at DESC "
        "LIMIT $4::int OFFSET $5::int",
        5, NULL, q_params, NULL, NULL, 0);
    if (!qr || PQresultStatus(qr) != PGRES_TUPLES_OK) {
        if (qr) PQclear(qr);
        return -1;
    }

    int nrows = PQntuples(qr);
    /* Mỗi dòng gồm 7 trường: id, username, full_name, role, status, must_change_pwd, last_login */
    enum { ROW_FIELDS = 7, HEADER_FIELDS = 3, MAX_PACKED_ROWS = 100 };
    if (nrows > MAX_PACKED_ROWS) nrows = MAX_PACKED_ROWS;
    const char *fields[HEADER_FIELDS + MAX_PACKED_ROWS * ROW_FIELDS];
    char count_str[16];
    fields[0] = "0";
    fields[1] = total_str;
    fields[2] = count_str;

    int packed_rows = 0;
    char *buf = malloc(MAX_PAYLOAD_SIZE + 1);
    if (!buf) { PQclear(qr); return -1; }
    for (int r_idx = 0; r_idx < nrows; ++r_idx) {
        size_t base = HEADER_FIELDS + (size_t)packed_rows * ROW_FIELDS;
        for (int c_idx = 0; c_idx < ROW_FIELDS; ++c_idx)
            fields[base + (size_t)c_idx] = PQgetvalue(qr, r_idx, c_idx);
        snprintf(count_str, sizeof(count_str), "%d", packed_rows + 1);
        size_t try_len = 0;
        if (protocol_pack_fields(buf, 58000u, fields,
                                 HEADER_FIELDS + (size_t)(packed_rows + 1) * ROW_FIELDS,
                                 &try_len) != 0) {
            break;
        }
        ++packed_rows;
    }
    snprintf(count_str, sizeof(count_str), "%d", packed_rows);
    size_t final_len = 0;
    int pack_rc = protocol_pack_fields(buf, MAX_PAYLOAD_SIZE + 1, fields,
                                       HEADER_FIELDS + (size_t)packed_rows * ROW_FIELDS,
                                       &final_len);
    PQclear(qr);
    if (pack_rc != 0) { free(buf); return -1; }
    result->payload = buf;
    result->payload_len = final_len;
    result->ok = 1;
    return 0;
}

static int run_adm_create_user_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[2048];
    const char *f[7];
    size_t n = 0;
    /* Payload: ip | actor_username | username | salt | password_hash | full_name | role_str */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 7, &n) != 0 || n != 7) {
        const char *err[] = {"2", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *ip = f[0], *actor = f[1], *username = f[2];
    const char *salt = f[3], *hash = f[4], *full_name = f[5], *role_str = f[6];
    const char *params[5] = {username, salt, hash, full_name, role_str};
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.users(username, salt, password_hash, full_name, role, status, must_change_pwd) "
        "VALUES($1, $2, $3, $4, $5, 'ACTIVE', true) RETURNING id::text",
        5, NULL, params, NULL, NULL, 0);
    if (!r) return -1;
    if (PQresultStatus(r) == PGRES_TUPLES_OK && PQntuples(r) == 1) {
        char uid[37], detail[160];
        snprintf(uid, sizeof(uid), "%s", PQgetvalue(r, 0, 0));
        PQclear(r);
        snprintf(detail, sizeof(detail), "Created %s role=%s", username, role_str);
        insert_audit_log(conn, ip, actor, "ADM_CREATE_USER", "OK", detail);
        const char *ok_f[] = {"0", uid};
        return set_result_fields(result, 1, ok_f, 2);
    }
    const char *sqlstate = PQresultErrorField(r, PG_DIAG_SQLSTATE);
    int dup = sqlstate && strcmp(sqlstate, "23505") == 0;
    PQclear(r);
    if (dup) {
        char detail[160];
        snprintf(detail, sizeof(detail), "Create %s failed: duplicate", username);
        insert_audit_log(conn, ip, actor, "ADM_CREATE_USER", "FAIL", detail);
        const char *dup_f[] = {"1", "USERNAME_EXISTS"};
        return set_result_fields(result, 1, dup_f, 2);
    }
    if (PQstatus(conn) != CONNECTION_OK) return -1;
    const char *err_f[] = {"2", "DB_ERROR"};
    return set_result_fields(result, 1, err_f, 2);
}

static int run_adm_update_user_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[1024];
    const char *f[6];
    size_t n = 0;
    /* Payload: ip | actor_user_id | actor_username | target_username | action | value */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 6, &n) != 0 || n != 6) {
        const char *err[] = {"3", "", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 3);
    }
    const char *ip = f[0], *actor_id = f[1], *actor_name = f[2];
    const char *target_username = f[3], *action = f[4], *value = f[5];

    PGresult *tr = PQexec(conn, "BEGIN");
    if (!tr || PQresultStatus(tr) != PGRES_COMMAND_OK) { if (tr) PQclear(tr); return -1; }
    PQclear(tr);

    /* Khóa các dòng ADMIN và tài khoản đích để kiểm tra chính sách ADMIN cuối cùng an toàn trước cạnh tranh. */
    const char *q_params[1] = {target_username};
    PGresult *qr = PQexecParams(conn,
        "SELECT id::text, username, role, status "
        "FROM public.users WHERE role = 'ADMIN' OR username = $1 ORDER BY id FOR UPDATE",
        1, NULL, q_params, NULL, NULL, 0);
    if (!qr || PQresultStatus(qr) != PGRES_TUPLES_OK) {
        if (qr) PQclear(qr);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }

    int active_admins = 0;
    int found_target = 0;
    char target_id[37] = {0};
    UserRole cur_role = ROLE_NONE;
    char cur_status[16] = {0};
    int rows = PQntuples(qr);
    for (int i = 0; i < rows; ++i) {
        const char *rid = PQgetvalue(qr, i, 0);
        const char *runame = PQgetvalue(qr, i, 1);
        const char *rrole = PQgetvalue(qr, i, 2);
        const char *rstatus = PQgetvalue(qr, i, 3);
        if (strcmp(rrole, "ADMIN") == 0 && strcmp(rstatus, "ACTIVE") == 0) ++active_admins;
        if (strcmp(runame, target_username) == 0) {
            found_target = 1;
            snprintf(target_id, sizeof(target_id), "%s", rid);
            cur_role = admin_role_from_str(rrole);
            snprintf(cur_status, sizeof(cur_status), "%s", rstatus);
        }
    }
    PQclear(qr);

    if (!found_target) {
        PQclear(PQexec(conn, "ROLLBACK"));
        char detail[160];
        snprintf(detail, sizeof(detail), "Target=%s USER_NOT_FOUND", target_username);
        insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "FAIL", detail);
        const char *nf[] = {"1", "", "USER_NOT_FOUND"};
        return set_result_fields(result, 1, nf, 3);
    }

    UserRole next_role = cur_role;
    const char *next_status = cur_status;
    if (strcmp(action, "SET_STATUS") == 0) {
        if (strcmp(value, "ACTIVE") != 0 && strcmp(value, "LOCKED") != 0) {
            PQclear(PQexec(conn, "ROLLBACK"));
            insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "FAIL", "INVALID_STATUS");
            const char *bad[] = {"3", "", "INVALID_STATUS"};
            return set_result_fields(result, 1, bad, 3);
        }
        next_status = value;
    } else if (strcmp(action, "SET_ROLE") == 0) {
        next_role = admin_role_from_str(value);
        if (next_role == ROLE_NONE) {
            PQclear(PQexec(conn, "ROLLBACK"));
            insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "FAIL", "INVALID_ROLE");
            const char *bad[] = {"3", "", "INVALID_ROLE"};
            return set_result_fields(result, 1, bad, 3);
        }
    } else {
        PQclear(PQexec(conn, "ROLLBACK"));
        insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "FAIL", "INVALID_ACTION");
        const char *bad[] = {"3", "", "INVALID_ACTION"};
        return set_result_fields(result, 1, bad, 3);
    }

    int is_self = strcmp(target_id, actor_id) == 0;
    int will_lock = strcmp(next_status, "LOCKED") == 0;
    if (!admin_may_change_account(is_self, cur_role, next_role, will_lock, active_admins)) {
        PQclear(PQexec(conn, "ROLLBACK"));
        char detail[160];
        snprintf(detail, sizeof(detail), "Rejected %s=%s on %s", action, value, target_username);
        insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "DENIED", detail);
        const char *guard[] = {"2", target_id, "ADMIN_GUARD_REJECTED"};
        return set_result_fields(result, 1, guard, 3);
    }

    const char *u_params[3] = {admin_role_to_str(next_role), next_status, target_id};
    PGresult *ur = PQexecParams(conn,
        "UPDATE public.users "
        "SET role = $1, status = $2, "
        "    failed_attempts = CASE WHEN $2 = 'ACTIVE' THEN 0 ELSE failed_attempts END "
        "WHERE id = $3::uuid",
        3, NULL, u_params, NULL, NULL, 0);
    if (!ur || PQresultStatus(ur) != PGRES_COMMAND_OK) {
        if (ur) PQclear(ur);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(ur);

    char detail[160];
    snprintf(detail, sizeof(detail), "Target=%s %s=%s", target_username, action, value);
    insert_audit_log(conn, ip, actor_name, "ADM_UPDATE_USER", "OK", detail);

    PGresult *cr = PQexec(conn, "COMMIT");
    if (!cr || PQresultStatus(cr) != PGRES_COMMAND_OK) {
        if (cr) PQclear(cr);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(cr);
    const char *ok_f[] = {"0", target_id, "OK"};
    return set_result_fields(result, 1, ok_f, 3);
}

static int run_adm_reset_pwd_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[1024];
    const char *f[5];
    size_t n = 0;
    /* Payload: ip | actor_username | target_username | new_salt | new_hash */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 5, &n) != 0 || n != 5) {
        const char *err[] = {"2", "", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 3);
    }
    const char *ip = f[0], *actor = f[1], *target = f[2], *salt = f[3], *hash = f[4];
    PGresult *tr = PQexec(conn, "BEGIN");
    if (!tr || PQresultStatus(tr) != PGRES_COMMAND_OK) { if (tr) PQclear(tr); return -1; }
    PQclear(tr);

    const char *params[3] = {salt, hash, target};
    PGresult *r = PQexecParams(conn,
        "UPDATE public.users "
        "SET salt = $1, password_hash = $2, must_change_pwd = true, failed_attempts = 0 "
        "WHERE username = $3 RETURNING id::text",
        3, NULL, params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    if (PQntuples(r) != 1) {
        PQclear(r);
        PQclear(PQexec(conn, "ROLLBACK"));
        char detail[160];
        snprintf(detail, sizeof(detail), "Target=%s USER_NOT_FOUND", target);
        insert_audit_log(conn, ip, actor, "ADM_RESET_PWD", "FAIL", detail);
        const char *nf[] = {"1", "", "USER_NOT_FOUND"};
        return set_result_fields(result, 1, nf, 3);
    }
    char target_id[37], detail[160];
    snprintf(target_id, sizeof(target_id), "%s", PQgetvalue(r, 0, 0));
    PQclear(r);
    snprintf(detail, sizeof(detail), "Reset temp password for %s", target);
    insert_audit_log(conn, ip, actor, "ADM_RESET_PWD", "OK", detail);
    PGresult *cr = PQexec(conn, "COMMIT");
    if (!cr || PQresultStatus(cr) != PGRES_COMMAND_OK) {
        if (cr) PQclear(cr);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(cr);
    const char *ok_f[] = {"0", target_id, "OK"};
    return set_result_fields(result, 1, ok_f, 3);
}

static int run_list_subjects_job(PGconn *conn, DbResult *result) {
    PGresult *r = PQexecParams(conn,
        "SELECT s.code, s.name, "
        "       count(q.id) FILTER (WHERE q.usage_type = 'PRACTICE' AND q.status = 'APPROVED')::int "
        "FROM public.subjects s "
        "LEFT JOIN public.questions q ON q.subject_code = s.code "
        "GROUP BY s.code, s.name ORDER BY s.code",
        0, NULL, NULL, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        return -1;
    }
    int nrows = PQntuples(r);
    if (nrows > 100) nrows = 100;
    enum { HEADER_F = 2, ROW_F = 3, MAX_ROWS = 100 };
    const char *fields[HEADER_F + MAX_ROWS * ROW_F];
    char count_str[16];
    snprintf(count_str, sizeof(count_str), "%d", nrows);
    fields[0] = "SUBJECTS";
    fields[1] = count_str;
    for (int i = 0; i < nrows; ++i) {
        fields[HEADER_F + i * ROW_F + 0] = PQgetvalue(r, i, 0);
        fields[HEADER_F + i * ROW_F + 1] = PQgetvalue(r, i, 1);
        fields[HEADER_F + i * ROW_F + 2] = PQgetvalue(r, i, 2);
    }
    int rc = set_result_fields(result, 1, fields, HEADER_F + (size_t)nrows * ROW_F);
    PQclear(r);
    return rc;
}

static int run_start_practice_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[512];
    const char *f[4];
    size_t n = 0;
    /* Payload: subject_code | difficulty (0..3) | num_questions (1..30) | duration_min */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 4, &n) != 0 || n != 4) {
        const char *err[] = {"1", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    int diff = atoi(f[1]);
    int num_q = atoi(f[2]);
    int dur_min = atoi(f[3]);
    if (diff < 0 || diff > 3 || num_q <= 0 || num_q > 30 || dur_min <= 0 || dur_min > 180) {
        const char *err[] = {"1", "INVALID_CONFIG"};
        return set_result_fields(result, 1, err, 2);
    }
    char diff_str[16], lim_str[16], dur_sec_str[16];
    snprintf(diff_str, sizeof(diff_str), "%d", diff);
    snprintf(lim_str, sizeof(lim_str), "%d", num_q);
    snprintf(dur_sec_str, sizeof(dur_sec_str), "%d", dur_min * 60);

    const char *params[3] = {f[0], diff_str, lim_str};
    /* Chỉ bốc câu hỏi APPROVED có usage_type = 'PRACTICE', tuyệt đối không lộ câu EXAM. */
    PGresult *r = PQexecParams(conn,
        "SELECT id::text, content, opt_a, opt_b, opt_c, opt_d, correct_opt "
        "FROM public.questions "
        "WHERE subject_code = $1 "
        "  AND ($2::int = 0 OR difficulty = $2::int) "
        "  AND usage_type = 'PRACTICE' AND status = 'APPROVED' "
        "ORDER BY random() LIMIT $3::int",
        3, NULL, params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        return -1;
    }
    int nrows = PQntuples(r);
    if (nrows <= 0) {
        PQclear(r);
        const char *empty[] = {"1", "NO_PRACTICE_QUESTIONS"};
        return set_result_fields(result, 1, empty, 2);
    }
    enum { HEADER_F = 3, ROW_F = 7, MAX_ROWS = 30 };
    if (nrows > MAX_ROWS) nrows = MAX_ROWS;
    const char *fields[HEADER_F + MAX_ROWS * ROW_F];
    char cnt_str[16];
    snprintf(cnt_str, sizeof(cnt_str), "%d", nrows);
    fields[0] = "0";
    fields[1] = dur_sec_str;
    fields[2] = cnt_str;
    for (int i = 0; i < nrows; ++i) {
        for (int c = 0; c < ROW_F; ++c)
            fields[HEADER_F + i * ROW_F + c] = PQgetvalue(r, i, c);
    }
    int rc = set_result_fields(result, 1, fields, HEADER_F + (size_t)nrows * ROW_F);
    PQclear(r);
    return rc;
}

static int run_submit_practice_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[4096];
    const char *f[12];
    size_t n = 0;
    /*
     * Payload: ip | user_id | username | mode | room_id | score | correct_count |
     *          total_questions | time_taken_sec | answers_json | q_ids_csv | auto_flag
     */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 12, &n) != 0 || n != 12) {
        const char *err[] = {"1", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *ip = f[0], *user_id = f[1], *username = f[2], *mode = f[3];
    const char *room_str = f[4], *score_str = f[5], *correct_str = f[6];
    const char *total_str = f[7], *time_str = f[8], *ans_json = f[9];
    const char *q_ids_csv = f[10];
    int is_auto = atoi(f[11]) != 0;
    long room_id = strtol(room_str, NULL, 10);

    PGresult *tr = PQexec(conn, "BEGIN");
    if (!tr || PQresultStatus(tr) != PGRES_COMMAND_OK) { if (tr) PQclear(tr); return -1; }
    PQclear(tr);

    const char *ins_params[8] = {
        room_id > 0 ? room_str : NULL,
        user_id, mode, score_str, correct_str, total_str, time_str, ans_json
    };
    PGresult *ir = PQexecParams(conn,
        "INSERT INTO public.exam_results(room_id, user_id, mode, score, correct_count, "
        "    total_questions, time_taken_sec, answers_detail) "
        "VALUES ($1::bigint, $2::uuid, $3, $4::numeric, $5::int, $6::int, $7::int, $8::jsonb) "
        "ON CONFLICT (room_id, user_id) WHERE room_id IS NOT NULL DO NOTHING",
        8, NULL, ins_params, NULL, NULL, 0);
    if (!ir || PQresultStatus(ir) != PGRES_COMMAND_OK) {
        if (ir) PQclear(ir);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(ir);

    insert_audit_log(conn, ip, username,
                     is_auto ? "AUTO_SUBMIT" : (strcmp(mode, "PRACTICE") == 0 ? "SUBMIT_PRACTICE" : "SUBMIT_EXAM"),
                     "OK", score_str);

    PGresult *cr = PQexec(conn, "COMMIT");
    if (!cr || PQresultStatus(cr) != PGRES_COMMAND_OK) {
        if (cr) PQclear(cr);
        PQclear(PQexec(conn, "ROLLBACK"));
        return -1;
    }
    PQclear(cr);

    if (job->client_fd < 0) return 0;

    /* Sau khi nộp luyện tập, lấy đáp án đúng và giải thích từng câu theo đúng thứ tự đề. */
    const char *qp[1] = {q_ids_csv};
    PGresult *qr = PQexecParams(conn,
        "SELECT q.correct_opt, COALESCE(q.explanation, '') "
        "FROM unnest(string_to_array($1, ',')::bigint[]) WITH ORDINALITY AS t(qid, ord) "
        "JOIN public.questions q ON q.id = t.qid "
        "ORDER BY t.ord",
        1, NULL, qp, NULL, NULL, 0);
    if (!qr || PQresultStatus(qr) != PGRES_TUPLES_OK) {
        if (qr) PQclear(qr);
        return -1;
    }
    int qrows = PQntuples(qr);
    enum { HEADER_F = 6, ROW_F = 2, MAX_ROWS = 100 };
    if (qrows > MAX_ROWS) qrows = MAX_ROWS;
    const char *fields[HEADER_F + MAX_ROWS * ROW_F];
    char qcnt_str[16];
    snprintf(qcnt_str, sizeof(qcnt_str), "%d", qrows);
    fields[0] = "0";
    fields[1] = score_str;
    fields[2] = correct_str;
    fields[3] = total_str;
    fields[4] = time_str;
    fields[5] = qcnt_str;
    for (int i = 0; i < qrows; ++i) {
        fields[HEADER_F + i * ROW_F + 0] = PQgetvalue(qr, i, 0);
        fields[HEADER_F + i * ROW_F + 1] = PQgetvalue(qr, i, 1);
    }
    int rc = set_result_fields(result, 1, fields, HEADER_F + (size_t)qrows * ROW_F);
    PQclear(qr);
    return rc;
}

static int run_view_history_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[128];
    const char *f[1];
    size_t n = 0;
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 1, &n) != 0 || n != 1) {
        const char *err[] = {"1", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *params[1] = {f[0]};
    PGresult *r = PQexecParams(conn,
        "SELECT COALESCE(r.name, 'Luyện tập'), er.mode, "
        "       to_char(er.submitted_at AT TIME ZONE 'UTC', 'YYYY-MM-DD'), "
        "       er.correct_count::text, er.total_questions::text, "
        "       to_char(er.score, 'FM990.00') "
        "FROM public.exam_results er "
        "LEFT JOIN public.exam_rooms r ON r.id = er.room_id "
        "WHERE er.user_id = $1::uuid "
        "ORDER BY er.submitted_at ASC LIMIT 50",
        1, NULL, params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        return -1;
    }
    int nrows = PQntuples(r);
    enum { HEADER_F = 2, ROW_F = 6, MAX_ROWS = 50 };
    if (nrows > MAX_ROWS) nrows = MAX_ROWS;
    const char *fields[HEADER_F + MAX_ROWS * ROW_F];
    char cnt_str[16];
    snprintf(cnt_str, sizeof(cnt_str), "%d", nrows);
    fields[0] = "0";
    fields[1] = cnt_str;
    for (int i = 0; i < nrows; ++i) {
        for (int c = 0; c < ROW_F; ++c)
            fields[HEADER_F + i * ROW_F + c] = PQgetvalue(r, i, c);
    }
    int rc = set_result_fields(result, 1, fields, HEADER_F + (size_t)nrows * ROW_F);
    PQclear(r);
    return rc;
}

static int run_save_snapshot_job(PGconn *conn, const DbJob *job) {
    char scratch[4096];
    const char *f[9];
    size_t n = 0;
    /* Payload: token | user_id | room_id | q_ids_json | ans_json | opt_order_json | rem_sec | paused | disc_cnt */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 9, &n) != 0 || n != 9)
        return 0;
    const char *params[9] = {f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8]};
    PGresult *r = PQexecParams(conn,
        "INSERT INTO public.exam_session_snapshots("
        "    token, user_id, room_id, question_ids, answers, option_order, "
        "    remaining_sec, paused, disconnect_count, disconnected_at, updated_at) "
        "VALUES ($1, $2::uuid, $3::bigint, $4::jsonb, $5::jsonb, $6::jsonb, "
        "    $7::int, $8::int <> 0, $9::int, CASE WHEN $8::int <> 0 THEN now() ELSE NULL END, now()) "
        "ON CONFLICT (token) DO UPDATE SET "
        "    answers = EXCLUDED.answers, remaining_sec = EXCLUDED.remaining_sec, "
        "    paused = EXCLUDED.paused, disconnect_count = EXCLUDED.disconnect_count, "
        "    disconnected_at = EXCLUDED.disconnected_at, updated_at = now()",
        9, NULL, params, NULL, NULL, 0);
    int ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
    PQclear(r);
    return ok;
}

static int run_delete_snapshot_job(PGconn *conn, const DbJob *job) {
    char scratch[128];
    const char *f[1];
    size_t n = 0;
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 1, &n) != 0 || n != 1)
        return 0;
    const char *params[1] = {f[0]};
    PGresult *r = PQexecParams(conn,
        "DELETE FROM public.exam_session_snapshots WHERE token = $1",
        1, NULL, params, NULL, NULL, 0);
    int ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
    PQclear(r);
    return ok;
}

static int run_load_snapshot_job(PGconn *conn, const DbJob *job, DbResult *result) {
    char scratch[256];
    const char *f[2];
    size_t n = 0;
    /* Payload: ip | token */
    if (protocol_unpack_fields((const uint8_t *)job->payload, job->payload_len,
                               scratch, sizeof(scratch), f, 2, &n) != 0 || n != 2) {
        const char *err[] = {"1", "INVALID_PAYLOAD"};
        return set_result_fields(result, 1, err, 2);
    }
    const char *params[1] = {f[1]};
    PGresult *r = PQexecParams(conn,
        "SELECT s.token, s.user_id::text, u.username, u.full_name, u.role, "
        "       s.room_id::text, s.remaining_sec::text, s.disconnect_count::text, "
        "       s.question_ids::text, s.answers::text "
        "FROM public.exam_session_snapshots s "
        "JOIN public.users u ON u.id = s.user_id "
        "WHERE s.token = $1 AND u.status = 'ACTIVE' "
        "  AND s.remaining_sec > 0 AND s.disconnect_count <= 3 "
        "  AND EXTRACT(EPOCH FROM (now() - COALESCE(s.disconnected_at, s.updated_at))) < 300",
        1, NULL, params, NULL, NULL, 0);
    if (!r || PQresultStatus(r) != PGRES_TUPLES_OK) {
        if (r) PQclear(r);
        return -1;
    }
    if (PQntuples(r) != 1) {
        PQclear(r);
        const char *nf[] = {"1", "SESSION_EXPIRED"};
        return set_result_fields(result, 1, nf, 2);
    }
    const char *fields[11];
    fields[0] = "0";
    for (int i = 0; i < 10; ++i) fields[i + 1] = PQgetvalue(r, 0, i);
    int rc = set_result_fields(result, 1, fields, 11);
    PQclear(r);
    return rc;
}

/* Thực thi công việc DB trên kết nối riêng của worker; tự thử lại 1 lần nếu kết nối rớt ngay giữa truy vấn. */
static void execute_db_job(DbEngine *db, PGconn **conn_ptr, DbJob *job, DbResult *result) {
    memset(result, 0, sizeof(*result));
    result->type = job->type;
    result->client_fd = job->client_fd;
    result->client_generation = job->client_generation;
    result->seq_id = job->seq_id;
    result->opcode = job->opcode;
    result->epoch = job->epoch;
    memcpy(result->client_ip, job->client_ip, sizeof(result->client_ip));
    memcpy(result->actor_name, job->actor_name, sizeof(result->actor_name));

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (db_ensure_connected(db, conn_ptr) != 0) break;
        PGconn *conn = *conn_ptr;
        int rc = 0;
        if (job->type == DB_JOB_HEALTH) {
            PGresult *r = PQexecParams(conn, "SELECT 1", 0, NULL, NULL, NULL, NULL, 0);
            result->ok = r && PQresultStatus(r) == PGRES_TUPLES_OK;
            PQclear(r);
        } else if (job->type == DB_JOB_LOG_EVENT) {
            result->ok = run_log_event_job(conn, job);
        } else if (job->type == DB_JOB_REGISTER) {
            rc = run_register_job(conn, job, result);
        } else if (job->type == DB_JOB_LOGIN) {
            rc = run_login_job(conn, job, result);
        } else if (job->type == DB_JOB_CHANGE_PWD) {
            rc = run_change_pwd_job(conn, job, result);
        } else if (job->type == DB_JOB_ADM_LIST_USERS) {
            rc = run_adm_list_users_job(conn, job, result);
        } else if (job->type == DB_JOB_ADM_CREATE_USER) {
            rc = run_adm_create_user_job(conn, job, result);
        } else if (job->type == DB_JOB_ADM_UPDATE_USER) {
            rc = run_adm_update_user_job(conn, job, result);
        } else if (job->type == DB_JOB_ADM_RESET_PWD) {
            rc = run_adm_reset_pwd_job(conn, job, result);
        } else if (job->type == DB_JOB_LIST_SUBJECTS) {
            rc = run_list_subjects_job(conn, result);
        } else if (job->type == DB_JOB_START_PRACTICE) {
            rc = run_start_practice_job(conn, job, result);
        } else if (job->type == DB_JOB_SUBMIT_PRACTICE) {
            rc = run_submit_practice_job(conn, job, result);
        } else if (job->type == DB_JOB_VIEW_HISTORY) {
            rc = run_view_history_job(conn, job, result);
        } else if (job->type == DB_JOB_SAVE_SNAPSHOT) {
            result->ok = run_save_snapshot_job(conn, job);
        } else if (job->type == DB_JOB_LOAD_SNAPSHOT) {
            rc = run_load_snapshot_job(conn, job, result);
        } else if (job->type == DB_JOB_DELETE_SNAPSHOT) {
            result->ok = run_delete_snapshot_job(conn, job);
        }
        /* Nếu thành công (rc == 0) hoặc kết nối vẫn khỏe (lỗi do dữ liệu/SQL chứ không phải rớt mạng) thì dừng. */
        if (rc == 0 && (job->type > DB_JOB_LOG_EVENT || result->ok || PQstatus(conn) == CONNECTION_OK)) break;
        db_result_clear(result);
        result->ok = 0;
    }
    if (job->payload && job->payload_len > 0)
        OPENSSL_cleanse(job->payload, job->payload_len);
}

/* Hàm chính của mỗi DB worker: chờ job -> thực thi trên PGconn riêng -> đẩy kết quả -> ghi 1 byte vào self-pipe. */
static void *db_worker(void *arg) {
    DbEngine *db = arg;
    PGconn *conn = NULL;
    for (;;) {
        pthread_mutex_lock(&db->lock);
        while (!db->job_count && !db->stopping) pthread_cond_wait(&db->ready, &db->lock);
        if (db->stopping) { pthread_mutex_unlock(&db->lock); break; }
        DbJob job = db->jobs[db->job_head];
        db->jobs[db->job_head].payload = NULL;
        db->job_head = (db->job_head + 1) % DB_QUEUE_CAP;
        --db->job_count;
        pthread_mutex_unlock(&db->lock);

        DbResult result;
        execute_db_job(db, &conn, &job, &result);
        db_job_clear(&job);

        /* Các job nền không cần phản hồi client (client_fd < 0) thì không cần đánh thức select(). */
        if (result.client_fd < 0) {
            db_result_clear(&result);
            continue;
        }

        pthread_mutex_lock(&db->lock);
        while (db->result_count == DB_QUEUE_CAP && !db->stopping)
            pthread_cond_wait(&db->result_space, &db->lock);
        if (db->stopping) {
            pthread_mutex_unlock(&db->lock);
            db_result_clear(&result);
            break;
        }
        db->results[(db->result_head + db->result_count++) % DB_QUEUE_CAP] = result;
        /* Pipe đặt non-blocking; nếu EAGAIN nghĩa là đã có byte chờ đánh thức select() rồi. */
        char byte = 'x';
        ssize_t n;
        do { n = write(db->pipefd[1], &byte, 1); } while (n < 0 && errno == EINTR);
        pthread_mutex_unlock(&db->lock);
    }
    if (conn) PQfinish(conn);
    return NULL;
}
DbEngine *db_engine_start(const char *url) {
    if (!url || !*url) return NULL;
    DbEngine *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->url = strdup(url);
    if (!db->url || pipe(db->pipefd)) { free(db->url); free(db); return NULL; }
    if (db->pipefd[0] >= FD_SETSIZE || db->pipefd[1] >= FD_SETSIZE) {
        close(db->pipefd[0]); close(db->pipefd[1]); free(db->url); free(db); return NULL;
    }
    for (int i = 0; i < 2; ++i) fcntl(db->pipefd[i], F_SETFL, O_NONBLOCK);
    pthread_mutex_init(&db->lock, NULL);
    pthread_cond_init(&db->ready, NULL); pthread_cond_init(&db->result_space, NULL);
    for (size_t i = 0; i < DB_WORKERS; ++i) {
        if (pthread_create(&db->workers[i], NULL, db_worker, db)) { db_engine_stop(db); return NULL; }
        ++db->worker_count;
    }
    return db;
}
int db_engine_notify_fd(const DbEngine *db) { return db ? db->pipefd[0] : -1; }

int db_engine_submit(DbEngine *db, const DbJob *job) {
    if (!db || !job || (job->payload_len && !job->payload)) return -1;
    char *copy = NULL;
    if (job->payload && job->payload_len > 0) {
        copy = malloc(job->payload_len);
        if (!copy) return -1;
        memcpy(copy, job->payload, job->payload_len);
    }
    pthread_mutex_lock(&db->lock);
    if (db->job_count == DB_QUEUE_CAP || db->stopping) {
        pthread_mutex_unlock(&db->lock);
        free(copy);
        return -1;
    }
    DbJob queued = *job;
    queued.payload = copy;
    db->jobs[(db->job_head + db->job_count++) % DB_QUEUE_CAP] = queued;
    pthread_cond_signal(&db->ready);
    pthread_mutex_unlock(&db->lock);
    return 0;
}

int db_engine_submit_health(DbEngine *db, int fd, uint64_t generation, uint32_t seq) {
    DbJob job = {
        .type = DB_JOB_HEALTH,
        .client_fd = fd,
        .client_generation = generation,
        .seq_id = seq,
        .opcode = 0x60
    };
    return db_engine_submit(db, &job);
}

int db_engine_submit_log(DbEngine *db, const char *ip, const char *username,
                         const char *action, const char *result, const char *detail) {
    if (!db || !action || !result) return -1;
    const char *parts[5] = {
        ip ? ip : "",
        username ? username : "",
        action,
        result,
        detail ? detail : ""
    };
    size_t total = 0;
    for (int i = 0; i < 5; ++i) total += strlen(parts[i]) + 1;
    char *buf = malloc(total);
    if (!buf) return -1;
    size_t off = 0;
    for (int i = 0; i < 5; ++i) {
        size_t len = strlen(parts[i]) + 1;
        memcpy(buf + off, parts[i], len);
        off += len;
    }
    DbJob job = {
        .type = DB_JOB_LOG_EVENT,
        .client_fd = -1,
        .payload = buf,
        .payload_len = total
    };
    int rc = db_engine_submit(db, &job);
    free(buf);
    return rc;
}

int db_engine_pop(DbEngine *db, DbResult *result) {
    if (!db || !result) return 0;
    pthread_mutex_lock(&db->lock);
    if (!db->result_count) { pthread_mutex_unlock(&db->lock); return 0; }
    *result = db->results[db->result_head];
    db->results[db->result_head].payload = NULL;
    db->result_head = (db->result_head + 1) % DB_QUEUE_CAP; --db->result_count;
    pthread_cond_signal(&db->result_space); pthread_mutex_unlock(&db->lock);
    return 1;
}
void db_engine_stop(DbEngine *db) {
    if (!db) return;
    pthread_mutex_lock(&db->lock); db->stopping = 1;
    pthread_cond_broadcast(&db->ready); pthread_cond_broadcast(&db->result_space);
    pthread_mutex_unlock(&db->lock);
    for (size_t i = 0; i < db->worker_count; ++i) pthread_join(db->workers[i], NULL);
    while (db->job_count > 0) {
        db_job_clear(&db->jobs[db->job_head]);
        db->job_head = (db->job_head + 1) % DB_QUEUE_CAP;
        --db->job_count;
    }
    while (db->result_count > 0) {
        db_result_clear(&db->results[db->result_head]);
        db->result_head = (db->result_head + 1) % DB_QUEUE_CAP;
        --db->result_count;
    }
    close(db->pipefd[0]); close(db->pipefd[1]);
    pthread_cond_destroy(&db->ready); pthread_cond_destroy(&db->result_space);
    pthread_mutex_destroy(&db->lock); free(db->url); free(db);
}
