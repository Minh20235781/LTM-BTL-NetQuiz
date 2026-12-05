#include "protocol_parser.h"
#include <string.h>
int parser_feed(ProtocolParser *p, const void *data, size_t size, PacketHandler handler, void *context) {
    const uint8_t *input = data;
    while (size) {
        size_t room = sizeof(p->bytes) - p->used;
        if (!room) return -1;
        size_t take = size < room ? size : room;
        memcpy(p->bytes + p->used, input, take);
        p->used += take; input += take; size -= take;
        while (p->used >= PROTOCOL_HEADER_SIZE) {
            PacketHeader h;
            if (protocol_decode_header(p->bytes, &h)) return -1;
            size_t frame_size = PROTOCOL_HEADER_SIZE + h.payload_len;
            if (p->used < frame_size) break;
            const uint8_t *payload = p->bytes + PROTOCOL_HEADER_SIZE;
            if (protocol_checksum(payload, h.payload_len) != h.checksum || handler(context, &h, payload)) return -1;
            p->used -= frame_size;
            memmove(p->bytes, p->bytes + frame_size, p->used);
        }
    }
    return 0;
}
