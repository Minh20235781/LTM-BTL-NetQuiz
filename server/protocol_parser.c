#include "protocol_parser.h"
#include <string.h>

void parser_reset(ProtocolParser *parser) {
    if (!parser) return;
    parser->used = 0;
    parser->state = PARSER_STATE_HEADER;
    memset(&parser->header, 0, sizeof(parser->header));
}

int parser_feed(ProtocolParser *p, const void *data, size_t size, PacketHandler handler, void *context) {
    if (!p || !handler || (size && !data)) return -1;
    const uint8_t *input = data;

    while (size > 0) {
        if (p->state == PARSER_STATE_HEADER) {
            /* Pha 1: chỉ lấy tối đa số byte còn thiếu để hoàn thành header 16 byte. */
            size_t need = PROTOCOL_HEADER_SIZE - p->used;
            size_t take = size < need ? size : need;
            memcpy(p->bytes + p->used, input, take);
            p->used += take;
            input += take;
            size -= take;
            /* Chưa đủ 16 byte (bị phân mảnh ở header) -> dừng chờ lần recv() kế tiếp. */
            if (p->used < PROTOCOL_HEADER_SIZE) continue;
            /* Kiểm tra magic, version, reserved và payload_len ngay khi đủ header để từ chối sớm gói lỗi. */
            if (protocol_decode_header(p->bytes, &p->header)) return -1;
            p->state = PARSER_STATE_PAYLOAD;
        }

        /*
         * Pha 2: đọc đúng phần payload của khung hiện tại (không dùng else để nếu payload_len == 0
         * thì xử lý ngay lập tức trong lượt này mà không bị kẹt chờ byte kế tiếp).
         */
        size_t frame_size = PROTOCOL_HEADER_SIZE + p->header.payload_len;
        if (p->used < frame_size) {
            /* Chỉ lấy đúng đến hết khung hiện tại -> phần dư của gói dính liền nằm nguyên ở input. */
            size_t need = frame_size - p->used;
            size_t take = size < need ? size : need;
            memcpy(p->bytes + p->used, input, take);
            p->used += take;
            input += take;
            size -= take;
        }

        if (p->used == frame_size) {
            const uint8_t *payload = p->bytes + PROTOCOL_HEADER_SIZE;
            if (protocol_checksum(payload, p->header.payload_len) != p->header.checksum ||
                handler(context, &p->header, payload)) {
                return -1;
            }
            /* Đặt lại về pha đọc header để vòng while tách tiếp các khung dính liền (nếu còn size > 0). */
            p->used = 0;
            p->state = PARSER_STATE_HEADER;
        }
    }
    return 0;
}
