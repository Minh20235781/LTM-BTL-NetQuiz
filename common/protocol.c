#include "protocol.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint32_t get32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
uint16_t protocol_checksum(const void *data, size_t size) {
    const uint8_t *p = data;
    uint32_t sum = 0;
    while (size >= 2) {
        sum += ((uint16_t)p[0] << 8) | p[1];
        p += 2; size -= 2;
    }
    if (size) sum += (uint16_t)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}
int protocol_encode(uint8_t *out, size_t capacity, uint8_t opcode, uint32_t seq,
                    const void *payload, size_t size) {
    if (!out || (size && !payload) || size > MAX_PAYLOAD_SIZE ||
        capacity < PROTOCOL_HEADER_SIZE + size) return -1;
    memset(out, 0, PROTOCOL_HEADER_SIZE);
    out[0] = 0x54; out[1] = 0x45; out[2] = PROTOCOL_VERSION; out[3] = opcode;
    put32(out + 4, seq); put32(out + 8, (uint32_t)size);
    uint16_t checksum = protocol_checksum(payload, size);
    out[12] = (uint8_t)(checksum >> 8); out[13] = (uint8_t)checksum;
    if (size) memcpy(out + PROTOCOL_HEADER_SIZE, payload, size);
    return (int)(PROTOCOL_HEADER_SIZE + size);
}
int protocol_decode_header(const uint8_t bytes[PROTOCOL_HEADER_SIZE], PacketHeader *out) {
    if (!bytes || !out || bytes[0] != 0x54 || bytes[1] != 0x45 ||
        bytes[2] != PROTOCOL_VERSION || bytes[14] || bytes[15]) return -1;
    out->opcode = bytes[3]; out->seq_id = get32(bytes + 4);
    out->payload_len = get32(bytes + 8);
    out->checksum = ((uint16_t)bytes[12] << 8) | bytes[13];
    return out->payload_len <= MAX_PAYLOAD_SIZE ? 0 : -1;
}
ssize_t readn(int fd, void *buffer, size_t size) {
    size_t done = 0;
    while (done < size) {
        ssize_t n = read(fd, (uint8_t *)buffer + done, size - done);
        if (n == 0) break;
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        done += (size_t)n;
    }
    return (ssize_t)done;
}
ssize_t writen(int fd, const void *buffer, size_t size) {
    size_t done = 0;
    while (done < size) {
        ssize_t n = write(fd, (const uint8_t *)buffer + done, size - done);
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        if (n == 0) return -1;
        done += (size_t)n;
    }
    return (ssize_t)done;
}
int protocol_parse_port(const char *text, unsigned short *port) {
    if (!text || !*text || !port) return -1;
    for (const char *p = text; *p; ++p) if (*p < '0' || *p > '9') return -1;
    errno = 0;
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    if (errno || *end || !value || value > 65535) return -1;
    *port = (unsigned short)value;
    return 0;
}
