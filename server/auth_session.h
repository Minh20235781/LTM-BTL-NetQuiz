#ifndef NETQUIZ_AUTH_SESSION_H
#define NETQUIZ_AUTH_SESSION_H
#include "protocol.h"
#include <time.h>
typedef struct {
    char token[33];
    char user_id[37];
    UserRole role;
    int socket_fd;
    long room_id;
    time_t disconnected_at;
    time_t exam_end_at;
} UserSession;
int auth_can_execute(uint8_t opcode, UserRole role);
int auth_username_valid(const char *username);
/* TODO (Hoang): registration/login, session registry, reconnect and snapshots. */
#endif
