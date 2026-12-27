#ifndef NETQUIZ_CLIENT_NETWORK_H
#define NETQUIZ_CLIENT_NETWORK_H
#include "protocol.h"
#include <pthread.h>
#include <stddef.h>
#include <stdatomic.h>

/* Phiên kết nối TCP phía client (chia sẻ an toàn giữa các worker thread qua mutex io_lock). */
typedef struct {
    atomic_int refs;
    int sockfd;
    pthread_mutex_t io_lock;
    uint32_t next_seq;
    char host[64];
    unsigned short port;
    char token[33];
    char resume_room[24];
    char username[33];
    char full_name[101];
    UserRole role;
    int must_change_pwd;
} ClientSession;

/* Ghi log an toàn đa luồng ra terminal (stderr) phía client kèm timestamp. */
void client_log(const char *action, const char *result, const char *detail);

/* Các hàm mạng dạng blocking dùng readn/writen; chỉ gọi trong Network Worker Thread, tuyệt đối không gọi trên GTK Main Loop. */
int client_connect_tcp(const char *ipv4, unsigned short port, int timeout_sec);
int client_send_frame(int fd, uint8_t opcode, uint32_t seq, const void *payload, size_t len);
int client_recv_frame(int fd, PacketHeader *header, void *payload_buf, size_t capacity);
int client_ping(const char *ipv4, unsigned short port, char *message, size_t capacity);

/* Quản lý phiên TCP dùng cho đăng nhập, đăng ký và các màn hình nghiệp vụ live. */
ClientSession *client_session_new(const char *host, unsigned short port);
ClientSession *client_session_ref(ClientSession *sess);
void client_session_unref(ClientSession *sess);
void client_session_disconnect(ClientSession *sess);
/* Gửi 1 yêu cầu đồng bộ trên worker thread và nhận phản hồi; trả về 0 nếu nhận được khung phản hồi, -1 nếu lỗi mạng/giao thức. */
int client_session_request(ClientSession *sess, uint8_t req_opcode,
                           const char *const *fields, size_t field_count,
                           uint8_t *out_opcode, char *out_payload,
                           size_t out_cap, size_t *out_len);
void client_session_logout(ClientSession *sess);
const char *client_error_status(const char *code);
void client_room_log(UserRole role, const char *username, const char *action,
                     uint32_t seq, const char *room, const char *status);
#endif
