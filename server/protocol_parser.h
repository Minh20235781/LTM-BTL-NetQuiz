#ifndef NETQUIZ_PROTOCOL_PARSER_H
#define NETQUIZ_PROTOCOL_PARSER_H
#include "protocol.h"

/* Hàm callback được gọi mỗi khi máy trạng thái ghép đủ 1 khung hợp lệ và đúng checksum. */
typedef int (*PacketHandler)(void *context, const PacketHeader *header, const uint8_t *payload);

/* Hai trạng thái đọc khung trên socket non-blocking: đọc đủ 16 byte header rồi đọc đúng payload_len byte. */
typedef enum {
    PARSER_STATE_HEADER = 0,
    PARSER_STATE_PAYLOAD = 1
} ParserState;

/* Bộ đệm tích lũy riêng cho từng client để chống phân mảnh và dính gói qua nhiều lần recv(). */
typedef struct {
    uint8_t bytes[MAX_FRAME_SIZE];
    size_t used;
    ParserState state;
    PacketHeader header;
} ProtocolParser;

/* Đưa bộ phân tích về trạng thái ban đầu (dùng khi ngắt kết nối hoặc tái sử dụng slot). */
void parser_reset(ProtocolParser *parser);
/* Nạp luồng byte vừa đọc từ socket vào máy trạng thái; trả về -1 nếu sai header/checksum/handler lỗi. */
int parser_feed(ProtocolParser *parser, const void *data, size_t size, PacketHandler handler, void *context);
#endif
