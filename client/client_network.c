#include "client_network.h"
#include "room_action.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    uint8_t opcode;
    const char *name;
} OpcodeLabel;

static const OpcodeLabel k_opcode_labels[] = {
    {REQ_REGISTER, "REGISTER"}, {RES_REGISTER, "REGISTER"},
    {REQ_LOGIN, "LOGIN"}, {RES_LOGIN, "LOGIN"}, {REQ_LOGOUT, "LOGOUT"},
    {REQ_RECONNECT, "RECONNECT"}, {RES_RECONNECT, "RECONNECT"},
    {REQ_CHANGE_PWD, "CHANGE_PWD"}, {RES_CHANGE_PWD, "CHANGE_PWD"},
    {REQ_CREATE_ROOM, "CREATE_ROOM"}, {RES_CREATE_ROOM, "CREATE_ROOM"},
    {REQ_LIST_ROOMS, "LIST_ROOMS"}, {RES_LIST_ROOMS, "LIST_ROOMS"},
    {REQ_LEAVE_ROOM, "LEAVE_ROOM"}, {RES_LEAVE_ROOM, "LEAVE_ROOM"},
    {REQ_NOTIFICATIONS, "NOTIFICATIONS"}, {RES_NOTIFICATIONS, "NOTIFICATIONS"},
    {REQ_JOIN_ROOM, "JOIN_ROOM"}, {RES_JOIN_ROOM, "JOIN_ROOM"},
    {REQ_START_ROOM, "START_ROOM"}, {NOTIFY_START_EXAM, "NOTIFY_START_EXAM"},
    {NOTIFY_EXAM_PREP, "NOTIFY_EXAM_PREP"}, {REQ_EXAM_READY, "EXAM_READY"},
    {ACK_EXAM_RCV, "ACK_EXAM_RCV"},
    {REQ_ASSIGN_STUDENTS, "ASSIGN_STUDENTS"}, {RES_ASSIGN_STUDENTS, "ASSIGN_STUDENTS"},
    {REQ_LIST_STUDENTS, "LIST_STUDENTS"}, {RES_LIST_STUDENTS, "LIST_STUDENTS"},
    {REQ_UPDATE_ANS, "UPDATE_ANS"}, {RES_UPDATE_ANS, "UPDATE_ANS"},
    {REQ_SUBMIT_EXAM, "SUBMIT_EXAM"}, {RES_SUBMIT_EXAM, "SUBMIT_EXAM"},
    {NOTIFY_TIME_OUT, "NOTIFY_TIME_OUT"},
    {REQ_PRACTICE, "PRACTICE"}, {RES_PRACTICE, "PRACTICE"},
    {REQ_VIEW_RESULTS, "VIEW_RESULTS"}, {RES_VIEW_RESULTS, "VIEW_RESULTS"},
    {REQ_VIEW_HISTORY, "VIEW_HISTORY"}, {RES_VIEW_HISTORY, "VIEW_HISTORY"},
    {REQ_ADD_QUESTION, "ADD_QUESTION"}, {REQ_REVIEW_QUES, "REVIEW_QUES"},
    {REQ_LIST_QUESTIONS, "LIST_QUESTIONS"}, {RES_LIST_QUESTIONS, "LIST_QUESTIONS"},
    {REQ_SUBMIT_REVIEW, "SUBMIT_REVIEW"}, {REQ_EDIT_QUESTION, "EDIT_QUESTION"},
    {REQ_LIST_SUBJECTS, "LIST_SUBJECTS"}, {RES_LIST_SUBJECTS, "LIST_SUBJECTS"},
    {REQ_ADM_SAVE_SUBJECT, "ADM_SAVE_SUBJECT"}, {RES_SAVED, "SAVED"},
    {REQ_PING, "PING"}, {RES_PONG, "PONG"},
    {REQ_ADM_LIST_USERS, "ADM_LIST_USERS"}, {RES_ADM_LIST_USERS, "ADM_LIST_USERS"},
    {REQ_ADM_CREATE_USER, "ADM_CREATE_USER"}, {RES_ADM_CREATE_USER, "ADM_CREATE_USER"},
    {REQ_ADM_UPDATE_USER, "ADM_UPDATE_USER"}, {RES_ADM_UPDATE_USER, "ADM_UPDATE_USER"},
    {REQ_ADM_RESET_PWD, "ADM_RESET_PWD"}, {RES_ADM_RESET_PWD, "ADM_RESET_PWD"},
    {REQ_ADM_VIEW_LOGS, "ADM_VIEW_LOGS"}, {RES_ADM_VIEW_LOGS, "ADM_VIEW_LOGS"},
    {REQ_ADM_STATS, "ADM_STATS"}, {RES_ADM_STATS, "ADM_STATS"},
    {REQ_ADM_CLOSE_ROOM, "ADM_CLOSE_ROOM"}, {RES_ADM_CLOSE_ROOM, "ADM_CLOSE_ROOM"},
    {REQ_ADM_KICK_SESSION, "ADM_KICK_SESSION"}, {RES_ADM_KICK_SESSION, "ADM_KICK_SESSION"},
    {RES_ERROR, "ERROR"},
};

static const char *opcode_name(uint8_t op) {
    for (size_t i = 0; i < sizeof(k_opcode_labels) / sizeof(k_opcode_labels[0]); ++i) {
        if (k_opcode_labels[i].opcode == op) return k_opcode_labels[i].name;
    }
    return "UNKNOWN";
}

void client_log(const char *action, const char *result, const char *detail) {
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S%z", &tm);
    pthread_mutex_lock(&log_lock);
    fprintf(stderr, "%s [CLIENT] [%s] %s %s\n",
            timestamp, result ? result : "INFO",
            action ? action : "EVENT", detail ? detail : "");
    pthread_mutex_unlock(&log_lock);
}

static void summarize_reply(uint8_t res_op, const char *payload, size_t len,
                            const char **out_status, char *detail, size_t cap) {
    if (res_op == RES_ERROR) {
        *out_status = "ERROR";
        snprintf(detail, cap, "%s", client_error_status(payload));
        return;
    }
    if (res_op == RES_PONG) {
        *out_status = "OK";
        snprintf(detail, cap, "%s", (len > 0 && len <= 24) ? payload : "PONG");
        return;
    }
    /* Các phản hồi dạng danh sách, ID và điểm không có trường trạng thái đầu. */
    int has_status = res_op == RES_UPDATE_ANS || res_op == RES_ADM_KICK_SESSION ||
        res_op == RES_LOGIN || res_op == RES_REGISTER || res_op == RES_CHANGE_PWD ||
        res_op == RES_ADM_CREATE_USER || res_op == RES_ADM_UPDATE_USER ||
        res_op == RES_ADM_RESET_PWD || res_op == RES_VIEW_HISTORY || res_op == RES_RECONNECT ||
        (res_op == RES_PRACTICE && strncmp(payload, "SUBJECTS|", 9));
    *out_status = has_status && (!len || payload[0] != '0' || (len > 1 && payload[1] != '|'))
        ? "FAIL" : "OK";
    snprintf(detail, cap, "%s (%zu bytes)", opcode_name(res_op), len);
}

int client_connect_tcp(const char *ipv4, unsigned short port, int timeout_sec) {
    if (!ipv4 || port == 0 || timeout_sec <= 0) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ipv4, &addr.sin_addr) != 1) { close(fd); return -1; }

    /* Đặt tạm O_NONBLOCK để áp dụng connect timeout qua poll(), tránh treo worker quá lâu khi sai IP. */
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK)) { close(fd); return -1; }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (errno != EINPROGRESS) { close(fd); return -1; }
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, timeout_sec * 1000) <= 0) { close(fd); return -1; }
        int error = 0;
        socklen_t n = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) || error) { close(fd); return -1; }
    }

    /* Khôi phục chế độ blocking kèm SO_RCVTIMEO/SO_SNDTIMEO để readn/writen hoạt động an toàn. */
    if (fcntl(fd, F_SETFL, flags)) { close(fd); return -1; }
    struct timeval timeout = {timeout_sec, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    char detail[96];
    snprintf(detail, sizeof(detail), "%s:%u", ipv4, port);
    client_log("CONNECT", "OK", detail);
    return fd;
}

int client_send_frame(int fd, uint8_t opcode, uint32_t seq, const void *payload, size_t len) {
    return protocol_send_frame(fd, opcode, seq, payload, len);
}

int client_recv_frame(int fd, PacketHeader *header, void *payload_buf, size_t capacity) {
    return protocol_recv_frame(fd, header, payload_buf, capacity);
}

int client_ping(const char *ipv4, unsigned short port, char *message, size_t capacity) {
    char detail[96];
    snprintf(detail, sizeof(detail), "%s:%u", ipv4 ? ipv4 : "", port);
    int fd = client_connect_tcp(ipv4, port, 5);
    if (fd < 0) {
        client_log("PING", "FAIL", detail);
        snprintf(message, capacity, "Connection/protocol failed. Check IPv4, port and server.");
        return -1;
    }
    const char payload[] = "netquiz";
    uint8_t reply[sizeof(payload) - 1];
    PacketHeader h;
    int rc = -1;
    if (client_send_frame(fd, REQ_PING, 1, payload, strlen(payload)) == 0 &&
        client_recv_frame(fd, &h, reply, sizeof(reply)) == 1 &&
        h.opcode == RES_PONG && h.seq_id == 1 &&
        h.payload_len == sizeof(reply) && !memcmp(reply, payload, sizeof(reply))) {
        client_log("PING", "OK", detail);
        snprintf(message, capacity, "TCP connection and 16-byte framing: OK");
        rc = 0;
    } else {
        client_log("PING", "FAIL", detail);
        snprintf(message, capacity, "Connection/protocol failed. Check IPv4, port and server.");
    }
    close(fd);
    return rc;
}

ClientSession *client_session_new(const char *host, unsigned short port) {
    ClientSession *sess = calloc(1, sizeof(*sess));
    if (!sess) return NULL;
    atomic_init(&sess->refs, 1);
    sess->sockfd = -1;
    pthread_mutex_init(&sess->io_lock, NULL);
    snprintf(sess->host, sizeof(sess->host), "%s", host ? host : "127.0.0.1");
    sess->port = port ? port : 8888;
    return sess;
}

ClientSession *client_session_ref(ClientSession *sess) {
    atomic_fetch_add(&sess->refs, 1);
    return sess;
}

void client_session_unref(ClientSession *sess) {
    if (sess && atomic_fetch_sub(&sess->refs, 1) == 1) {
        client_session_logout(sess);
        pthread_mutex_destroy(&sess->io_lock);
        free(sess);
    }
}

void client_session_disconnect(ClientSession *sess) {
    if (!sess) return;
    pthread_mutex_lock(&sess->io_lock);
    int had_sock = sess->sockfd >= 0;
    char uname[33];
    snprintf(uname, sizeof(uname), "%s", sess->username[0] ? sess->username : "-");
    if (sess->sockfd >= 0) {
        close(sess->sockfd);
        sess->sockfd = -1;
    }
    memset(sess->token, 0, sizeof(sess->token));
    sess->role = ROLE_NONE;
    sess->must_change_pwd = 0;
    pthread_mutex_unlock(&sess->io_lock);
    if (had_sock) {
        char detail[64];
        snprintf(detail, sizeof(detail), "user=%s", uname);
        client_log("DISCONNECT", "OK", detail);
    }
}

const char *client_error_status(const char *code) {
    size_t length = strlen(code);
    if (length && length <= 48 && strspn(code, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_") == length)
        return code;
    return "ERROR";
}

void client_room_log(UserRole role, const char *username, const char *action,
                     uint32_t seq, const char *room, const char *status) {
    if (!action) return;
    const char *role_name = role == ROLE_TEACHER ? "TEACHER" : role == ROLE_ADMIN ? "ADMIN" :
                            role == ROLE_STUDENT ? "STUDENT" : "NONE";
    time_t now = time(NULL);
    struct tm local;
    char stamp[32];
    localtime_r(&now, &local);
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S%z", &local);
    /* Chỉ ghi metadata; không đưa token, đề thi, đáp án hay payload vào log. */
    const char *id = room && *room && strspn(room, "0123456789") == strlen(room) ? room : "0";
    fprintf(stderr, "%s [CLIENT] [%s] %s user=%s role=%s seq=%u room_id=%s\n",
            stamp, status, action, username, role_name, seq, id);
}

int client_session_request(ClientSession *sess, uint8_t req_opcode,
                           const char *const *fields, size_t field_count,
                           uint8_t *out_opcode, char *out_payload,
                           size_t out_cap, size_t *out_len) {
    if (!sess || !out_opcode || !out_payload || out_cap == 0) return -1;
    char *req_buf = malloc(MAX_PAYLOAD_SIZE + 1);
    if (!req_buf) return -1;
    size_t req_len = 0;
    if (field_count > 0) {
        if (protocol_pack_fields(req_buf, MAX_PAYLOAD_SIZE + 1, fields, field_count, &req_len) != 0) {
            free(req_buf);
            return -1;
        }
    }

    pthread_mutex_lock(&sess->io_lock);
    char uname[33];
    snprintf(uname, sizeof(uname), "%s", sess->username[0] ? sess->username : "(anon)");
    const char *action = room_action(req_opcode);
    const char *room = NULL;
    if (field_count > 1) {
        if (req_opcode == REQ_LIST_ROOMS && !strcmp(fields[1], "SUBJECTS")) action = "LIST_SUBJECTS";
        if (req_opcode == REQ_ASSIGN_STUDENTS || req_opcode == REQ_ADM_CLOSE_ROOM ||
            req_opcode == REQ_START_ROOM) room = fields[1];
        if (req_opcode == REQ_ADM_CLOSE_ROOM && field_count > 2 && !strcmp(fields[2], "CANCEL"))
            action = "ADM_CANCEL_ROOM";
        if (!strcmp(fields[1], "0") && (req_opcode == REQ_UPDATE_ANS || req_opcode == REQ_SUBMIT_EXAM))
            action = NULL;
    }
    /* A queued dashboard read must never run on a subsequent login's socket. */
    if (req_opcode != REQ_LOGIN && req_opcode != REQ_REGISTER &&
        (!field_count || strcmp(fields[0], sess->token))) {
        pthread_mutex_unlock(&sess->io_lock);
        free(req_buf);
        return -1;
    }
    if (req_opcode == REQ_RECONNECT && sess->sockfd >= 0) {
        close(sess->sockfd);
        sess->sockfd = -1;
    }
    if (sess->sockfd < 0) {
        /* Chỉ đăng nhập, đăng ký hoặc khôi phục phiên mới mở socket khác. */
        if (req_opcode != REQ_LOGIN && req_opcode != REQ_REGISTER && req_opcode != REQ_RECONNECT) {
            pthread_mutex_unlock(&sess->io_lock);
            free(req_buf);
            return -1;
        }
        sess->sockfd = client_connect_tcp(sess->host, sess->port, 5);
        if (sess->sockfd < 0) {
            char err_detail[128];
            snprintf(err_detail, sizeof(err_detail), "user=%s target=%s:%u", uname, sess->host, sess->port);
            client_log(opcode_name(req_opcode), "CONNECT_FAIL", err_detail);
            pthread_mutex_unlock(&sess->io_lock);
            free(req_buf);
            return -1;
        }
    }

    uint32_t seq = ++sess->next_seq;
    PacketHeader hdr;
    int ok = client_send_frame(sess->sockfd, req_opcode, seq, req_buf, req_len) == 0 &&
             client_recv_frame(sess->sockfd, &hdr, out_payload, out_cap - 1) == 1 &&
             hdr.seq_id == seq;
    if (!ok) {
        client_room_log(sess->role, sess->username, action, seq, room, "NETWORK_ERROR");
        close(sess->sockfd);
        sess->sockfd = -1;
        pthread_mutex_unlock(&sess->io_lock);
        free(req_buf);
        return -1;
    }
    out_payload[hdr.payload_len] = '\0';
    /* Socket mới chỉ được xác thực khi máy chủ chấp nhận khôi phục phiên. */
    if (req_opcode == REQ_RECONNECT &&
        (hdr.opcode != RES_RECONNECT || strncmp(out_payload, "0|", 2) != 0)) {
        close(sess->sockfd);
        sess->sockfd = -1;
    }
    char created[24] = {0};
    if (req_opcode == REQ_CREATE_ROOM && hdr.opcode == RES_CREATE_ROOM) {
        size_t n = strspn(out_payload, "0123456789");
        if (n < sizeof(created)) memcpy(created, out_payload, n);
        room = created;
    }

    *out_opcode = hdr.opcode;
    if (out_len) *out_len = hdr.payload_len;
    pthread_mutex_unlock(&sess->io_lock);
    free(req_buf);
    if (req_opcode == REQ_NOTIFICATIONS) return 0;

    const char *status = "OK";
    char reply_detail[128] = {0};
    char log_detail[220];
    summarize_reply(hdr.opcode, out_payload, hdr.payload_len, &status, reply_detail, sizeof(reply_detail));
    snprintf(log_detail, sizeof(log_detail), "user=%s seq=%u %s", uname, seq, reply_detail);
    client_log(opcode_name(req_opcode), status, log_detail);
    return 0;
}

void client_session_logout(ClientSession *sess) {
    if (!sess) return;
    if (sess->token[0] && sess->sockfd >= 0) {
        const char *f[1] = {sess->token};
        uint8_t op = 0;
        char buf[256];
        size_t len = 0;
        client_session_request(sess, REQ_LOGOUT, f, 1, &op, buf, sizeof(buf), &len);
    }
    client_session_disconnect(sess);
}
