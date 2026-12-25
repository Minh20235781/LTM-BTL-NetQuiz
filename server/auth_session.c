#include "auth_session.h"
#include "sha256.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

int auth_password_valid(const char *password) {
    if (!password) return 0;
    size_t n = strlen(password);
    return n >= 8 && n <= 128;
}

int auth_fullname_valid(const char *fullname, char *trimmed_out, size_t capacity) {
    if (!fullname) return 0;
    while (*fullname == ' ' || *fullname == '\t' || *fullname == '\r' || *fullname == '\n')
        ++fullname;
    size_t len = strlen(fullname);
    while (len > 0 && (fullname[len - 1] == ' ' || fullname[len - 1] == '\t' ||
                       fullname[len - 1] == '\r' || fullname[len - 1] == '\n')) {
        --len;
    }
    if (len == 0 || len > 100) return 0;
    if (trimmed_out) {
        if (capacity <= len) return 0;
        memcpy(trimmed_out, fullname, len);
        trimmed_out[len] = '\0';
    }
    return 1;
}

int auth_should_lock_on_failure(UserRole role, int failed_attempts_after, int active_admins) {
    if (failed_attempts_after < 5) return 0;
    if (role == ROLE_ADMIN && active_admins <= 1) return 0;
    return 1;
}

int auth_can_execute(uint8_t opcode, UserRole role) {
    if (role < ROLE_NONE || role > ROLE_ADMIN) return 0;
    switch (opcode) {
    case REQ_PING: return 1;
    case REQ_REGISTER: case REQ_LOGIN: case REQ_RECONNECT: return role == ROLE_NONE;
    case REQ_LOGOUT: case REQ_CHANGE_PWD:
    case REQ_LIST_ROOMS: case REQ_VIEW_RESULTS: return role != ROLE_NONE;
    case REQ_CREATE_ROOM: case REQ_START_ROOM:
    case REQ_ASSIGN_STUDENTS: case REQ_LIST_STUDENTS:
    case REQ_ADD_QUESTION: case REQ_SUBMIT_REVIEW: return role == ROLE_TEACHER;
    case REQ_LIST_QUESTIONS: return role == ROLE_TEACHER || role == ROLE_ADMIN;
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

void session_registry_init(SessionRegistry *reg) {
    if (!reg) return;
    memset(reg, 0, sizeof(*reg));
    for (size_t i = 0; i < MAX_SESSIONS; ++i) reg->items[i].socket_fd = -1;
}

UserSession *session_registry_create(SessionRegistry *reg, const char *user_id,
                                     const char *username, const char *full_name,
                                     UserRole role, int must_change_pwd,
                                     int fd, uint64_t gen, time_t now,
                                     char token_out[33]) {
    if (!reg || !user_id || !username || role == ROLE_NONE || fd < 0) return NULL;
    char token[33];
    if (random_hex(16, token, sizeof(token)) != 0) return NULL;

    /* Thay thế nếu cùng socket đang giữ phiên cũ, nếu không tìm slot trống. */
    UserSession *slot = session_registry_find_by_fd(reg, fd, gen);
    if (!slot) {
        for (size_t i = 0; i < MAX_SESSIONS; ++i) {
            if (!reg->items[i].active) { slot = &reg->items[i]; break; }
        }
    }
    if (!slot) return NULL;

    free(slot->paper);
    memset(slot, 0, sizeof(*slot));
    slot->active = 1;
    memcpy(slot->token, token, sizeof(slot->token));
    snprintf(slot->user_id, sizeof(slot->user_id), "%s", user_id);
    snprintf(slot->username, sizeof(slot->username), "%s", username);
    snprintf(slot->full_name, sizeof(slot->full_name), "%s", full_name ? full_name : username);
    slot->role = role;
    slot->must_change_pwd = must_change_pwd ? 1 : 0;
    slot->socket_fd = fd;
    slot->socket_gen = gen;
    slot->last_active_time = now;
    slot->exam_status = EXAM_IDLE;
    if (token_out) memcpy(token_out, token, 33);
    return slot;
}

UserSession *session_registry_find_by_fd(SessionRegistry *reg, int fd, uint64_t gen) {
    if (!reg || fd < 0) return NULL;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &reg->items[i];
        if (s->active && s->socket_fd == fd && s->socket_gen == gen) return s;
    }
    return NULL;
}

UserSession *session_registry_find_by_token(SessionRegistry *reg, const char *token) {
    if (!reg || !token || strlen(token) != 32) return NULL;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &reg->items[i];
        if (s->active && strcmp(s->token, token) == 0) return s;
    }
    return NULL;
}

int session_registry_is_user_online(const SessionRegistry *reg, const char *user_id) {
    if (!reg || !user_id || !*user_id) return 0;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        const UserSession *s = &reg->items[i];
        if (s->active && s->socket_fd >= 0 && strcmp(s->user_id, user_id) == 0) return 1;
    }
    return 0;
}

size_t session_registry_revoke_user(SessionRegistry *reg, const char *user_id,
                                    int *fds_out, uint64_t *gens_out, size_t max_out) {
    if (!reg || !user_id || !*user_id) return 0;
    size_t count = 0;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *s = &reg->items[i];
        if (s->active && strcmp(s->user_id, user_id) == 0) {
            if (s->socket_fd >= 0 && count < max_out) {
                if (fds_out) fds_out[count] = s->socket_fd;
                if (gens_out) gens_out[count] = s->socket_gen;
                ++count;
            }
            if (s->exam_status != EXAM_SUBMITTING) session_registry_remove(reg, s);
        }
    }
    return count;
}

void session_registry_remove(SessionRegistry *reg, UserSession *session) {
    (void)reg;
    if (!session) return;
    free(session->paper);
    memset(session, 0, sizeof(*session));
    session->socket_fd = -1;
}

void session_registry_remove_by_fd(SessionRegistry *reg, int fd, uint64_t gen) {
    UserSession *s = session_registry_find_by_fd(reg, fd, gen);
    if (s) session_registry_remove(reg, s);
}
