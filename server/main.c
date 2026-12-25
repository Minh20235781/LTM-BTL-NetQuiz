#include "admin_manager.h"
#include "auth_session.h"
#include "db_engine.h"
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

static int submit_packed_job(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                             uint32_t seq, uint8_t opcode, DbJobType type,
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
    int rc = db_engine_submit(app->db, &job);
    OPENSSL_cleanse(buf, sizeof(buf));
    if (rc != 0) return send_error(srv, fd, gen, seq, "SERVER_BUSY");
    return 0;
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

static int handle_register(ServerApp *app, NetworkServer *srv, int fd, uint64_t gen,
                           const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[2048];
    const char *f[3];
    size_t count = 0;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    char full_name[101], salt[17], hash[65];
    int valid = auth_username_valid(f[0]) && auth_password_valid(f[1]) &&
                auth_fullname_valid(f[2], full_name, sizeof(full_name));
    if (!valid) {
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
    int rc = submit_packed_job(app, srv, fd, gen, seq, REQ_REGISTER, DB_JOB_REGISTER, job_f, 5);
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
        return send_error(srv, fd, gen, seq, "INVALID_PAYLOAD");
    }
    const char *job_f[3] = {ip, f[0], f[1]};
    int rc = submit_packed_job(app, srv, fd, gen, seq, REQ_LOGIN, DB_JOB_LOGIN, job_f, 3);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_change_pwd(ServerApp *app, NetworkServer *srv, UserSession *sess,
                           const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[3];
    size_t count = 0;
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    if (!auth_password_valid(f[1]) || !auth_password_valid(f[2])) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    char new_salt[17], new_hash[65];
    if (random_hex(8, new_salt, sizeof(new_salt)) != 0 || password_hash(f[2], new_salt, new_hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[6] = {ip, sess->user_id, sess->username, f[1], new_salt, new_hash};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_CHANGE_PWD, DB_JOB_CHANGE_PWD, job_f, 6);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_adm_list_users(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                 uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[6];
    size_t count = 0;
    /* Payload: token | role_filter | status_filter | keyword | limit | offset */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 6, &count) != 0 || count < 1)
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    if (strcmp(f[0], sess->token) != 0)
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    const char *job_f[5] = {
        count > 1 ? f[1] : "ALL",
        count > 2 ? f[2] : "ALL",
        count > 3 ? f[3] : "",
        count > 4 ? f[4] : "100",
        count > 5 ? f[5] : "0"
    };
    return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                             REQ_ADM_LIST_USERS, DB_JOB_ADM_LIST_USERS, job_f, 5);
}

static int handle_adm_create_user(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                  const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[2048];
    const char *f[5];
    size_t count = 0;
    /* Payload: token | username | temp_password | full_name | role */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 5, &count) != 0 || count != 5) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    char full_name[101], salt[17], hash[65];
    UserRole target_role = admin_role_from_str(f[4]);
    int valid = auth_username_valid(f[1]) && auth_password_valid(f[2]) &&
                auth_fullname_valid(f[3], full_name, sizeof(full_name)) &&
                target_role != ROLE_NONE;
    if (!valid) {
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
                               REQ_ADM_CREATE_USER, DB_JOB_ADM_CREATE_USER, job_f, 7);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
}

static int handle_adm_update_user(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                  const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[4];
    size_t count = 0;
    /* Payload: token | target_username | action (SET_STATUS/SET_ROLE) | value */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 4, &count) != 0 || count != 4)
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    if (strcmp(f[0], sess->token) != 0)
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    if (!auth_username_valid(f[1]))
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    const char *job_f[6] = {ip, sess->user_id, sess->username, f[1], f[2], f[3]};
    return submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                             REQ_ADM_UPDATE_USER, DB_JOB_ADM_UPDATE_USER, job_f, 6);
}

static int handle_adm_reset_pwd(ServerApp *app, NetworkServer *srv, UserSession *sess,
                                const char *ip, uint32_t seq, const uint8_t *payload, size_t len) {
    char scratch[1024];
    const char *f[3];
    size_t count = 0;
    /* Payload: token | target_username | new_temp_password */
    if (protocol_unpack_fields(payload, len, scratch, sizeof(scratch), f, 3, &count) != 0 || count != 3) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    if (strcmp(f[0], sess->token) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "PERMISSION_DENIED");
    }
    if (!auth_username_valid(f[1]) || !auth_password_valid(f[2])) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INVALID_PAYLOAD");
    }
    char salt[17], hash[65];
    if (random_hex(8, salt, sizeof(salt)) != 0 || password_hash(f[2], salt, hash) != 0) {
        OPENSSL_cleanse(scratch, sizeof(scratch));
        return send_error(srv, sess->socket_fd, sess->socket_gen, seq, "INTERNAL_ERROR");
    }
    const char *job_f[5] = {ip, sess->username, f[1], salt, hash};
    int rc = submit_packed_job(app, srv, sess->socket_fd, sess->socket_gen, seq,
                               REQ_ADM_RESET_PWD, DB_JOB_ADM_RESET_PWD, job_f, 5);
    OPENSSL_cleanse(scratch, sizeof(scratch));
    return rc;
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
    UserRole role = sess ? sess->role : ROLE_NONE;
    RoomAudit audit = room_audit_context(sess, ip, h->opcode, h->seq_id);
    if (!auth_can_execute(h->opcode, role)) {
        char detail[128];
        snprintf(detail, sizeof(detail), "%s user=%s opcode=0x%02x",
                 ip, sess ? sess->username : "(anon)", h->opcode);
        if (audit.action) room_audit_error(app->db, &audit, "PERMISSION_DENIED");
        else logger_write("ACCESS", "DENIED", detail);
        return send_error(srv, fd, gen, h->seq_id, "PERMISSION_DENIED");
    }

    if (sess && sess->must_change_pwd && h->opcode != REQ_CHANGE_PWD && h->opcode != REQ_LOGOUT) {
        room_audit_error(app->db, &audit, "MUST_CHANGE_PWD");
        return send_error(srv, fd, gen, h->seq_id, "MUST_CHANGE_PWD");
    }

    if (h->opcode == REQ_LOGOUT) {
        if (sess) {
            if (sess->pending || (sess->paper && sess->exam_status != EXAM_SUBMITTED))
                return send_error(srv,fd,gen,h->seq_id,"EXAM_IN_PROGRESS");
            logger_write("LOGOUT", "OK", sess->username);
            session_registry_remove(&app->sessions, sess);
        }
        return network_send_packet(srv, fd, gen, RES_PONG, h->seq_id, "LOGOUT_OK", 9);
    }

    if (!app->db) {
        room_audit_error(NULL, &audit, "DB_DISABLED");
        return send_error(srv, fd, gen, h->seq_id, "DB_DISABLED");
    }

    switch (h->opcode) {
    case REQ_JOIN_ROOM:
    case REQ_START_ROOM:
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
    case REQ_LIST_ROOMS:
    case REQ_VIEW_HISTORY:
    case REQ_VIEW_RESULTS:
    case REQ_CREATE_ROOM:
    case REQ_LIST_STUDENTS:
    case REQ_ASSIGN_STUDENTS: {
        size_t token_size = strlen(sess->token);
        int history = h->opcode == REQ_VIEW_HISTORY && h->payload_len == token_size;
        if ((!history && (h->payload_len <= token_size || payload[token_size] != '|')) ||
            memcmp(payload, sess->token, token_size)) {
            room_audit_error(app->db, &audit, "INVALID_TOKEN");
            return send_error(srv, fd, gen, h->seq_id, "INVALID_TOKEN");
        }
        DbJob job = {.type = DB_JOB_ROOM, .client_fd = fd, .client_generation = gen,
            .seq_id = h->seq_id, .opcode = h->opcode, .room_role = sess->role,
            .payload = history ? NULL : (char *)payload + token_size + 1,
            .payload_len = history ? 0 : h->payload_len - token_size - 1};
        job.audit = audit;
        memcpy(job.room_user_id, sess->user_id, sizeof(job.room_user_id));
        if (db_engine_submit(app->db, &job)) {
            room_audit_error(app->db, &audit, "SERVER_BUSY");
            return send_error(srv, fd, gen, h->seq_id, "SERVER_BUSY");
        }
        return 0;
    }
    case REQ_REGISTER:
        return handle_register(app, srv, fd, gen, ip, h->seq_id, payload, h->payload_len);
    case REQ_LOGIN:
        return handle_login(app, srv, fd, gen, ip, h->seq_id, payload, h->payload_len);
    case REQ_CHANGE_PWD:
        return handle_change_pwd(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_LIST_USERS:
        return handle_adm_list_users(app, srv, sess, h->seq_id, payload, h->payload_len);
    case REQ_ADM_CREATE_USER:
        return handle_adm_create_user(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_UPDATE_USER:
        return handle_adm_update_user(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    case REQ_ADM_RESET_PWD:
        return handle_adm_reset_pwd(app, srv, sess, ip, h->seq_id, payload, h->payload_len);
    default:
        return send_error(srv, fd, gen, h->seq_id, "NOT_IMPLEMENTED");
    }
}

static void app_on_db_result(NetworkServer *srv, const DbResult *res, void *user_data) {
    ServerApp *app = user_data;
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
    if (res->type == DB_JOB_ROOM && res->audit.action) {
        if (!res->ok || !res->payload) room_audit_error(app->db, &res->audit, "DB_ERROR");
        else if (res->opcode == RES_ERROR) room_audit_error(app->db, &res->audit, res->payload);
        else room_audit_write(app->db, &res->audit, "OK", res->audit_detail);
    }
    if (!res->ok || !res->payload) {
        send_error(srv, res->client_fd, res->client_generation, res->seq_id, "DB_ERROR");
        return;
    }
    if (res->type == DB_JOB_ROOM) {
        if (session_registry_find_by_fd(&app->sessions, res->client_fd, res->client_generation)) {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                res->opcode, res->seq_id, res->payload, res->payload_len);
        }
        return;
    }

    if (res->type == DB_JOB_REGISTER) {
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_REGISTER, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_LOGIN) {
        /* P1: Bỏ qua nếu client đã ngắt kết nối trong lúc chờ DB worker để tránh rò rỉ session. */
        if (!network_client_alive(srv, res->client_fd, res->client_generation)) {
            logger_write("LOGIN", "DROPPED", "Client disconnected before DB reply");
            return;
        }
        char scratch[1024];
        const char *f[6];
        size_t n = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 6, &n) != 0 || n < 2) {
            send_error(srv, res->client_fd, res->client_generation, res->seq_id, "DB_ERROR");
            return;
        }
        if (strcmp(f[0], "0") != 0 || n != 6) {
            network_send_packet(srv, res->client_fd, res->client_generation,
                                RES_LOGIN, res->seq_id, res->payload, res->payload_len);
            return;
        }
        /* P2: Nếu có thao tác quản trị (khóa/đổi role/reset pwd) xảy ra sau lúc gửi job login, từ chối kết quả cũ. */
        if (res->epoch != app->auth_epoch) {
            logger_write("LOGIN", "STALE", f[2]);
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
                send_error(srv,res->client_fd,res->client_generation,res->seq_id,"EXAM_IN_PROGRESS");
                return;
            }
        }
        int must_change = atoi(f[4]) ? 1 : 0;
        char token[33];
        UserSession *sess = session_registry_create(&app->sessions, f[1], f[2], f[5], role, must_change,
                                                    res->client_fd, res->client_generation, time(NULL), token);
        if (!sess) {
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
            session_registry_remove(&app->sessions, sess);
            network_close_client(srv, res->client_fd, res->client_generation);
            return;
        }
        logger_write("LOGIN", "OK", sess->username);
        return;
    }

    if (res->type == DB_JOB_CHANGE_PWD) {
        char scratch[256];
        const char *f[2];
        size_t n = 0;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 2, &n) == 0 &&
            n == 2 && strcmp(f[0], "0") == 0) {
            UserSession *sess = session_registry_find_by_fd(&app->sessions,
                                                             res->client_fd, res->client_generation);
            if (sess) sess->must_change_pwd = 0;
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
        network_send_packet(srv, res->client_fd, res->client_generation,
                            RES_ADM_CREATE_USER, res->seq_id, res->payload, res->payload_len);
        return;
    }

    if (res->type == DB_JOB_ADM_UPDATE_USER || res->type == DB_JOB_ADM_RESET_PWD) {
        char scratch[256];
        const char *f[3];
        size_t n = 0;
        uint8_t out_op = (res->type == DB_JOB_ADM_UPDATE_USER) ? RES_ADM_UPDATE_USER : RES_ADM_RESET_PWD;
        if (protocol_unpack_fields((const uint8_t *)res->payload, res->payload_len,
                                   scratch, sizeof(scratch), f, 3, &n) == 0 && n == 3) {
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
    }
}

static void app_on_disconnect(NetworkServer *srv, int fd, uint64_t gen,
                              const char *ip, void *user_data) {
    (void)srv;
    (void)ip;
    ServerApp *app = user_data;
    exam_disconnect(&app->sessions,session_registry_find_by_fd(&app->sessions,fd,gen));
}

static void app_on_tick(NetworkServer *srv, time_t now, void *user_data) {
    ServerApp *app = user_data;
    exam_tick(srv,app->db,&app->sessions,now);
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
