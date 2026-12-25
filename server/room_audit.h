#ifndef NETQUIZ_ROOM_AUDIT_H
#define NETQUIZ_ROOM_AUDIT_H
#include "auth_session.h"

struct DbEngine;

/* Bản sao danh tính tại thời điểm nhận yêu cầu. Worker có thể hoàn tất sau khi socket đã đóng. */
typedef struct {
    const char *action;
    UserRole role;
    char username[33];
    char ip[46];
    long room_id;
    uint32_t seq;
} RoomAudit;

RoomAudit room_audit_context(const UserSession *session, const char *ip, uint8_t opcode, uint32_t seq);
void room_audit_write(struct DbEngine *db, const RoomAudit *audit, const char *result, const char *detail);
void room_audit_error(struct DbEngine *db, const RoomAudit *audit, const char *code);
#endif
