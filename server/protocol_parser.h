#ifndef NETQUIZ_PROTOCOL_PARSER_H
#define NETQUIZ_PROTOCOL_PARSER_H
#include "protocol.h"
typedef int (*PacketHandler)(void *context, const PacketHeader *header, const uint8_t *payload);
typedef struct { uint8_t bytes[MAX_FRAME_SIZE]; size_t used; } ProtocolParser;
int parser_feed(ProtocolParser *parser, const void *data, size_t size, PacketHandler handler, void *context);
#endif
