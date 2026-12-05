#ifndef NETQUIZ_AUTH_SESSION_H
#define NETQUIZ_AUTH_SESSION_H
#include "protocol.h"
#include <time.h>
typedef enum { EXAM_IDLE, EXAM_ACTIVE, EXAM_SUBMITTED } ExamStatus;
typedef struct {
    char token[33];
    char user_id[37];
    char username[33];
    UserRole role;
    int socket_fd;
    long room_id;
    time_t last_active_time;
    time_t disconnected_at;
    time_t exam_end_at;
    ExamStatus exam_status;
    int remaining_sec;
    int paused;
    int disconnect_count;
    int total_questions;
    int question_ids[100];
    char answers[100];
    int dirty;
} UserSession;
int auth_can_execute(uint8_t opcode, UserRole role);
int auth_username_valid(const char *username);
/* Main-thread helpers; timestamps are supplied by the caller for deterministic behavior. */
int session_remaining(const UserSession *session, time_t now);
int session_autosubmit_due(const UserSession *session, time_t now);
/* freeze: -1 invalid state, 0 paused, 1 caller must AUTO_SUBMIT. */
int session_freeze(UserSession *session, time_t now);
/* resume returns remaining seconds, or -1 for expired/invalid sessions. */
int session_resume(UserSession *session, int new_fd, time_t now);
/* TODO (Hoang): registration/login, session registry, reconnect and snapshots. */
#endif
