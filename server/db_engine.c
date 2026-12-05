#include "db_engine.h"
#include "auth_session.h"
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
#include <unistd.h>

#define DB_WORKERS 4
#define DB_QUEUE_CAP 128
struct DbEngine {
    char *url;
    int pipefd[2];
    pthread_t workers[DB_WORKERS];
    size_t worker_count;
    pthread_mutex_t lock;
    pthread_cond_t ready;
    pthread_cond_t result_space;
    DbResult jobs[DB_QUEUE_CAP], results[DB_QUEUE_CAP];
    size_t job_head, job_count, result_head, result_count;
    int stopping;
};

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
static void *db_worker(void *arg) {
    DbEngine *db = arg;
    PGconn *conn = NULL;
    for (;;) {
        pthread_mutex_lock(&db->lock);
        while (!db->job_count && !db->stopping) pthread_cond_wait(&db->ready, &db->lock);
        if (db->stopping) { pthread_mutex_unlock(&db->lock); break; }
        DbResult result = db->jobs[db->job_head];
        db->job_head = (db->job_head + 1) % DB_QUEUE_CAP; --db->job_count;
        pthread_mutex_unlock(&db->lock);
        if (conn && PQstatus(conn) != CONNECTION_OK) { PQfinish(conn); conn = NULL; }
        if (!conn) conn = db_connect(db->url);
        result.ok = 0;
        if (conn) {
            PGresult *r = PQexecParams(conn, "SELECT 1", 0, NULL, NULL, NULL, NULL, 0);
            result.ok = r && PQresultStatus(r) == PGRES_TUPLES_OK;
            PQclear(r);
        }
        pthread_mutex_lock(&db->lock);
        while (db->result_count == DB_QUEUE_CAP && !db->stopping)
            pthread_cond_wait(&db->result_space, &db->lock);
        if (db->stopping) { pthread_mutex_unlock(&db->lock); break; }
        db->results[(db->result_head + db->result_count++) % DB_QUEUE_CAP] = result;
        /* Non-blocking pipe; EAGAIN means a wakeup is already pending. */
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
int db_engine_notify_fd(const DbEngine *db) { return db->pipefd[0]; }
int db_engine_submit_health(DbEngine *db, int fd, uint64_t generation, uint32_t seq) {
    pthread_mutex_lock(&db->lock);
    if (db->job_count == DB_QUEUE_CAP || db->stopping) { pthread_mutex_unlock(&db->lock); return -1; }
    db->jobs[(db->job_head + db->job_count++) % DB_QUEUE_CAP] = (DbResult){fd, generation, seq, 0};
    pthread_cond_signal(&db->ready); pthread_mutex_unlock(&db->lock);
    return 0;
}
int db_engine_pop(DbEngine *db, DbResult *result) {
    pthread_mutex_lock(&db->lock);
    if (!db->result_count) { pthread_mutex_unlock(&db->lock); return 0; }
    *result = db->results[db->result_head];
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
    close(db->pipefd[0]); close(db->pipefd[1]);
    pthread_cond_destroy(&db->ready); pthread_cond_destroy(&db->result_space);
    pthread_mutex_destroy(&db->lock); free(db->url); free(db);
}
