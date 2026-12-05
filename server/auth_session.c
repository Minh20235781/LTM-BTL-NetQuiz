#include "auth_session.h"
#include <string.h>
#include <limits.h>

int auth_username_valid(const char *username) {
    if (!username) return 0;
    size_t n = strlen(username);
    if (n < 3 || n > 32) return 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)username[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) return 0;
    }
    return 1;
}
int auth_can_execute(uint8_t opcode, UserRole role) {
    if (role < ROLE_NONE || role > ROLE_ADMIN) return 0;
    switch (opcode) {
    case REQ_PING: return 1;
    case REQ_REGISTER: case REQ_LOGIN: case REQ_RECONNECT: return role == ROLE_NONE;
    case REQ_LOGOUT: case REQ_LIST_ROOMS: case REQ_VIEW_RESULTS: return role != ROLE_NONE;
<<<<<<< HEAD
    case REQ_CREATE_ROOM: case REQ_START_ROOM:
    case REQ_ASSIGN_STUDENTS: case REQ_LIST_STUDENTS:
    case REQ_ADD_QUESTION: case REQ_SUBMIT_REVIEW: return role == ROLE_TEACHER;
    case REQ_LIST_QUESTIONS: return role == ROLE_TEACHER || role == ROLE_ADMIN;
    case REQ_REVIEW_QUES: return role == ROLE_ADMIN;
=======
    case REQ_CREATE_ROOM: case REQ_ASSIGN_STUDENTS: case REQ_LIST_STUDENTS:
    case REQ_START_ROOM: case REQ_ADD_QUESTION: case REQ_SUBMIT_REVIEW:
        return role == ROLE_TEACHER;
    case REQ_LIST_QUESTIONS:
        return role == ROLE_TEACHER || role == ROLE_ADMIN;
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    case REQ_JOIN_ROOM: case ACK_EXAM_RCV: case REQ_UPDATE_ANS:
    case REQ_SUBMIT_EXAM: case REQ_VIEW_HISTORY: return role == ROLE_STUDENT;
    case REQ_PRACTICE: return role == ROLE_STUDENT || role == ROLE_TEACHER;
    case REQ_REVIEW_QUES:
    case REQ_ADM_LIST_USERS: case REQ_ADM_CREATE_USER: case REQ_ADM_UPDATE_USER:
    case REQ_ADM_RESET_PWD: case REQ_ADM_VIEW_LOGS: case REQ_ADM_STATS:
    case REQ_ADM_CLOSE_ROOM: case REQ_ADM_KICK_SESSION: return role == ROLE_ADMIN;
    default: return 0;
    }
}

int session_remaining(const UserSession *s, time_t now) {
    if (!s || s->exam_status != EXAM_ACTIVE) return 0;
    if (s->paused) return s->remaining_sec > 0 ? s->remaining_sec : 0;
    double seconds = difftime(s->exam_end_at, now);
    if (seconds <= 0) return 0;
    return seconds > INT_MAX ? INT_MAX : (int)seconds;
}
int session_autosubmit_due(const UserSession *s, time_t now) {
    if (!s || s->exam_status != EXAM_ACTIVE) return 0;
    if (s->disconnect_count > MAX_EXAM_DISCONNECTS || session_remaining(s, now) == 0) return 1;
    return s->paused && difftime(now, s->disconnected_at) >= SESSION_TTL_SEC;
}
int session_freeze(UserSession *s, time_t now) {
    if (!s || s->exam_status != EXAM_ACTIVE) return -1;
    if (!s->paused) {
        s->remaining_sec = session_remaining(s, now);
        s->paused = 1;
        s->socket_fd = -1;
        s->disconnected_at = now;
        if (s->disconnect_count < INT_MAX) ++s->disconnect_count;
        s->dirty = 1;
    }
    return session_autosubmit_due(s, now);
}
int session_resume(UserSession *s, int new_fd, time_t now) {
    if (!s || new_fd < 0 || s->exam_status != EXAM_ACTIVE || !s->paused ||
        session_autosubmit_due(s, now)) return -1;
    s->exam_end_at = now + s->remaining_sec;
    s->paused = 0;
    s->socket_fd = new_fd;
    s->dirty = 1;
    return s->remaining_sec;
}
