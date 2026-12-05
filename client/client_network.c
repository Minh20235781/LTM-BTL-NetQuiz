#include "client_network.h"
#include "protocol.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int client_ping(const char *ipv4, unsigned short port, char *message, size_t capacity) {
    int fd = socket(AF_INET, SOCK_STREAM, 0), rc = -1;
    if (fd < 0) { snprintf(message, capacity, "Cannot create socket"); return -1; }
    struct sockaddr_in addr = {0}; addr.sin_family = AF_INET; addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ipv4, &addr.sin_addr) != 1) goto failed;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK)) goto failed;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (errno != EINPROGRESS) goto failed;
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, 5000) <= 0) goto failed;
        int error = 0; socklen_t n = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) || error) goto failed;
    }
    if (fcntl(fd, F_SETFL, flags)) goto failed;
    struct timeval timeout = {5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    const char payload[] = "netquiz";
    uint8_t frame[64], header[PROTOCOL_HEADER_SIZE], reply[sizeof(payload) - 1];
    int size = protocol_encode(frame, sizeof(frame), REQ_PING, 1, payload, strlen(payload));
    if (size < 0 || writen(fd, frame, (size_t)size) != size ||
        readn(fd, header, sizeof(header)) != (ssize_t)sizeof(header)) goto failed;
    PacketHeader h;
    if (protocol_decode_header(header, &h) || h.opcode != RES_PONG || h.seq_id != 1 ||
        h.payload_len != sizeof(reply) || readn(fd, reply, sizeof(reply)) != (ssize_t)sizeof(reply) ||
        protocol_checksum(reply, sizeof(reply)) != h.checksum || memcmp(reply, payload, sizeof(reply))) goto failed;
    snprintf(message, capacity, "TCP connection and 16-byte framing: OK"); rc = 0;
    goto done;
failed:
    snprintf(message, capacity, "Connection/protocol failed. Check IPv4, port and server.");
done:
    close(fd); return rc;
}
