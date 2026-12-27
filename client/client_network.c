#include "client_network.h"
#include "room_action.h"
#include <time.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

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
    return fd;
}

int client_send_frame(int fd, uint8_t opcode, uint32_t seq, const void *payload, size_t len) {
    return protocol_send_frame(fd, opcode, seq, payload, len);
}

int client_recv_frame(int fd, PacketHeader *header, void *payload_buf, size_t capacity) {
    return protocol_recv_frame(fd, header, payload_buf, capacity);
}

int client_ping(const char *ipv4, unsigned short port, char *message, size_t capacity) {
    int fd = client_connect_tcp(ipv4, port, 5);
    if (fd < 0) {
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
        snprintf(message, capacity, "TCP connection and 16-byte framing: OK");
        rc = 0;
    } else {
        snprintf(message, capacity, "Connection/protocol failed. Check IPv4, port and server.");
    }
    close(fd);
    return rc;
}

void client_session_init(ClientSession *sess, const char *host, unsigned short port) {
    if (!sess) return;
    memset(sess, 0, sizeof(*sess));
    sess->sockfd = -1;
    pthread_mutex_init(&sess->io_lock, NULL);
    snprintf(sess->host, sizeof(sess->host), "%s", host ? host : "127.0.0.1");
    sess->port = port ? port : 8888;
}

void client_session_disconnect(ClientSession *sess) {
    if (!sess) return;
    pthread_mutex_lock(&sess->io_lock);
    if (sess->sockfd >= 0) {
        close(sess->sockfd);
        sess->sockfd = -1;
    }
    memset(sess->token, 0, sizeof(sess->token));
    sess->role = ROLE_NONE;
    sess->must_change_pwd = 0;
    pthread_mutex_unlock(&sess->io_lock);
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
    if (sess->sockfd < 0) {
        /* Phiên đã xác thực gắn với socket cũ. Chỉ đăng nhập hoặc đăng ký mới mở socket khác. */
        if (req_opcode != REQ_LOGIN && req_opcode != REQ_REGISTER && req_opcode != REQ_RECONNECT) {
            pthread_mutex_unlock(&sess->io_lock);
            free(req_buf);
            return -1;
        }
        sess->sockfd = client_connect_tcp(sess->host, sess->port, 5);
        if (sess->sockfd < 0) {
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
    char created[24] = {0};
    if (req_opcode == REQ_CREATE_ROOM && hdr.opcode == RES_CREATE_ROOM) {
        size_t n = strspn(out_payload, "0123456789");
        if (n < sizeof(created)) memcpy(created, out_payload, n);
        room = created;
    }
    client_room_log(sess->role, sess->username, action, seq, room,
                    hdr.opcode == RES_ERROR ? client_error_status(out_payload) : "OK");
    *out_opcode = hdr.opcode;
    if (out_len) *out_len = hdr.payload_len;
    pthread_mutex_unlock(&sess->io_lock);
    free(req_buf);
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
