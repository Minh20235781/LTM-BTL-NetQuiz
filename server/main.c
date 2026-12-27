#include "admin_manager.h"
#include "auth_session.h"
#include "db_engine.h"
#include "exam_manager.h"
#include "exam_rpc.h"
#include "logger.h"
#include "network_engine.h"
#include "protocol.h"
#include "sha256.h"
#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Ngữ cảnh ứng dụng chỉ tồn tại trên luồng chính để điều phối phiên, RBAC và kết quả DB. */
typedef struct {
    DbEngine *db;
    SessionRegistry sessions;
    uint64_t auth_epoch; /* Tăng mỗi khi ADMIN khóa/đổi vai trò/reset mật khẩu để vô hiệu hóa login cũ đang chờ DB. */
} ServerApp;

static int send_error(NetworkServer *srv, int fd, uint64_t gen, uint32_t seq, const char *code) {
    return network_send_packet(srv, fd, gen, RES_ERROR, seq, code, strlen(code));
}

static void audit_log_terminal(const char *action, const char *result, const char *user,
                               const char *ip, const char *detail) {
    char buf[256];
    snprintf(buf, sizeof(buf), "user=%s ip=%s %s",
             (user && *user) ? user : "-",
             (ip && *ip) ? ip : "-",
             detail ? detail : "");
    logger_write(action, result, buf);
}

static void audit_log_both(ServerApp *app, const char *ip, const char *user,
                           const char *action, const char *result, const char *detail) {
    audit_log_terminal(action, result, user, ip, detail);
    if (app && app->db) {
        db_engine_submit_log(app->db, ip, user, action, result, detail);
    }
}

static void log_packed_db_status(const DbResult *res, const char *action,
                                 const char *fail_res, const char *ok_detail) {
    char scratch[512];
    const char *f[3] = {0};
    size_t n = 0;
    if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                               scratch, sizeof(scratch), f, 3, &n) == 0 && n >= 1) {
        int ok = strcmp(f[0], "0") == 0;
        const char *detail = ok ? (ok_detail ? ok_detail : "OK") : (n >= 2 ? f[1] : "ERROR");
        audit_log_terminal(action, ok ? "OK" : fail_res, res->actor_name, res->client_ip, detail);
    }
}

static int submit_packed_job(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                             uint32_t seq, uint8_t opcode, DbJobType type,
                             const char *ip, const char *actor,
                             const char *const *fields, size_t count) {
    char buf[4096];
    size_t len = 0;
    if (protocol_pack_fields(buf, sizeof(buf), fields, count, &len) != 0) {
        OPENSSL_cleanse(buf, sizeof(buf));
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    DbJob job = {
        .type = type,
        .client_fd = fd,
        .client_generation = gen,
        .seq_id = seq,
        .opcode = opcode,
        .epoch = app->auth_epoch,
        .payload = buf,
        .payload_len = len
    };
    if (ip) snprintf(job.client_ip, sizeof(job.client_ip), "%s", ip);
    if (actor) snprintf(job.actor_name, sizeof(job.actor_name), "%s", actor);
    int rc = db_engine_submit(app->db, &job);
    OPENSSL_cleanse(buf, sizeof(buf));
    if (rc != 0) return send_error(srv, fd, gen, seq, "SERVER_BUSY");
    return 0;
}

static void build_exam_json_and_csv(const UserSession *s, char *q_ids_json, size_t qj_cap,
                                    char *ans_json, size_t aj_cap,
                                    char *q_ids_csv, size_t csv_cap,
                                    char *ans_csv, size_t acsv_cap) {
    size_t qp = 0, ap = 0, cp = 0, sp = 0;
    if (q_ids_json && qj_cap > 2) q_ids_json[qp++] = '[';
    if (ans_json && aj_cap > 2) ans_json[ap++] = '{';
    int first_ans = 1;
    for (int i = 0; i < s->total_questions; ++i) {
        if (q_ids_json && qp + 20 < qj_cap)
            qp += (size_t)snprintf(q_ids_json + qp, qj_cap - qp, "%s%d", i ? "," : "", s->question_ids[i]);
        if (q_ids_csv && cp + 20 < csv_cap)
            cp += (size_t)snprintf(q_ids_csv + cp, csv_cap - cp, "%s%d", i ? "," : "", s->question_ids[i]);
        if (ans_csv && sp + 4 < acsv_cap) {
            char opt = s->answers[i] ? s->answers[i] : '-';
            sp += (size_t)snprintf(ans_csv + sp, acsv_cap - sp, "%s%c", i ? "," : "", opt);
        }
        if (ans_json && s->answers[i] && ap + 32 < aj_cap) {
            ap += (size_t)snprintf(ans_json + ap, aj_cap - ap, "%s\"%d\":\"%c\"",
                                   first_ans ? "" : ",", s->question_ids[i], s->answers[i]);
            first_ans = 0;
        }
    }
    if (q_ids_json && qp + 2 <= qj_cap) { q_ids_json[qp++] = ']'; q_ids_json[qp] = '\0'; }
    if (ans_json && ap + 2 <= aj_cap) { ans_json[ap++] = '}'; ans_json[ap] = '\0'; }
    if (q_ids_csv && csv_cap) q_ids_csv[cp] = '\0';
    if (ans_csv && acsv_cap) ans_csv[sp] = '\0';
}

static void submit_exam_grade(ServerApp *app, NetworkServer *srv, UserSession *s,
                              const char *ip, uint32_t seq, int is_auto) {
    if (!s || s->exam_status != EXAM_ACTIVE) return;
    int correct = 0;
    session_grade_answers(s, &correct);
    double score = exam_score(correct, s->total_questions);
    if (score < 0.0) score = 0.0;
    int rem = session_remaining(s, time(NULL));
    int taken = s->duration_sec > rem ? s->duration_sec - rem : 0;

    s->exam_status = EXAM_SUBMITTED;
    s->dirty = 0;

    char q_csv[2048] = {0}, ans_json[2048] = {0};
    build_exam_json_and_csv(s, NULL, 0, ans_json, sizeof(ans_json), q_csv, sizeof(q_csv), NULL, 0);

    char room_s[32], score_s[16], corr_s[16], tot_s[16], taken_s[16];
    snprintf(room_s, sizeof(room_s), "%ld", s->room_id);
    snprintf(score_s, sizeof(score_s), "%.2f", score);
    snprintf(corr_s, sizeof(corr_s), "%d", correct);
    snprintf(tot_s, sizeof(tot_s), "%d", s->total_questions);
    snprintf(taken_s, sizeof(taken_s), "%d", taken);

    const char *mode = s->room_id > 0 ? "EXAM" : "PRACTICE";
    const char *auto_s = is_auto ? "1" : "0";
    char submit_detail[96];
    snprintf(submit_detail, sizeof(submit_detail), "mode=%s score=%s (%s/%s)", mode, score_s, corr_s, tot_s);
    audit_log_terminal(is_auto ? "AUTO_SUBMIT" : (s->room_id > 0 ? "SUBMIT_EXAM" : "SUBMIT_PRACTICE"),
                       "OK", s->username, ip, submit_detail);

    if (app->db) {
        int reply_fd = (is_auto || !srv) ? -1 : s->socket_fd;
        uint64_t reply_gen = (is_auto || !srv) ? 0 : s->socket_gen;
        const char *jf[12] = {
            ip ? ip : "", s->user_id, s->username, mode, room_s,
            score_s, corr_s, tot_s, taken_s, ans_json, q_csv, auto_s
        };
        char jbuf[4096];
        size_t jlen = 0;
        if (protocol_pack_fields(jbuf, sizeof(jbuf), jf, 12, &jlen) == 0) {
            DbJob sjob = {
                .type = DB_JOB_SUBMIT_PRACTICE,
                .client_fd = reply_fd,
                .client_generation = reply_gen,
                .seq_id = seq,
                .opcode = REQ_SUBMIT_EXAM,
                .payload = jbuf,
                .payload_len = jlen
            };
            if (db_engine_submit(app->db, &sjob) != 0 && reply_fd >= 0) {
                send_error(srv, reply_fd, reply_gen, seq, "SERVER_BUSY");
            }
        }
    }
    if (is_auto && srv && s->socket_fd >= 0) {
        char out[128];
        size_t out_len = 0;
        const char *nf[4] = {room_s, score_s, corr_s, tot_s};
        if (protocol_pack_fields(out, sizeof(out), nf, 4, &out_len) == 0)
            network_send_packet(srv, s->socket_fd, s->socket_gen, NOTIFY_TIME_OUT, 0, out, out_len);
    }
}

static void revoke_user_connections(ServerApp *app, NetworkServer *srv, const char *user_id) {
    if (!user_id || !*user_id) return;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &app->sessions.items[i];
        if (!s->active || !s->paper || strcmp(s->user_id,user_id) ||
            s->exam_status == EXAM_SUBMITTED) continue;
        if (s->exam_status == EXAM_ACTIVE) s->remaining_sec = session_remaining(s,time(NULL));
        s->exam_status = EXAM_SUBMITTING;
        s->submit_reason = "SESSION_REVOKED";
        if (s->socket_fd >= 0) network_close_client(srv,s->socket_fd,s->socket_gen);
        s->socket_fd = -1;
    }
    int fds[MAX_SESSIONS];
    uint64_t gens[MAX_SESSIONS];
    size_t n = session_registry_revoke_user(&app->sessions, user_id, fds, gens, MAX_SESSIONS);
    for (size_t i = 0; i < n; ++i)
        network_close_client(srv, fds[i], gens[i]);
}

/* Ngắt phiên theo username. Chỉ luồng chính truy cập danh sách phiên. */
static int kick_session(ServerApp *app, NetworkServer *srv, UserSession *admin,
                        const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[80];
    const char *fields[2];
    size_t count;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), fields, 2, &count) ||
        count != 2 || !auth_username_valid(fields[1])) {
        audit_log_both(app, ip, admin->username, "ADM_KICK_SESSION", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, admin->socket_fd, admin->socket_gen, seq, "INVALID_PAYLOAD");
    }
    const char *target = fields[1];
    if (!strcmp(target, admin->username)) {
        audit_log_both(app, ip, admin->username, "ADM_KICK_SESSION", "DENIED", "SELF");
        return send_error(srv, admin->socket_fd, admin->socket_gen, seq, "PERMISSION_DENIED");
    }
    char id[37] = "";
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &app->sessions.items[i];
        if (s->active && !strcmp(s->username, target)) {
            memcpy(id, s->user_id, sizeof(id));
            break;
        }
    }
    if (*id) revoke_user_connections(app, srv, id);
    audit_log_both(app, ip, admin->username, "ADM_KICK_SESSION", *id ? "OK" : "FAIL", target);
    const char *status = *id ? "0|OK" : "1|OFFLINE";
    return network_send_packet(srv, admin->socket_fd, admin->socket_gen, RES_ADM_KICK_SESSION,
                               seq, status, strlen(status));
}

static int handle_register(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                           const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[2048];
    const char *f[3];
    size_t count = 0;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, "", "REGISTER", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    char full_name[101], salt[17], hash[65];
    int valid = auth_username_valid(f[0]) && auth_password_valid(f[1]) &&
                auth_fullname_valid(f[2], full_name, sizeof(full_name));
    if (!valid) {
        audit_log_both(app, ip, f[0], "REGISTER", "FAIL", "INVALID_INPUT");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *res_f[] = {"2", "INVALID_INPUT"};
        char out[128];
        size_t out_len = 0;
        protocol_pack_fields(out, sizeof(out), res_f, 2, &out_len);
        return network_send_packet(srv, fd, gen, RES_REGISTER, seq, out, out_len);
    }
    if (random_hex(8, salt, sizeof(salt)) != 0 || password_hash(f[1], salt, hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, fd, gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[5] = {ip, f[0], salt, hash, full_name};
    int rc = submit_packed_job(app, srv, fd, gen, seq, REQ_REGISTER, DB_JOB_REGISTER, ip, f[0], job_f, 5);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_login(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                        const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[2];
    size_t count = 0;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 2, &count) != 0 || count != 2 ||
        !auth_username_valid(f[0]) || !*f[1]) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, "", "LOGIN", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    const char *job_f[3] = {ip, f[0], f[1]};
    int rc = submit_packed_job(app, srv, fd, gen, seq, REQ_LOGIN, DB_JOB_LOGIN, ip, f[0], job_f, 3);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_change_pwd(ServerApp *app, NetworkServer *srv, UserSession *sess,
                           const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1152];
    const char *f[3];
    size_t count = 0;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "CHANGE_PWD", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "CHANGE_PWD", "DENIED", "TOKEN_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    if (!auth_password_valid(f[1]) || !auth_password_valid(f[2])) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "CHANGE_PWD", "FAIL", "INVALID_PASSWORD_FORMAT");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    char new_salt[17], new_hash[65];
    if (random_hex(8, new_salt, sizeof(new_salt)) != 0 || password_hash(f[2], new_salt, new_hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[6] = {ip, sess->user_id, sess->username, f[1], new_salt, new_hash};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_CHANGE_PWD, DB_JOB_CHANGE_PWD, ip, sess->username, job_f, 6);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_adm_list_users(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                 const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[6];
    size_t count = 0;
    /* Payload: token | role_filter | status_filter | keyword | limit | offset */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 6, &count) != 0 || count < 1) {
        audit_log_both(app, ip, sess->username, "ADM_LIST_USERS", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        audit_log_both(app, ip, sess->username, "ADM_LIST_USERS", "DENIED", "TOKEN_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    const char *job_f[5] = {
        count > 1 ? f[1] : "ALL",
        count > 2 ? f[2] : "ALL",
        count > 3 ? f[3] : "",
        count > 4 ? f[4] : "100",
        count > 5 ? f[5] : "0"
    };
    return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                             REQ_ADM_LIST_USERS, DB_JOB_ADM_LIST_USERS, ip, sess->username, job_f, 5);
}

static int handle_adm_create_user(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                  const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[2048];
    const char *f[5];
    size_t count = 0;
    /* Payload: token | username | temp_password | full_name | role */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 5, &count) != 0 || count != 5) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "ADM_CREATE_USER", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "ADM_CREATE_USER", "DENIED", "TOKEN_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    char full_name[101], salt[17], hash[65];
    UserRole target_role = admin_role_from_str(f[4]);
    int valid = auth_username_valid(f[1]) && auth_password_valid(f[2]) &&
                auth_fullname_valid(f[3], full_name, sizeof(full_name)) &&
                target_role != ROLE_NONE;
    if (!valid) {
        audit_log_both(app, ip, sess->username, "ADM_CREATE_USER", "FAIL", "INVALID_INPUT");
        OPENSSL_cleanse(scratch, sizeof(scratch));
        const char *err_f[] = {"2", "INVALID_INPUT"};
        char out[128];
        size_t out_len = 0;
        protocol_pack_fields(out, sizeof(out), err_f, 2, &out_len);
        return network_send_packet(srv, sess->socket_fd, sess->socket_gen,
                                   RES_ADM_CREATE_USER, seq, out, out_len);
    }
    if (random_hex(8, salt, sizeof(salt)) != 0 || password_hash(f[2], salt, hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[7] = {ip, sess->username, f[1], salt, hash, full_name, admin_role_to_str(target_role)};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_ADM_CREATE_USER, DB_JOB_ADM_CREATE_USER, ip, sess->username, job_f, 7);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_adm_update_user(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                  const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[4];
    size_t count = 0;
    /* Payload: token | target_username | action (SET_STATUS/SET_ROLE) | value */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 4, &count) != 0 || count != 4) {
        audit_log_both(app, ip, sess->username, "ADM_UPDATE_USER", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        audit_log_both(app, ip, sess->username, "ADM_UPDATE_USER", "DENIED", "TOKEN_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    if (!auth_username_valid(f[1])) {
        audit_log_both(app, ip, sess->username, "ADM_UPDATE_USER", "FAIL", "INVALID_TARGET");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    const char *job_f[6] = {ip, sess->user_id, sess->username, f[1], f[2], f[3]};
    return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                             REQ_ADM_UPDATE_USER, DB_JOB_ADM_UPDATE_USER, ip, sess->username, job_f, 6);
}

static int handle_adm_reset_pwd(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[3];
    size_t count = 0;
    /* Payload: token | target_username | new_temp_password */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "ADM_RESET_PWD", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "ADM_RESET_PWD", "DENIED", "TOKEN_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    if (!auth_username_valid(f[1]) || !auth_password_valid(f[2])) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        audit_log_both(app, ip, sess->username, "ADM_RESET_PWD", "FAIL", "INVALID_INPUT");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    char salt[17], hash[65];
    if (random_hex(8, salt, sizeof(salt)) != 0 || password_hash(f[2], salt, hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[5] = {ip, sess->username, f[1], salt, hash};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_ADM_RESET_PWD, DB_JOB_ADM_RESET_PWD, ip, sess->username, job_f, 5);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_reconnect(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                            const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[256];
    const char *f[2];
    size_t count = 0;
    /* Payload: token | last_room_id */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 2, &count) != 0 || count < 1 ||
        strlen(f[0]) != 32) {
        audit_log_both(app, ip, "", "RECONNECT", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    const char *token = f[0];
    time_t now = time(NULL);
    UserSession *sess = session_registry_find_by_token(&app->sessions, token);
    if (sess) {
        if (sess->room_id != 0 || sess->pending)
            return send_error(srv, fd, gen, seq, "RECONNECT_DENIED");
        if (sess->socket_fd >= 0) {
            audit_log_both(app, ip, sess->username, "RECONNECT", "FAIL", "ALREADY_CONNECTED");
            return send_error(srv, fd, gen, seq, "INVALID_STATE");
        }
        if (sess->exam_status == EXAM_IDLE) {
            if (difftime(now, sess->disconnected_at) >= SESSION_TTL_SEC) {
                audit_log_both(app, ip, sess->username, "RECONNECT", "EXPIRED", "IDLE_TTL_EXPIRED");
                session_registry_remove(&app->sessions, sess);
                const char *exp_f[2] = {"1", "SESSION_EXPIRED"};
                char out[64];
                size_t out_len = 0;
                protocol_pack_fields(out, sizeof(out), exp_f, 2, &out_len);
                return network_send_packet(srv, fd, gen, RES_RECONNECT, seq, out, out_len);
            }
            sess->socket_fd = fd;
            sess->socket_gen = gen;
            sess->last_active_time = now;
            audit_log_both(app, ip, sess->username, "RECONNECT", "OK", "IDLE");
            const char *ok_f[4] = {"0", "0", "0", ""};
            char out[128];
            size_t out_len = 0;
            protocol_pack_fields(out, sizeof(out), ok_f, 4, &out_len);
            return network_send_packet(srv, fd, gen, RES_RECONNECT, seq, out, out_len);
        }
        int rem = session_resume(sess, fd, now);
        if (rem < 0) {
            audit_log_both(app, ip, sess->username, "RECONNECT", "EXPIRED", "EXAM_LIMIT_OR_TTL");
            submit_exam_grade(app, srv, sess, ip, 0, 1);
            const char *exp_f[2] = {"1", "SESSION_EXPIRED"};
            char out[64];
            size_t out_len = 0;
            protocol_pack_fields(out, sizeof(out), exp_f, 2, &out_len);
            return network_send_packet(srv, fd, gen, RES_RECONNECT, seq, out, out_len);
        }
        sess->socket_gen = gen;
        sess->last_active_time = now;
        char rem_s[16], room_s[32], ans_csv[512] = {0};
        snprintf(rem_s, sizeof(rem_s), "%d", rem);
        snprintf(room_s, sizeof(room_s), "%ld", sess->room_id);
        build_exam_json_and_csv(sess, NULL, 0, NULL, 0, NULL, 0, ans_csv, sizeof(ans_csv));
        char detail[96];
        snprintf(detail, sizeof(detail), "rem=%ds disc=%d", rem, sess->disconnect_count);
        audit_log_both(app, ip, sess->username, "RECONNECT", "OK", detail);
        const char *ok_f[4] = {"0", rem_s, room_s, ans_csv};
        char out[1024];
        size_t out_len = 0;
        protocol_pack_fields(out, sizeof(out), ok_f, 4, &out_len);
        return network_send_packet(srv, fd, gen, RES_RECONNECT, seq, out, out_len);
    }

    return send_error(srv, fd, gen, seq, "RECONNECT_DENIED");
}

static int handle_practice(ServerApp *app, NetworkServer *srv, UserSession *sess,
                           const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[512];
    const char *f[5];
    size_t count = 0;
    /* Payload: token | LIST_SUBJECTS  HOẶC  token | subject_code | difficulty | num_questions | duration_min */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 5, &count) != 0 || count < 2) {
        audit_log_both(app, ip, sess->username, "START_PRACTICE", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[1], "LIST_SUBJECTS") == 0) {
        return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                                 REQ_PRACTICE, DB_JOB_LIST_SUBJECTS, ip, sess->username, NULL, 0);
    }
    if (count != 5) {
        audit_log_both(app, ip, sess->username, "START_PRACTICE", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (sess->exam_status == EXAM_ACTIVE || sess->pending || (sess->room_id && sess->exam_status != EXAM_SUBMITTED)) {
        audit_log_both(app, ip, sess->username, "START_PRACTICE", "FAIL", "INVALID_STATE");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_STATE");
    }
    const char *job_f[4] = {f[1], f[2], f[3], f[4]};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_PRACTICE, DB_JOB_START_PRACTICE, ip, sess->username, job_f, 4);
    if (!rc) sess->pending = REQ_PRACTICE;
    return rc;
}

static int handle_update_ans(ServerApp *app, NetworkServer *srv, UserSession *sess,
                             const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[256];
    const char *f[4];
    size_t count = 0;
    /* Payload: token | room_id | q_index | selected_option */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 4, &count) != 0 || count != 4) {
        audit_log_both(app, ip, sess->username, "UPDATE_PRACTICE", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    long room_id = strtol(f[1], NULL, 10);
    int q_idx = atoi(f[2]);
    char opt = f[3][0];
    if (room_id != sess->room_id || strlen(f[3]) != 1 || session_update_answer(sess, q_idx, opt) != 0) {
        audit_log_both(app, ip, sess->username, "UPDATE_PRACTICE", "FAIL", "INVALID_ANSWER");
        const char *bad[2] = {"1", "INVALID_ANSWER"};
        char out[64];
        size_t out_len = 0;
        protocol_pack_fields(out, sizeof(out), bad, 2, &out_len);
        return network_send_packet(srv, sess->socket_fd, sess->socket_gen, RES_UPDATE_ANS, seq, out, out_len);
    }
    char detail[64];
    snprintf(detail, sizeof(detail), "room=%ld q=%d", room_id, q_idx);
    audit_log_both(app, ip, sess->username, "UPDATE_PRACTICE", "OK", detail);
    const char *ok_f[2] = {"0", "OK"};
    char out[64];
    size_t out_len = 0;
    protocol_pack_fields(out, sizeof(out), ok_f, 2, &out_len);
    return network_send_packet(srv, sess->socket_fd, sess->socket_gen, RES_UPDATE_ANS, seq, out, out_len);
}

static int handle_submit_exam(ServerApp *app, NetworkServer *srv, UserSession *sess,
                              const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[3];
    size_t count = 0;
    /* Payload: token | room_id | all_answers_csv (tùy chọn để đồng bộ lần cuối) */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count < 2) {
        audit_log_both(app, ip, sess->username, "SUBMIT_EXAM", "FAIL", "INVALID_PAYLOAD");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    long room_id = strtol(f[1], NULL, 10);
    if (room_id != sess->room_id) {
        audit_log_both(app, ip, sess->username, "SUBMIT_EXAM", "FAIL", "ROOM_MISMATCH");
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_STATE");
    }
    if (count == 3 && *f[2]) {
        const char *p = f[2];
        for (int i = 0; i < sess->total_questions && *p; ++i) {
            char opt = *p;
            if (opt >= 'A' && opt <= 'D') sess->answers[i] = opt;
            else if (opt == '-') sess->answers[i] = 0;
            const char *comma = strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
    }
    submit_exam_grade(app, srv, sess, ip, seq, 0);
    return 0;
}

static int handle_view_history(ServerApp *app, NetworkServer *srv, UserSession *sess,
                               const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[48];
    const char *fields[2];
    size_t count;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), fields, 2, &count))
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    const char *offset = count == 2 ? fields[1] : "0";
    if (!*offset || strlen(offset) > 9 || strspn(offset, "0123456789") != strlen(offset))
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    const char *job_f[] = {sess->user_id, offset};
    return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                             REQ_VIEW_HISTORY, DB_JOB_VIEW_HISTORY, ip, sess->username, job_f, 2);
}

static int extract_leading_token(const uint8_t *payload, size_t len, char token_out[33]) {
    if (!payload || len < 32) return -1;
    size_t tok_len = 0;
    while (tok_len < len && tok_len < 33 && payload[tok_len] != '|') {
        if (payload[tok_len] == '\\' || payload[tok_len] == '\0') return -1;
        ++tok_len;
    }
    if (tok_len != 32) return -1;
    memcpy(token_out, payload, 32);
    token_out[32] = '\0';
    return 0;
}

static int submit_rpc(ServerApp *app, NetworkServer *srv, UserSession *sess,
                      const PacketHeader *h, const uint8_t *payload,
                      const RoomAudit *audit, DbJobType type) {
    int fd = sess->socket_fd;
    uint64_t gen = sess->socket_gen;
    size_t token_size = strlen(sess->token);
    /* auth_check_request đã kiểm tra token. Phần còn lại chỉ chứa dữ liệu nghiệp vụ. */
    if (type == DB_JOB_ROOM && h->payload_len == token_size) {
        room_audit_error(app->db, audit, "INVALID_PAYLOAD");
        return send_error(srv, fd, gen, h->seq_id, "INVALID_PAYLOAD");
    }
    size_t start = token_size + (h->payload_len > token_size);
    DbJob job = {.type = type, .client_fd = fd, .client_generation = gen,
        .seq_id = h->seq_id, .opcode = h->opcode, .room_role = sess->role,
        .payload = (char *)payload + start,
        .payload_len = h->payload_len - start};
    memcpy(job.exam_token, sess->token, sizeof(job.exam_token));
    if (h->opcode == REQ_ADM_STATS) {
        for (int i = 0; i < MAX_SESSIONS; i++) {
            UserSession *s = &app->sessions.items[i];
            if (s->active && s->socket_fd >= 0) job.online_sessions++;
        }
    }
    job.audit = *audit;
    memcpy(job.room_user_id, sess->user_id, sizeof(job.room_user_id));
    if (db_engine_submit(app->db, &job)) {
        room_audit_error(app->db, audit, "SERVER_BUSY");
        return send_error(srv, fd, gen, h->seq_id, "SERVER_BUSY");
    }
    return 0;
}

static int app_on_packet(NetworkServer *srv, int fd, uint64_t gen, const char *ip,
                         const PacketHeader *h, const uint8_t *payload, void *user_data) {
    ServerApp *app = user_data;
    if (h->opcode == REQ_PING) {
        if (h->payload_len == 2 && !memcmp(payload, "DB", 2)) {
            if (!app->db) return send_error(srv, fd, gen, h->seq_id, "DB_DISABLED");
            if (db_engine_submit_health(app->db, fd, gen, h->seq_id))
                return send_error(srv, fd, gen, h->seq_id, "SERVER_BUSY");
            return 0;
        }
        return network_send_packet(srv, fd, gen, RES_PONG, h->seq_id, payload, h->payload_len);
    }

    UserSession *sess = session_registry_find_by_fd(&app->sessions, fd, gen);
    RoomAudit audit = room_audit_context(sess, ip, h->opcode, h->seq_id);
    if (sess) sess->last_active_time = time(NULL);

    char tok[33] = {0};
    const char *tok_ptr = NULL;
    if (sess && extract_leading_token(payload, h->payload_len, tok) == 0)
        tok_ptr = tok;

    const char *err_code = "PERMISSION_DENIED";
    if (auth_check_request(h->opcode, sess, tok_ptr, &err_code) != 0) {
        char detail[128];
        snprintf(detail, sizeof(detail), "opcode=0x%02x err=%s", h->opcode, err_code);
        if (audit.action) {
            int wrong_token = sess && auth_can_execute(h->opcode, sess->role) &&
                              (!tok_ptr || strcmp(tok_ptr, sess->token));
            room_audit_error(app->db, &audit, wrong_token ? "INVALID_TOKEN" : err_code);
        }
        else audit_log_both(app, ip, sess ? sess->username : "", "ACCESS", "DENIED", detail);
        return send_error(srv, fd, gen, h->seq_id, err_code);
    }

    /* Sau yêu cầu tiếp theo, client đã nhận kết quả rời sảnh. */
    if (sess) sess->left_room_id = 0;
    if (h->opcode == REQ_LOGOUT) {
        if (sess) {
            if (sess->pending || (sess->paper && sess->exam_status != EXAM_SUBMITTED))
                return send_error(srv, fd, gen, h->seq_id, "EXAM_IN_PROGRESS");
            audit_log_both(app, ip, sess->username, "LOGOUT", "OK", "User logged out");
            session_registry_remove(&app->sessions, sess);
        }
        return network_send_packet(srv, fd, gen, RES_PONG, h->seq_id, "LOGOUT_OK", 9);
    }

    if (h->opcode == REQ_RECONNECT) {
        if (extract_leading_token(payload, h->payload_len, tok) != 0)
            return send_error(srv, fd, gen, h->seq_id, "INVALID_PAYLOAD");
        if (h->payload_len == 32 || (h->payload_len == 34 && !memcmp(payload + 32, "|0", 2)))
            return handle_reconnect(app, srv, fd, gen, ip, h->seq_id, payload, h->payload_len);
    }

    if (!app->db) {
        room_audit_error(NULL, &audit, "DB_DISABLED");
        return send_error(srv, fd, gen, h->seq_id, "DB_DISABLED");
    }
    if (sess && !sess->room_id && sess->exam_status == EXAM_ACTIVE) {
        if (h->opcode == REQ_UPDATE_ANS)
            return handle_update_ans(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
        if (h->opcode == REQ_SUBMIT_EXAM)
            return handle_submit_exam(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    }

    switch (h->opcode) {
    case REQ_LEAVE_ROOM:
    case REQ_JOIN_ROOM:
    case REQ_START_ROOM:
    case REQ_EXAM_READY:
    case REQ_ADM_CLOSE_ROOM:
    case REQ_RECONNECT:
    case ACK_EXAM_RCV:
    case REQ_UPDATE_ANS:
    case REQ_SUBMIT_EXAM:
        if (!app->sessions.restored) {
            room_audit_error(app->db, &audit, "RESTORING");
            return send_error(srv,fd,gen,h->seq_id,"RESTORING");
        }
        return exam_request(srv,app->db,&app->sessions,sess,fd,gen,h,payload,&audit);
    case REQ_NOTIFICATIONS:
    case REQ_LIST_SUBJECTS:
    case REQ_ADM_SAVE_SUBJECT:
    case REQ_LIST_QUESTIONS:
    case REQ_ADD_QUESTION:
    case REQ_EDIT_QUESTION:
    case REQ_SUBMIT_REVIEW:
    case REQ_REVIEW_QUES:
    case REQ_ADM_VIEW_LOGS:
    case REQ_ADM_STATS:
        return submit_rpc(app, srv, sess, h, payload, &audit, DB_JOB_DASHBOARD);
    case REQ_LIST_ROOMS:
    case REQ_VIEW_RESULTS:
    case REQ_CREATE_ROOM:
    case REQ_LIST_STUDENTS:
    case REQ_ASSIGN_STUDENTS:
        return submit_rpc(app, srv, sess, h, payload, &audit, DB_JOB_ROOM);
    case REQ_REGISTER:
        return handle_register(app, srv, fd, gen, ip, h->seq_id, payload, h->payload_len);
    case REQ_LOGIN:
        return handle_login(app, srv, fd, gen, ip, h->seq_id, payload, h->payload_len);
    case REQ_CHANGE_PWD:
        return handle_change_pwd(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_PRACTICE:
        return handle_practice(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_VIEW_HISTORY:
        return handle_view_history(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_KICK_SESSION:
        return kick_session(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_LIST_USERS:
        return handle_adm_list_users(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_CREATE_USER:
        return handle_adm_create_user(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_UPDATE_USER:
        return handle_adm_update_user(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_RESET_PWD:
        return handle_adm_reset_pwd(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    default: {
        char detail[64];
        snprintf(detail, sizeof(detail), "opcode=0x%02x NOT_IMPLEMENTED", h->opcode);
        audit_log_both(app, ip, sess ? sess->username : "", "REQUEST", "FAIL", detail);
        return send_error(srv, fd, gen, h->seq_id, "NOT_IMPLEMENTED");
    }
    }
}

static void app_on_db_result(NetworkServer *srv, const DbResult *res, void *user_data) {
    ServerApp *app = user_data;
    if (res->type == DB_JOB_START_PRACTICE) {
        UserSession *s = session_registry_find_by_fd(&app->sessions, res->client_fd, res->client_generation);
        if (!s || s->pending != REQ_PRACTICE) return;
        s->pending = 0;
    }
    if (res->type == DB_JOB_EXAM) {
        exam_result(srv,app->db,&app->sessions,res);
        return;
    }
    if (res->type == DB_JOB_HEALTH) {
        const char *text = res->ok ? "DB_OK" : "DB_ERROR";
        network_send_packet(srv, res->client_fd, res->client_generation,
                            res->ok ? RES_PONG : RES_ERROR, res->seq_id, text, strlen(text));
        return;
    }
    if ((res->type == DB_JOB_ROOM || res->type == DB_JOB_DASHBOARD) && res->audit.action) {
        if (!res->ok || !res->payload) room_audit_error(app->db, &res->audit, "DB_ERROR");
        else if (res->opcode == RES_ERROR) room_audit_error(app->db, &res->audit, res->payload);
        else room_audit_write(app->db, &res->audit, "OK", res->audit_detail);
    }
    if (!res->ok || !res->payload) {
        char err_detail[48];
        snprintf(err_detail, sizeof(err_detail), "opcode=0x%02x DB_ERROR", res->opcode);
        audit_log_terminal("DB_JOB", "ERROR", res->actor_name, res->client_ip, err_detail);
        send_error(srv, res->client_fd, res->client_generation, res->seq_id, "DB_ERROR");
        return;
    }
    if (res->type == DB_JOB_ROOM || res->type == DB_JOB_DASHBOARD) {
        UserSession *viewer = session_registry_find_by_fd(&app->sessions, res->client_fd, res->client_generation);
        if (viewer && !strcmp(viewer->token, res->exam_token)) {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                res->opcode, res->seq_id, res->payload, res->payload_len);
        }
        return;
    }

    if (res->type == DB_JOB_REGISTER) {
        log_packed_db_status(res, "REGISTER", "FAIL", "Self-registered STUDENT");
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_REGISTER, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_LOGIN) {
        /* P1: Bỏ qua nếu client đã ngắt kết nối trong lúc chờ DB worker để tránh rò rỉ session. */
        if (!network_client_alive(srv, res->client_fd, res->client_generation)) {
            audit_log_both(app, res->client_ip, res->actor_name,
                           "LOGIN", "DROPPED", "Client disconnected before DB reply");
            return;
        }
        char scratch[1024];
        const char *f[6];
        size_t n = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 6, &n) != 0 || n < 2) {
            audit_log_terminal("LOGIN", "ERROR", res->actor_name, res->client_ip, "UNPACK_ERROR");
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "DB_ERROR");
            return;
        }
        if (strcmp(f[0], "0") != 0 || n != 6) {
            const char *st = (strstr(f[1], "LOCKED") || strstr(f[1], "PENDING")) ? "DENIED" : "FAIL";
            audit_log_terminal("LOGIN", st, res->actor_name, res->client_ip, f[1]);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_LOGIN, res->seq_id, res->payload, res->payload_len);
            return;
        }
        /* P2: Nếu có thao tác quản trị (khóa/đổi role/reset pwd) xảy ra sau lúc gửi job login, từ chối kết quả cũ. */
        if (res->epoch != app->auth_epoch) {
            audit_log_both(app, res->client_ip, f[2], "LOGIN", "STALE", "ACCOUNT_UPDATED_RETRY");
            const char *stale_f[2] = {"1", "ACCOUNT_UPDATED_RETRY"};
            char out[128];
            size_t out_len = 0;
            protocol_pack_fields(out, sizeof(out), stale_f, 2, &out_len);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_LOGIN, res->seq_id, out, out_len);
            return;
        }
        UserRole role = (UserRole)atoi(f[3]);
        UserSession *current = session_registry_find_by_fd(&app->sessions,res->client_fd,res->client_generation);
        if (current && (current->pending || current->room_id)) {
            send_error(srv,res->client_fd,res->client_generation,res->seq_id,"EXAM_IN_PROGRESS");
            return;
        }
        for (size_t i = 0; i < MAX_SESSIONS; ++i) {
            UserSession *other = &app->sessions.items[i];
            if (other->active && other->room_id && !strcmp(other->user_id,f[1]) &&
                other->exam_status != EXAM_SUBMITTED) {
                /* Xác thực lại trên socket mới, giữ đồng hồ đóng băng đến REQ_RECONNECT. */
                time_t now = time(NULL);
                if (role == ROLE_STUDENT && other->role == role && !atoi(f[4]) &&
                    !current && other->socket_fd < 0 && other->paused && other->paper &&
                    (other->exam_status == EXAM_PREPARING ||
                     (other->exam_status == EXAM_ACTIVE && !session_autosubmit_due(other, now)) ||
                     (other->exam_status == EXAM_WAIT_ACK &&
                      difftime(now, other->disconnected_at) < SESSION_TTL_SEC))) {
                    char room[24], response[1024];
                    snprintf(room, sizeof(room), "%ld", other->room_id);
                    const char *fields[] = {"0", other->token, f[3], f[4], f[5], room};
                    size_t length;
                    if (protocol_pack_fields(response, sizeof(response), fields, 6, &length))
                        send_error(srv, res->client_fd, res->client_generation, res->seq_id, "INTERNAL_ERROR");
                    else
                        network_send_packet(srv, res->client_fd, res->client_generation,
                                            RES_LOGIN, res->seq_id, response, length);
                    return;
                }
                /* Cho phép đăng nhập lại sau khi mất kết nối trong sảnh chờ. */
                if (other->exam_status == EXAM_IDLE && other->socket_fd < 0 &&
                    !other->pending && !other->paper) {
                    /* Giữ token của thành viên nếu job bắt đầu phòng đã lấy danh sách sảnh. */
                    for (size_t j = 0; j < MAX_SESSIONS; ++j) {
                        UserSession *owner = &app->sessions.items[j];
                        if (owner->active && owner->room_id == other->room_id &&
                            owner->pending == REQ_START_ROOM) {
                            send_error(srv, res->client_fd, res->client_generation,
                                       res->seq_id, "ROOM_BUSY_OR_EMPTY");
                            return;
                        }
                    }
                    session_registry_remove(&app->sessions, other);
                    continue;
                }
                send_error(srv,res->client_fd,res->client_generation,res->seq_id,"EXAM_IN_PROGRESS");
                return;
            }
        }
        int must_change = atoi(f[4]) ? 1 : 0;
        char token[33];
        UserSession *sess = session_registry_create(&app->sessions, f[1], f[2], f[5], role, must_change,
                                                    res->client_fd, res->client_generation, time(NULL), token);
        if (!sess) {
            audit_log_both(app, res->client_ip, f[2], "LOGIN", "FAIL", "SERVER_BUSY");
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "SERVER_BUSY");
            return;
        }
        const char *reply_f[5] = {"0", token, f[3], f[4], f[5]};
        char out[1024];
        size_t out_len = 0;
        if (protocol_pack_fields(out, sizeof(out), reply_f, 5, &out_len) != 0 ||
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_LOGIN, res->seq_id, out, out_len) != 0) {
            /* Không xếp được phản hồi vào hàng đợi gửi -> dọn session ngay để tránh rò rỉ. */
            audit_log_both(app, res->client_ip, f[2], "LOGIN", "FAIL", "SEND_FAILED");
            session_registry_remove(&app->sessions, sess);
            network_close_client(srv, res->client_fd, res->client_generation);
            return;
        }
        snprintf(sess->ip, sizeof(sess->ip), "%s", res->client_ip);
        audit_log_terminal("LOGIN", "OK", sess->username, res->client_ip, admin_role_to_str(role));
        return;
    }

    if (res->type == DB_JOB_CHANGE_PWD) {
        char scratch[256];
        const char *f[2];
        size_t n = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 2, &n) == 0 && n == 2) {
            int ok = strcmp(f[0], "0") == 0;
            if (ok) {
                UserSession *sess = session_registry_find_by_fd(&app->sessions,
                                                                 res->client_fd, res->client_generation);
                if (sess) sess->must_change_pwd = 0;
            }
            audit_log_terminal("CHANGE_PWD", ok ? "OK" : "FAIL",
                               res->actor_name, res->client_ip, ok ? "Password updated" : f[1]);
        }
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_CHANGE_PWD, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_ADM_LIST_USERS) {
        /* Chèn thêm trạng thái online/offline từ SessionRegistry trên luồng chính cho từng user. */
        enum { IN_ROW = 7, OUT_ROW = 8, HEADER_F = 3, MAX_ROWS = 100 };
        char *scratch = malloc(MAX_PAYLOAD_SIZE + 1);
        char *out_buf = malloc(MAX_PAYLOAD_SIZE + 1);
        if (!scratch || !out_buf) {
            free(scratch); free(out_buf);
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "SERVER_BUSY");
            return;
        }
        const char *in_fields[HEADER_F + MAX_ROWS * IN_ROW];
        const char *out_fields[HEADER_F + MAX_ROWS * OUT_ROW];
        size_t count = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, MAX_PAYLOAD_SIZE + 1, in_fields,
                                   HEADER_F + MAX_ROWS * IN_ROW, &count) != 0 ||
            count < HEADER_F || strcmp(in_fields[0], "0") != 0) {
            audit_log_both(app, res->client_ip, res->actor_name, "ADM_LIST_USERS", "FAIL",
                           (count >= 2 && in_fields[1]) ? in_fields[1] : "ERROR");
            free(scratch); free(out_buf);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_ADM_LIST_USERS, res->seq_id, res->payload, res->payload_len);
            return;
        }
        int nrows = atoi(in_fields[2]);
        if (nrows < 0) nrows = 0;
        if ((size_t)(HEADER_F + nrows * IN_ROW) > count)
            nrows = (int)((count - HEADER_F) / IN_ROW);

        out_fields[0] = "0";
        out_fields[1] = in_fields[1];
        out_fields[2] = in_fields[2];
        for (int i = 0; i < nrows; ++i) {
            const char **src = &in_fields[HEADER_F + i * IN_ROW];
            const char **dst = &out_fields[HEADER_F + i * OUT_ROW];
            dst[0] = src[1]; /* username */
            dst[1] = src[2]; /* full_name */
            dst[2] = src[3]; /* role */
            dst[3] = src[4]; /* status */
            dst[4] = session_registry_is_user_online(&app->sessions, src[0]) ? "1" : "0";
            dst[5] = src[5]; /* must_change_pwd */
            dst[6] = src[6]; /* last_login */
            dst[7] = src[0]; /* user_id */
        }
        char list_detail[48];
        snprintf(list_detail, sizeof(list_detail), "rows=%d total=%s", nrows, in_fields[1]);
        audit_log_both(app, res->client_ip, res->actor_name, "ADM_LIST_USERS", "OK", list_detail);
        size_t out_len = 0;
        if (protocol_pack_fields(out_buf, MAX_PAYLOAD_SIZE + 1, out_fields,
                                 HEADER_F + (size_t)nrows * OUT_ROW, &out_len) == 0) {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_ADM_LIST_USERS, res->seq_id, out_buf, out_len);
        } else {
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "SERVER_BUSY");
        }
        free(scratch);
        free(out_buf);
        return;
    }

    if (res->type == DB_JOB_ADM_CREATE_USER) {
        log_packed_db_status(res, "ADM_CREATE_USER", "FAIL", "Created user");
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_ADM_CREATE_USER, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_ADM_UPDATE_USER || res->type == DB_JOB_ADM_RESET_PWD) {
        char scratch[256];
        const char *f[3];
        size_t n = 0;
        uint8_t out_op = (res->type == DB_JOB_ADM_UPDATE_USER) ? RES_ADM_UPDATE_USER : RES_ADM_RESET_PWD;
        const char *act = (res->type == DB_JOB_ADM_UPDATE_USER) ? "ADM_UPDATE_USER" : "ADM_RESET_PWD";
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 3, &n) == 0 && n == 3) {
            const char *st = strcmp(f[0], "0") == 0 ? "OK" : (strcmp(f[0], "2") == 0 ? "DENIED" : "FAIL");
            audit_log_terminal(act, st, res->actor_name, res->client_ip, f[2]);
            if (strcmp(f[0], "0") == 0 && *f[1]) {
                /* Vô hiệu hóa các login đang chờ DB từ trước thời điểm quản trị và thu hồi mọi phiên hiện có. */
                ++app->auth_epoch;
                revoke_user_connections(app, srv, f[1]);
            }
            const char *reply_f[2] = {f[0], f[2]};
            char out[256];
            size_t out_len = 0;
            protocol_pack_fields(out, sizeof(out), reply_f, 2, &out_len);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                out_op, res->seq_id, out, out_len);
        } else {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                out_op, res->seq_id, res->payload, res->payload_len);
        }
        return;
    }

    if (res->type == DB_JOB_LIST_SUBJECTS) {
        audit_log_both(app, res->client_ip, res->actor_name, "LIST_SUBJECTS", "OK", "Loaded subjects");
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_PRACTICE, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_START_PRACTICE) {
        if (!network_client_alive(srv, res->client_fd, res->client_generation)) return;
        UserSession *sess = session_registry_find_by_fd(&app->sessions,
                                                         res->client_fd, res->client_generation);
        if (!sess) {
            audit_log_both(app, res->client_ip, res->actor_name, "START_PRACTICE", "DENIED", "NO_SESSION");
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "PERMISSION_DENIED");
            return;
        }
        enum { HEADER_F = 3, IN_ROW = 7, OUT_ROW = 6, MAX_ROWS = 30 };
        char *scratch = malloc(MAX_PAYLOAD_SIZE + 1);
        char *out_buf = malloc(MAX_PAYLOAD_SIZE + 1);
        if (!scratch || !out_buf) {
            free(scratch); free(out_buf);
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "SERVER_BUSY");
            return;
        }
        const char *in_f[HEADER_F + MAX_ROWS * IN_ROW];
        const char *out_f[HEADER_F + MAX_ROWS * OUT_ROW];
        size_t count = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, MAX_PAYLOAD_SIZE + 1, in_f,
                                   HEADER_F + MAX_ROWS * IN_ROW, &count) != 0 ||
            count < 2 || strcmp(in_f[0], "0") != 0) {
            audit_log_both(app, res->client_ip, sess->username, "START_PRACTICE", "FAIL",
                           count >= 2 ? in_f[1] : "ERROR");
            free(scratch); free(out_buf);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_PRACTICE, res->seq_id, res->payload, res->payload_len);
            return;
        }
        int dur_sec = atoi(in_f[1]);
        int nrows = atoi(in_f[2]);
        if (nrows <= 0 || nrows > MAX_ROWS || (size_t)(HEADER_F + nrows * IN_ROW) > count) {
            free(scratch); free(out_buf);
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "DB_ERROR");
            return;
        }
        time_t now = time(NULL);
        free(sess->paper);
        sess->paper = NULL;
        sess->room_id = 0;
        sess->exam_status = EXAM_ACTIVE;
        sess->duration_sec = dur_sec;
        sess->exam_end_at = now + dur_sec;
        sess->remaining_sec = dur_sec;
        sess->paused = 0;
        sess->disconnect_count = 0;
        sess->total_questions = nrows;
        sess->dirty = 1;
        memset(sess->answers, 0, sizeof(sess->answers));
        memset(sess->correct_opts, 0, sizeof(sess->correct_opts));

        out_f[0] = "0";
        out_f[1] = in_f[1];
        out_f[2] = in_f[2];
        for (int i = 0; i < nrows; ++i) {
            const char **src = &in_f[HEADER_F + i * IN_ROW];
            const char **dst = &out_f[HEADER_F + i * OUT_ROW];
            sess->question_ids[i] = atoi(src[0]);
            sess->correct_opts[i] = src[6][0];
            /* Gửi sang client KHÔNG kèm đáp án đúng hay giải thích. */
            for (int c = 0; c < OUT_ROW; ++c) dst[c] = src[c];
        }
        size_t out_len = 0;
        if (protocol_pack_fields(out_buf, MAX_PAYLOAD_SIZE + 1, out_f,
                                 HEADER_F + (size_t)nrows * OUT_ROW, &out_len) == 0) {
            char pdetail[64];
            snprintf(pdetail, sizeof(pdetail), "questions=%d dur=%ds", nrows, dur_sec);
            audit_log_both(app, res->client_ip, sess->username, "START_PRACTICE", "OK", pdetail);
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_PRACTICE, res->seq_id, out_buf, out_len);
        } else {
            sess->exam_status = EXAM_IDLE;
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "SERVER_BUSY");
        }
        free(scratch);
        free(out_buf);
        return;
    }

    if (res->type == DB_JOB_SUBMIT_PRACTICE) {
        if (res->client_fd >= 0) {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_SUBMIT_EXAM, res->seq_id, res->payload, res->payload_len);
        }
        return;
    }

    if (res->type == DB_JOB_VIEW_HISTORY) {
        int ok = res->payload_len >= 2 && res->payload[0] == '0' && res->payload[1] == '|';
        char count_tok[16] = "0";
        if (ok) {
            size_t pos = 2, out = 0;
            while (pos < res->payload_len && res->payload[pos] != '|' && out + 1 < sizeof(count_tok))
                count_tok[out++] = res->payload[pos++];
            count_tok[out] = '\0';
        }
        char hdetail[64];
        snprintf(hdetail, sizeof(hdetail), ok ? "rows=%s" : "VIEW_HISTORY_ERROR", ok ? count_tok : "");
        audit_log_both(app, res->client_ip, res->actor_name, "VIEW_HISTORY", ok ? "OK" : "FAIL", hdetail);
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_VIEW_HISTORY, res->seq_id, res->payload, res->payload_len);
        return;
    }

}

static void app_on_disconnect(NetworkServer *srv, int fd, uint64_t gen,
                              const char *ip, void *user_data) {
    (void)srv;
    ServerApp *app = user_data;
    UserSession *sess = session_registry_find_by_fd(&app->sessions, fd, gen);
    if (!sess) return;
    if (sess->pending == REQ_PRACTICE) sess->pending = 0;
    if (sess->room_id || sess->pending || sess->paper) {
        exam_disconnect(&app->sessions, sess);
    } else if (sess->exam_status == EXAM_ACTIVE) {
        session_freeze(sess, time(NULL));
        audit_log_both(app, ip, sess->username, "DISCONNECT_FROZEN", "OK", "PRACTICE");
    } else {
        sess->socket_fd = -1;
        sess->disconnected_at = time(NULL);
    }
}

static void app_on_tick(NetworkServer *srv, time_t now, void *user_data) {
    ServerApp *app = user_data;
    exam_tick(srv, app->db, &app->sessions, now);
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &app->sessions.items[i];
        if (!s->active || s->paper || s->room_id || s->pending) continue;
        if (session_autosubmit_due(s, now)) submit_exam_grade(app, srv, s, s->ip, 0, 1);
        if (s->exam_status != EXAM_ACTIVE && s->socket_fd < 0 &&
            difftime(now, s->disconnected_at) >= SESSION_TTL_SEC)
            session_registry_remove(&app->sessions, s);
    }
}

static void usage(const char *name) {
    printf("Usage: %s [PORT]\n       %s --no-db [PORT]\n"
           "       %s --check-db\n       %s --create-admin USERNAME\n"
           "DATABASE_URL is required unless --no-db is used. SERVER_HOST defaults to 127.0.0.1.\n",
           name, name, name, name);
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--help")) { usage(argv[0]); return 0; }
    const char *url = getenv("DATABASE_URL");
    if (argc == 2 && !strcmp(argv[1], "--check-db")) return db_check(url);
    if (argc == 3 && !strcmp(argv[1], "--create-admin")) return db_create_admin(url, argv[2]);
    int no_db = argc > 1 && !strcmp(argv[1], "--no-db");
    int position = no_db ? 2 : 1;
    if (argc > position + 1) { usage(argv[0]); return 1; }
    const char *port_text = argc > position ? argv[position] : getenv("SERVER_PORT");
    unsigned short port;
    if (protocol_parse_port(port_text ? port_text : "8888", &port)) { fprintf(stderr, "Invalid port.\n"); return 1; }
    if (!no_db && (!url || !*url)) { fprintf(stderr, "Set DATABASE_URL or use --no-db for TCP smoke mode.\n"); return 1; }
    const char *host = getenv("SERVER_HOST");
    if (!host || !*host) host = "127.0.0.1";
    mkdir("logs", 0700);
    if (logger_open("logs/server_activity.log")) { perror("logs/server_activity.log"); return 1; }
    DbEngine *db = no_db ? NULL : db_engine_start(url);
    if (!no_db && !db) { logger_write("START", "ERROR", "DB workers could not start"); logger_close(); return 1; }
    logger_write("START", "OK", no_db ? "TCP smoke mode; no database" : "DB worker pool ready; connection verified on first DB job");

    ServerApp app = { .db = db, .auth_epoch = 1 };
    session_registry_init(&app.sessions);
    exam_tick(NULL,db,&app.sessions,time(NULL));
    NetworkCallbacks callbacks = {
        .on_packet = app_on_packet,
        .on_db_result = app_on_db_result,
        .on_disconnect = app_on_disconnect,
        .on_tick = app_on_tick,
        .user_data = &app
    };
    int rc = network_run_with_callbacks(host, port, db, &callbacks);
    db_engine_stop(db);
    for (size_t i = 0; i < MAX_SESSIONS; ++i)
        session_registry_remove(&app.sessions,&app.sessions.items[i]);
    logger_close(); return rc;
}
