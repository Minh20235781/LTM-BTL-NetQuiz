#ifndef NETQUIZ_NETWORK_ENGINE_H
#define NETQUIZ_NETWORK_ENGINE_H
#include "db_engine.h"
#include "protocol.h"
#include <time.h>

typedef struct NetworkServer NetworkServer;

/* Bộ callback giúp tách tầng I/O mạng (select/non-blocking) khỏi các module nghiệp vụ (auth, exam, admin). */
typedef struct {
    /* Được gọi khi ghép đủ 1 khung hợp lệ từ client. */
    int (*on_packet)(NetworkServer *srv, int fd, uint64_t generation, const char *ip,
                     const PacketHeader *header, const uint8_t *payload, void *user_data);
    /* Được gọi trên luồng chính khi nhận kết quả trả về từ nhóm luồng DB qua self-pipe. */
    void (*on_db_result)(NetworkServer *srv, const DbResult *result, void *user_data);
    /* Được gọi khi client ngắt kết nối hoặc bị đóng do lỗi giao thức. */
    void (*on_disconnect)(NetworkServer *srv, int fd, uint64_t generation, const char *ip, void *user_data);
    /* Được gọi định kỳ mỗi 1 giây để kiểm tra hết giờ thi, TTL phiên mất mạng và ghi snapshot. */
    void (*on_tick)(NetworkServer *srv, time_t now, void *user_data);
    void *user_data;
} NetworkCallbacks;

/* Chạy vòng lặp select() với bộ xử lý mặc định (PING/PONG, kiểm tra RBAC cơ bản). */
int network_run(const char *host, unsigned short port, DbEngine *db);
/* Chạy vòng lặp select() kèm tập callback nghiệp vụ tùy chỉnh. */
int network_run_with_callbacks(const char *host, unsigned short port, DbEngine *db,
                               const NetworkCallbacks *callbacks);
/* Các hàm chỉ được gọi từ luồng chính: xếp gói vào hàng đợi gửi hoặc đóng kết nối theo (fd, generation). */
int network_send_packet(NetworkServer *srv, int fd, uint64_t generation,
                        uint8_t opcode, uint32_t seq, const void *payload, size_t len);
int network_close_client(NetworkServer *srv, int fd, uint64_t generation);
int network_client_alive(const NetworkServer *srv, int fd, uint64_t generation);
size_t network_client_count(const NetworkServer *srv);
#endif
