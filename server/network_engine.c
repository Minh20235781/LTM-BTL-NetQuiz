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
#include <unistd.h>

#define MAX_CLIENTS 64
#define TX_CAP (MAX_FRAME_SIZE * 2)
typedef struct {
    int fd;
    uint64_t generation;
    ProtocolParser parser;
    uint8_t tx[TX_CAP];
    size_t tx_used, tx_sent;
    DbEngine *db;
} Client;
static volatile sig_atomic_t running;
static void on_stop(int sig) { (void)sig; running = 0; }
static int nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
static int queue_packet(Client *c, uint8_t opcode, uint32_t seq, const void *payload, size_t len) {
    if (c->tx_sent) {
        memmove(c->tx, c->tx + c->tx_sent, c->tx_used - c->tx_sent);
        c->tx_used -= c->tx_sent; c->tx_sent = 0;
    }
    int n = protocol_encode(c->tx + c->tx_used, sizeof(c->tx) - c->tx_used, opcode, seq, payload, len);
    if (n < 0) return -1;
    c->tx_used += (size_t)n;
    return 0;
}
static int error_packet(Client *c, uint32_t seq, const char *message) {
    return queue_packet(c, RES_ERROR, seq, message, strlen(message));
}
static int on_packet(void *context, const PacketHeader *h, const uint8_t *payload) {
    Client *c = context;
    if (h->opcode == REQ_PING) {
        /* Development-only DB health trigger; normal heartbeat payload is echoed. */
        if (h->payload_len == 2 && !memcmp(payload, "DB", 2)) {
            if (!c->db) return error_packet(c, h->seq_id, "DB_DISABLED");
            if (db_engine_submit_health(c->db, c->fd, c->generation, h->seq_id))
                return error_packet(c, h->seq_id, "SERVER_BUSY");
            return 0;
        }
        return queue_packet(c, RES_PONG, h->seq_id, payload, h->payload_len);
    }
    if (!auth_can_execute(h->opcode, ROLE_NONE)) {
        logger_write("ACCESS", "DENIED", "Unauthenticated or unsupported request");
        return error_packet(c, h->seq_id, "PERMISSION_DENIED");
    }
    return error_packet(c, h->seq_id, "NOT_IMPLEMENTED");
}
static void disconnect_client(Client *c) {
    if (c->fd >= 0) { close(c->fd); c->fd = -1; logger_write("DISCONNECT", "OK", "Client closed"); }
}
int network_run(const char *host, unsigned short port, DbEngine *db) {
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
    for (int i = 0; i < MAX_CLIENTS; ++i) clients[i].fd = -1;
    struct sigaction action = {0}; action.sa_handler = on_stop; sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL); sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    uint64_t generation = 0;
    running = 1;
    char endpoint[64]; snprintf(endpoint, sizeof(endpoint), "%s:%u", host, port);
    logger_write("LISTEN", "OK", endpoint);
    int rc = 0;
    while (running) {
        fd_set reads, writes; FD_ZERO(&reads); FD_ZERO(&writes); FD_SET(listener, &reads);
        int maxfd = listener, notify = db ? db_engine_notify_fd(db) : -1;
        if (notify >= 0) { FD_SET(notify, &reads); if (notify > maxfd) maxfd = notify; }
        for (int i = 0; i < MAX_CLIENTS; ++i) if (clients[i].fd >= 0) {
            int fd = clients[i].fd; FD_SET(fd, &reads);
            if (clients[i].tx_used > clients[i].tx_sent) FD_SET(fd, &writes);
            if (fd > maxfd) maxfd = fd;
        }
        struct timeval timeout = {1, 0};
        if (select(maxfd + 1, &reads, &writes, NULL, &timeout) < 0) {
            if (errno == EINTR) continue;
            perror("select"); rc = 1; break;
        }
        if (notify >= 0 && FD_ISSET(notify, &reads)) {
            char bytes[256]; while (read(notify, bytes, sizeof(bytes)) > 0) {}
            DbResult result;
            while (db_engine_pop(db, &result)) for (int i = 0; i < MAX_CLIENTS; ++i) {
                Client *c = &clients[i];
                if (c->fd != result.client_fd || c->generation != result.client_generation) continue;
                const char *text = result.ok ? "DB_OK" : "DB_ERROR";
                if (queue_packet(c, result.ok ? RES_PONG : RES_ERROR, result.seq_id, text, strlen(text)))
                    disconnect_client(c);
                break;
            }
        }
        /* Process existing descriptors before accepting, avoiding reused-fd readiness. */
        for (int i = 0; i < MAX_CLIENTS; ++i) {
            Client *c = &clients[i];
            if (c->fd < 0) continue;
            if (FD_ISSET(c->fd, &reads)) {
                uint8_t bytes[8192];
                ssize_t n = recv(c->fd, bytes, sizeof(bytes), 0);
                if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) ||
                    (n > 0 && parser_feed(&c->parser, bytes, (size_t)n, on_packet, c))) {
                    disconnect_client(c); continue;
                }
            }
            if (c->fd >= 0 && FD_ISSET(c->fd, &writes)) {
                ssize_t n = send(c->fd, c->tx + c->tx_sent, c->tx_used - c->tx_sent, MSG_NOSIGNAL);
                if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) disconnect_client(c);
                else if (n > 0) {
                    c->tx_sent += (size_t)n;
                    if (c->tx_sent == c->tx_used) c->tx_sent = c->tx_used = 0;
                }
            }
        }
        if (FD_ISSET(listener, &reads)) {
            /* Accept at most MAX_CLIENTS per tick to avoid starving active clients. */
            for (int attempt = 0; attempt < MAX_CLIENTS; ++attempt) {
                int fd = accept(listener, NULL, NULL);
                if (fd < 0) break;
                int slot;
                for (slot = 0; slot < MAX_CLIENTS && clients[slot].fd >= 0; ++slot) {}
                if (slot == MAX_CLIENTS || fd >= FD_SETSIZE || nonblock(fd)) { close(fd); continue; }
                Client *c = &clients[slot]; memset(c, 0, sizeof(*c));
                c->fd = fd; c->generation = ++generation; c->db = db;
                logger_write("CONNECT", "OK", "Client accepted");
            }
        }
        /* TODO: freeze/resume authenticated exam sessions on disconnect/reconnect;
         * AUTO_SUBMIT at the fourth disconnect or after 300s, skip paused timers.
         * Integrate registry, dirty snapshots and heartbeat scheduling. */
    }
    for (int i = 0; i < MAX_CLIENTS; ++i) disconnect_client(&clients[i]);
    free(clients); close(listener); return rc;
}
