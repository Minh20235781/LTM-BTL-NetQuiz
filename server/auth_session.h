#ifndef NETQUIZ_AUTH_SESSION_H
#define NETQUIZ_AUTH_SESSION_H
#include "protocol.h"
#include <time.h>
typedef enum { EXAM_IDLE, EXAM_ACTIVE, EXAM_SUBMITTED } ExamStatus;
typedef struct {
    char token[33];
    char user_id[37];
    char username[32];
    UserRole role;
    int socket_fd;
    long room_id;
<<<<<<< HEAD
    time_t disconnected_at;
    time_t exam_end_at;
    ExamStatus exam_status;
    int remaining_sec;
    int paused;
    int disconnect_count;
=======
    int exam_status;        /* 0: waiting/idle, 1: in exam, 2: submitted */
    time_t last_active_time;
    time_t exam_end_time;   /* meaningful only while paused == 0 */
    int remaining_sec;      /* frozen remaining seconds when paused == 1 */
    int paused;             /* 1: clock frozen on disconnect */
    int disconnect_count;
    int total_questions;
    int question_ids[100];
    char answers[100];
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    int dirty;
} UserSession;
int auth_can_execute(uint8_t opcode, UserRole role);
int auth_username_valid(const char *username);
<<<<<<< HEAD
/* Main-thread helpers; timestamps are supplied by the caller for deterministic behavior. */
int session_remaining(const UserSession *session, time_t now);
int session_autosubmit_due(const UserSession *session, time_t now);
/* freeze: -1 invalid state, 0 paused, 1 caller must AUTO_SUBMIT. */
int session_freeze(UserSession *session, time_t now);
/* resume returns remaining seconds, or -1 for expired/invalid sessions. */
int session_resume(UserSession *session, int new_fd, time_t now);
/* TODO (Hoang): registration/login, session registry, reconnect and snapshots. */
=======
/* TODO (Hoang): registration/login, session registry, freeze/resume reconnect and snapshots. */
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
#endif
