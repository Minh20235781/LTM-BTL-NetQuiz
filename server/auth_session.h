#ifndef NETQUIZ_AUTH_SESSION_H
#define NETQUIZ_AUTH_SESSION_H
#include "protocol.h"
#include <time.h>
typedef struct {
    char token[33];
    char user_id[37];
    char username[32];
    UserRole role;
    int socket_fd;
    long room_id;
    int exam_status;        /* 0: waiting/idle, 1: in exam, 2: submitted */
    time_t last_active_time;
    time_t exam_end_time;   /* meaningful only while paused == 0 */
    int remaining_sec;      /* frozen remaining seconds when paused == 1 */
    int paused;             /* 1: clock frozen on disconnect */
    int disconnect_count;
    int total_questions;
    int question_ids[100];
    char answers[100];
    int dirty;
} UserSession;
int auth_can_execute(uint8_t opcode, UserRole role);
int auth_username_valid(const char *username);
/* TODO (Hoang): registration/login, session registry, freeze/resume reconnect and snapshots. */
#endif
