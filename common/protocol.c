#include "protocol.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Đọc/ghi số nguyên 32-bit theo chuẩn Big-Endian (network byte order) không phụ thuộc kiến trúc CPU. */
static uint32_t get32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

/* Cộng các từ 16-bit theo network byte order (bù 1); nếu lẻ byte cuối thì đệm 0x00 ở byte thấp. */
uint16_t protocol_checksum(const void *data, size_t size) {
    const uint8_t *p = data;
    uint32_t sum = 0;
    while (size >= 2) {
        sum += ((uint16_t)p[0] << 8) | p[1];
        p += 2; size -= 2;
    }
    if (size) sum += (uint16_t)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16); /* Cộng phần nhớ tràn (end-around carry) */
    return (uint16_t)~sum;
}

/* Đóng gói thủ công 16 byte header (tránh lệch padding struct) kèm payload nếu size > 0. */
int protocol_encode(uint8_t *out, size_t capacity, uint8_t opcode, uint32_t seq,
                    const void *payload, size_t size) {
    if (!out || (size && !payload) || size > MAX_PAYLOAD_SIZE ||
        capacity < PROTOCOL_HEADER_SIZE + size) return -1;
    memset(out, 0, PROTOCOL_HEADER_SIZE);
    out[0] = PROTOCOL_MAGIC_0; out[1] = PROTOCOL_MAGIC_1; out[2] = PROTOCOL_VERSION; out[3] = opcode;
    put32(out + 4, seq); put32(out + 8, (uint32_t)size);
    uint16_t checksum = protocol_checksum(payload, size);
    out[12] = (uint8_t)(checksum >> 8); out[13] = (uint8_t)checksum;
    if (size) memcpy(out + PROTOCOL_HEADER_SIZE, payload, size);
    return (int)(PROTOCOL_HEADER_SIZE + size);
}

/* Kiểm tra tính hợp lệ của header trước khi đọc phần payload để chặn sớm gói rác hoặc tràn bộ đệm. */
int protocol_decode_header(const uint8_t bytes[PROTOCOL_HEADER_SIZE], PacketHeader *out) {
    if (!bytes || !out || bytes[0] != PROTOCOL_MAGIC_0 || bytes[1] != PROTOCOL_MAGIC_1 ||
        bytes[2] != PROTOCOL_VERSION || bytes[14] || bytes[15]) return -1;
    out->opcode = bytes[3]; out->seq_id = get32(bytes + 4);
    out->payload_len = get32(bytes + 8);
    out->checksum = ((uint16_t)bytes[12] << 8) | bytes[13];
    return out->payload_len <= MAX_PAYLOAD_SIZE ? 0 : -1;
}

/* Đọc lặp đến khi đủ size byte hoặc gặp EOF (TCP có thể trả về ít byte hơn yêu cầu trong 1 lần read). */
ssize_t readn(int fd, void *buffer, size_t size) {
    size_t done = 0;
    while (done < size) {
        ssize_t n = read(fd, (uint8_t *)buffer + done, size - done);
        if (n == 0) break; /* Đầu bên kia đã đóng kết nối (EOF) */
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        done += (size_t)n;
    }
    return (ssize_t)done;
}

/* Ghi lặp đến khi đẩy hết toàn bộ size byte ra socket (tránh ghi thiếu khi bộ đệm kernel đầy tạm thời). */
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

/* Gửi 1 khung hoàn chỉnh gồm header 16 byte và payload qua writen(). */
int protocol_send_frame(int fd, uint8_t opcode, uint32_t seq, const void *payload, size_t size) {
    if (fd < 0 || size > MAX_PAYLOAD_SIZE || (size && !payload)) return -1;
    uint8_t header[PROTOCOL_HEADER_SIZE];
    memset(header, 0, sizeof(header));
    header[0] = PROTOCOL_MAGIC_0;
    header[1] = PROTOCOL_MAGIC_1;
    header[2] = PROTOCOL_VERSION;
    header[3] = opcode;
    put32(header + 4, seq);
    put32(header + 8, (uint32_t)size);
    uint16_t checksum = protocol_checksum(payload, size);
    header[12] = (uint8_t)(checksum >> 8);
    header[13] = (uint8_t)checksum;
    if (writen(fd, header, sizeof(header)) != (ssize_t)sizeof(header)) return -1;
    if (size && writen(fd, payload, size) != (ssize_t)size) return -1;
    return 0;
}

/* Nhận 1 khung bằng cách đọc đúng 16 byte header trước, sau đó mới đọc đúng payload_len byte để tránh dính gói. */
int protocol_recv_frame(int fd, PacketHeader *out_header, void *payload_buf, size_t buf_capacity) {
    if (fd < 0 || !out_header) return -1;
    uint8_t header[PROTOCOL_HEADER_SIZE];
    ssize_t n = readn(fd, header, sizeof(header));
    if (n == 0) return 0; /* Đóng kết nối sạch trước khi bắt đầu khung mới */
    if (n != (ssize_t)sizeof(header)) return -1; /* Khung bị cắt cụt giữa chừng */
    if (protocol_decode_header(header, out_header)) return -1;
    if (out_header->payload_len > buf_capacity) return -1;
    if (out_header->payload_len > 0) {
        if (!payload_buf) return -1;
        if (readn(fd, payload_buf, out_header->payload_len) != (ssize_t)out_header->payload_len)
            return -1;
    }
    /* Khung rỗng (payload_len == 0) bỏ qua readn payload và đối chiếu checksum 0xFFFF. */
    if (protocol_checksum(payload_buf, out_header->payload_len) != out_header->checksum) return -1;
    return 1;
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

int protocol_pack_fields(char *out, size_t capacity, const char *const *fields,
                         size_t count, size_t *out_len) {
    if (!out || capacity == 0 || (count && !fields)) return -1;
    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            if (pos + 1 >= capacity) return -1;
            out[pos++] = '|';
        }
        const char *s = fields[i] ? fields[i] : "";
        for (; *s; ++s) {
            char esc = 0;
            if (*s == '\\') esc = '\\';
            else if (*s == '|') esc = '|';
            else if (*s == '\n') esc = 'n';
            else if (*s == '\r') esc = 'r';
            if (esc) {
                if (pos + 2 >= capacity) return -1;
                out[pos++] = '\\';
                out[pos++] = esc;
            } else {
                if (pos + 1 >= capacity) return -1;
                out[pos++] = *s;
            }
        }
    }
    out[pos] = '\0';
    if (out_len) *out_len = pos;
    return 0;
}

int protocol_unpack_fields(const uint8_t *payload, size_t len, char *scratch,
                           size_t scratch_cap, const char **fields,
                           size_t max_fields, size_t *out_count) {
    if (!scratch || scratch_cap == 0 || !fields || max_fields == 0 || (len && !payload))
        return -1;
    size_t fidx = 0;
    size_t spos = 0;
    fields[fidx++] = scratch;
    for (size_t i = 0; i < len; ++i) {
        uint8_t ch = payload[i];
        if (ch == '\0') return -1;
        if (ch == '\\') {
            if (i + 1 >= len) return -1; /* Dấu '\' lẻ ở cuối payload là sai định dạng */
            uint8_t next = payload[++i];
            char decoded;
            if (next == '\\') decoded = '\\';
            else if (next == '|') decoded = '|';
            else if (next == 'n') decoded = '\n';
            else if (next == 'r') decoded = '\r';
            else return -1;
            if (spos + 1 >= scratch_cap) return -1;
            scratch[spos++] = decoded;
        } else if (ch == '|') {
            if (spos + 1 >= scratch_cap || fidx >= max_fields) return -1;
            scratch[spos++] = '\0';
            fields[fidx++] = scratch + spos;
        } else {
            if (spos + 1 >= scratch_cap) return -1;
            scratch[spos++] = (char)ch;
        }
    }
    scratch[spos] = '\0';
    if (out_count) *out_count = fidx;
    return 0;
}
