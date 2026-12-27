#include "network_engine.h"
#include "auth_session.h"
#include "logger.h"
#include "protocol_parser.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS 256              /* Tối đa kết nối đồng thời (nằm gọn trong giới hạn FD_SETSIZE = 1024) */
#define TX_INIT_CAP 8192u            /* Dung lượng khởi tạo cho hàng đợi gửi mỗi client: 8 KiB */
#define TX_MAX_CAP (1024u * 1024u)   /* Trần hàng đợi gửi mỗi client: 1 MiB chống tràn RAM khi client đọc chậm */
#define RX_BUDGET_PER_TICK 65536u    /* Giới hạn đọc tối đa 64 KiB/client/lượt select để tránh chiếm dụng công bằng */

/* Trạng thái kết nối riêng của từng client; chỉ luồng sự kiện chính được phép đọc/ghi struct này. */
typedef struct {
    int fd;
    uint64_t generation;             /* Số thế hệ tăng dần, tránh gửi nhầm nếu HĐH cấp lại số fd cũ */
    char ip[INET_ADDRSTRLEN];
    uint16_t peer_port;
    time_t connected_at;
    time_t last_active_at;
    ProtocolParser parser;           /* Bộ đệm và máy trạng thái ghép khung nhận riêng */
    uint8_t *tx;                     /* Hàng đợi gửi động riêng */
    size_t tx_cap;
    size_t tx_used;
    size_t tx_sent;
    NetworkServer *srv;
} Client;

struct NetworkServer {
    Client *clients;
    size_t max_clients;
    size_t active_clients;
    DbEngine *db;
    const NetworkCallbacks *callbacks;
};

static volatile sig_atomic_t running;
static void on_stop(int sig) { (void)sig; running = 0; }

static int nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

/* Tìm client còn sống khớp cả fd lẫn generation (tránh gửi nhầm vào socket mới tái sử dụng fd). */
static Client *find_client(const NetworkServer *srv, int fd, uint64_t generation) {
    if (!srv || fd < 0) return NULL;
    for (size_t i = 0; i < srv->max_clients; ++i) {
        Client *c = &srv->clients[i];
        if (c->fd == fd && c->generation == generation) return c;
    }
    return NULL;
}

/* Đóng gói và xếp thêm 1 khung vào hàng đợi gửi của client; luồng chính sẽ đẩy ra socket qua writefds. */
static int queue_packet(Client *c, uint8_t opcode, uint32_t seq, const void *payload, size_t len) {
    if (!c || c->fd < 0 || len > MAX_PAYLOAD_SIZE) return -1;
    /* Dồn phần chưa gửi về đầu buffer trước khi mở rộng thêm bộ nhớ. */
    if (c->tx_sent > 0) {
        size_t remaining = c->tx_used - c->tx_sent;
        if (remaining > 0) memmove(c->tx, c->tx + c->tx_sent, remaining);
        c->tx_used = remaining;
        c->tx_sent = 0;
    }
    size_t needed = PROTOCOL_HEADER_SIZE + len;
    if (c->tx_used + needed > TX_MAX_CAP) return -1;
    if (c->tx_used + needed > c->tx_cap) {
        size_t new_cap = c->tx_cap ? c->tx_cap : TX_INIT_CAP;
        while (new_cap < c->tx_used + needed) {
            if (new_cap >= TX_MAX_CAP / 2) { new_cap = TX_MAX_CAP; break; }
            new_cap *= 2;
        }
        if (new_cap < c->tx_used + needed) return -1;
        uint8_t *grown = realloc(c->tx, new_cap);
        if (!grown) return -1;
        c->tx = grown;
        c->tx_cap = new_cap;
    }
    int n = protocol_encode(c->tx + c->tx_used, c->tx_cap - c->tx_used, opcode, seq, payload, len);
    if (n < 0) return -1;
    c->tx_used += (size_t)n;
    return 0;
}

static int error_packet(Client *c, uint32_t seq, const char *message) {
    return queue_packet(c, RES_ERROR, seq, message, strlen(message));
}

/* Trước đăng nhập chỉ biết địa chỉ IP. Nhật ký DB được ghi qua hàng đợi. */
static void log_connection(NetworkServer *srv, const char *ip, const char *action,
                           const char *result, const char *detail) {
    logger_write(action, result, detail);
    if (srv->db && db_engine_submit_log(srv->db, ip, NULL, action, result, detail))
        logger_write("LOG", "FAIL", "DB_QUEUE_UNAVAILABLE");
}

static void disconnect_client(NetworkServer *srv, Client *c) {
    if (!c || c->fd < 0) return;
    int old_fd = c->fd;
    uint64_t old_gen = c->generation;
    char ip_copy[INET_ADDRSTRLEN];
    memcpy(ip_copy, c->ip, sizeof(ip_copy));
    char detail[96];
    snprintf(detail, sizeof(detail), "%s:%u closed", ip_copy, c->peer_port);

    close(c->fd);
    c->fd = -1;
    free(c->tx);
    c->tx = NULL;
    c->tx_cap = c->tx_used = c->tx_sent = 0;
    parser_reset(&c->parser);
    if (srv->active_clients > 0) --srv->active_clients;

    log_connection(srv, ip_copy, "DISCONNECT", "OK", detail);
    if (srv->callbacks && srv->callbacks->on_disconnect)
        srv->callbacks->on_disconnect(srv, old_fd, old_gen, ip_copy, srv->callbacks->user_data);
}

static int on_packet(void *context, const PacketHeader *h, const uint8_t *payload) {
    Client *c = context;
    NetworkServer *srv = c->srv;
    c->last_active_at = time(NULL);

    if (srv->callbacks && srv->callbacks->on_packet) {
        return srv->callbacks->on_packet(srv, c->fd, c->generation, c->ip, h, payload,
                                         srv->callbacks->user_data);
    }

    if (h->opcode == REQ_PING) {
        /* Development-only DB health trigger; normal heartbeat payload is echoed. */
        if (h->payload_len == 2 && !memcmp(payload, "DB", 2)) {
            if (!srv->db) return error_packet(c, h->seq_id, "DB_DISABLED");
            if (db_engine_submit_health(srv->db, c->fd, c->generation, h->seq_id))
                return error_packet(c, h->seq_id, "SERVER_BUSY");
            return 0;
        }
        return queue_packet(c, RES_PONG, h->seq_id, payload, h->payload_len);
    }
    if (!auth_can_execute(h->opcode, ROLE_NONE)) {
        char detail[96];
        snprintf(detail, sizeof(detail), "%s opcode=0x%02x unauthenticated", c->ip, h->opcode);
        logger_write("ACCESS", "DENIED", detail);
        return error_packet(c, h->seq_id, "PERMISSION_DENIED");
    }
    return error_packet(c, h->seq_id, "NOT_IMPLEMENTED");
}

int network_send_packet(NetworkServer *srv, int fd, uint64_t generation,
                        uint8_t opcode, uint32_t seq, const void *payload, size_t len) {
    Client *c = find_client(srv, fd, generation);
    if (!c) return -1;
    return queue_packet(c, opcode, seq, payload, len);
}

int network_close_client(NetworkServer *srv, int fd, uint64_t generation) {
    Client *c = find_client(srv, fd, generation);
    if (!c) return -1;
    disconnect_client(srv, c);
    return 0;
}

int network_client_alive(const NetworkServer *srv, int fd, uint64_t generation) {
    return find_client(srv, fd, generation) != NULL;
}

size_t network_client_count(const NetworkServer *srv) {
    return srv ? srv->active_clients : 0;
}

/* Rút toàn bộ kết quả đã hoàn tất từ hàng đợi DB và xếp phản hồi về đúng client qua luồng chính. */
static void drain_db_results(NetworkServer *srv) {
    DbResult result;
    while (db_engine_pop(srv->db, &result)) {
        if (srv->callbacks && srv->callbacks->on_db_result) {
            srv->callbacks->on_db_result(srv, &result, srv->callbacks->user_data);
        } else {
            Client *c = find_client(srv, result.client_fd, result.client_generation);
            if (c) {
                const char *text = result.payload ? result.payload : (result.ok ? "DB_OK" : "DB_ERROR");
                size_t len = result.payload ? result.payload_len : strlen(text);
                if (queue_packet(c, result.ok ? RES_PONG : RES_ERROR, result.seq_id, text, len))
                    disconnect_client(srv, c);
            }
        }
        db_result_clear(&result);
    }
}

/* Đọc non-blocking từ socket client tới khi gặp EAGAIN/EWOULDBLOCK hoặc đạt ngưỡng 64 KiB/lượt. */
static int drain_client_read(Client *c) {
    uint8_t bytes[8192];
    size_t total_read = 0;
    while (total_read < RX_BUDGET_PER_TICK) {
        ssize_t n = recv(c->fd, bytes, sizeof(bytes), 0);
        if (n > 0) {
            total_read += (size_t)n;
            if (parser_feed(&c->parser, bytes, (size_t)n, on_packet, c)) return -1;
            if (c->fd < 0) return 0; /* Callback đã chủ động đóng kết nối */
        } else if (n == 0) {
            return -1; /* Client đóng kết nối (EOF) */
        } else {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break; /* Hết dữ liệu sẵn có trong kernel buffer */
            return -1;
        }
    }
    return 0;
}

/* Đẩy dữ liệu còn tồn trong hàng đợi gửi ra socket non-blocking khi select() báo ghi được. */
static int flush_client_write(Client *c) {
    while (c->tx_sent < c->tx_used) {
        ssize_t n = send(c->fd, c->tx + c->tx_sent, c->tx_used - c->tx_sent, MSG_NOSIGNAL);
        if (n > 0) {
            c->tx_sent += (size_t)n;
            c->last_active_at = time(NULL);
        } else if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break; /* Bộ đệm gửi kernel tạm đầy, chờ lượt select sau */
            return -1;
        } else {
            break;
        }
    }
    if (c->tx_sent == c->tx_used) c->tx_sent = c->tx_used = 0;
    return 0;
}

int network_run_with_callbacks(const char *host, unsigned short port, DbEngine *db,
                               const NetworkCallbacks *callbacks) {
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) return 1;
    if (listener >= FD_SETSIZE) { close(listener); return 1; }
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr = {0}; addr.sin_family = AF_INET; addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1 ||
        bind(listener, (struct sockaddr *)&addr, sizeof(addr)) || listen(listener, 64) || nonblock(listener)) {
        perror("listen/bind"); close(listener); return 1;
    }
    Client *clients = calloc(MAX_CLIENTS, sizeof(*clients));
    if (!clients) { close(listener); return 1; }
    for (size_t i = 0; i < MAX_CLIENTS; ++i) clients[i].fd = -1;

    NetworkServer srv = {
        .clients = clients,
        .max_clients = MAX_CLIENTS,
        .active_clients = 0,
        .db = db,
        .callbacks = callbacks
    };

    struct sigaction action = {0}; action.sa_handler = on_stop; sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL); sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    uint64_t generation = 0;
    running = 1;

    struct timespec tick_ts;
    clock_gettime(CLOCK_MONOTONIC, &tick_ts);
    time_t last_tick_mono = tick_ts.tv_sec;

    char endpoint[64]; snprintf(endpoint, sizeof(endpoint), "%s:%u", host, port);
    logger_write("LISTEN", "OK", endpoint);
    int rc = 0;
    while (running) {
        fd_set reads, writes; FD_ZERO(&reads); FD_ZERO(&writes); FD_SET(listener, &reads);
        int maxfd = listener, notify = db ? db_engine_notify_fd(db) : -1;
        if (notify >= 0) { FD_SET(notify, &reads); if (notify > maxfd) maxfd = notify; }
        for (size_t i = 0; i < MAX_CLIENTS; ++i) if (clients[i].fd >= 0) {
            int fd = clients[i].fd; FD_SET(fd, &reads);
            if (clients[i].tx_used > clients[i].tx_sent) FD_SET(fd, &writes);
            if (fd > maxfd) maxfd = fd;
        }
        struct timeval timeout = {1, 0};
        if (select(maxfd + 1, &reads, &writes, NULL, &timeout) < 0) {
            if (errno == EINTR) continue;
            perror("select"); rc = 1; break;
        }
        /* 1. Rút sạch self-pipe và xử lý kết quả từ nhóm luồng DB trước khi phục vụ socket. */
        if (notify >= 0 && FD_ISSET(notify, &reads)) {
            char bytes[256];
            while (read(notify, bytes, sizeof(bytes)) > 0) {}
            drain_db_results(&srv);
        }
        /* 2. Xử lý đọc/ghi cho các client hiện hữu trước khi accept kết nối mới (tránh nhầm fd vừa cấp lại). */
        for (size_t i = 0; i < MAX_CLIENTS; ++i) {
            Client *c = &clients[i];
            if (c->fd < 0) continue;
            if (FD_ISSET(c->fd, &reads) && drain_client_read(c) < 0) {
                disconnect_client(&srv, c);
                continue;
            }
            if (c->fd >= 0 && FD_ISSET(c->fd, &writes) && flush_client_write(c) < 0) {
                disconnect_client(&srv, c);
            }
        }
        /* 3. Tiếp nhận kết nối mới trên socket lắng nghe, giới hạn tối đa MAX_CLIENTS lần/lượt để công bằng. */
        if (FD_ISSET(listener, &reads)) {
            for (size_t attempt = 0; attempt < MAX_CLIENTS; ++attempt) {
                struct sockaddr_in cliaddr;
                socklen_t clilen = sizeof(cliaddr);
                int fd = accept(listener, (struct sockaddr *)&cliaddr, &clilen);
                if (fd < 0) break;
                size_t slot;
                for (slot = 0; slot < MAX_CLIENTS && clients[slot].fd >= 0; ++slot) {}
                if (slot == MAX_CLIENTS || fd >= FD_SETSIZE || nonblock(fd)) {
                    log_connection(&srv, NULL, "CONNECT", "REJECTED", "Server capacity or FD_SETSIZE limit");
                    close(fd);
                    continue;
                }
                Client *c = &clients[slot];
                memset(c, 0, sizeof(*c));
                c->fd = fd;
                c->generation = ++generation;
                c->srv = &srv;
                c->connected_at = c->last_active_at = time(NULL);
                if (!inet_ntop(AF_INET, &cliaddr.sin_addr, c->ip, sizeof(c->ip)))
                    snprintf(c->ip, sizeof(c->ip), "0.0.0.0");
                c->peer_port = ntohs(cliaddr.sin_port);
                ++srv.active_clients;
                char detail[96];
                snprintf(detail, sizeof(detail), "%s:%u accepted", c->ip, c->peer_port);
                log_connection(&srv, c->ip, "CONNECT", "OK", detail);
            }
        }
        /* 4. Tác vụ định kỳ đúng mỗi 1 giây theo đồng hồ đơn điệu (không bị trễ/lặp khi select() dậy sớm). */
        clock_gettime(CLOCK_MONOTONIC, &tick_ts);
        if (tick_ts.tv_sec > last_tick_mono) {
            last_tick_mono = tick_ts.tv_sec;
            if (callbacks && callbacks->on_tick)
                callbacks->on_tick(&srv, time(NULL), callbacks->user_data);
        }
    }
    for (size_t i = 0; i < MAX_CLIENTS; ++i) disconnect_client(&srv, &clients[i]);
    free(clients); close(listener); return rc;
}

int network_run(const char *host, unsigned short port, DbEngine *db) {
    return network_run_with_callbacks(host, port, db, NULL);
}
