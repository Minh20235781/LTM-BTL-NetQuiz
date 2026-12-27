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
    size_t count = 0;
    for (const unsigned char *p = (const unsigned char *)password; *p;) {
        unsigned char lead = *p++;
        if (++count > 128) return 0;
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return 0;
        int extra = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if ((lead == 0xe0 && *p < 0xa0) || (lead == 0xed && *p >= 0xa0) ||
            (lead == 0xf0 && *p < 0x90) || (lead == 0xf4 && *p >= 0x90)) return 0;
        while (extra--) if ((*p++ & 0xc0) != 0x80) return 0;
    }
    return count >= 8;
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
    case REQ_NOTIFICATIONS:
    case REQ_LOGOUT: case REQ_CHANGE_PWD:
    case REQ_LIST_ROOMS: case REQ_LIST_SUBJECTS: case REQ_VIEW_RESULTS: return role != ROLE_NONE;
    case REQ_CREATE_ROOM: case REQ_START_ROOM:
    case REQ_ASSIGN_STUDENTS: case REQ_LIST_STUDENTS:
    case REQ_ADD_QUESTION: case REQ_EDIT_QUESTION: case REQ_SUBMIT_REVIEW: return role == ROLE_TEACHER;
    case REQ_LIST_QUESTIONS: return role == ROLE_TEACHER || role == ROLE_ADMIN;
    case REQ_LEAVE_ROOM: case REQ_JOIN_ROOM: case REQ_EXAM_READY: case ACK_EXAM_RCV:
        return role == ROLE_STUDENT;
    case REQ_UPDATE_ANS: case REQ_SUBMIT_EXAM:
    case REQ_VIEW_HISTORY: case REQ_PRACTICE:
        return role == ROLE_STUDENT || role == ROLE_TEACHER;
    case REQ_REVIEW_QUES: case REQ_ADM_SAVE_SUBJECT:
    case REQ_ADM_LIST_USERS: case REQ_ADM_CREATE_USER: case REQ_ADM_UPDATE_USER:
    case REQ_ADM_RESET_PWD: case REQ_ADM_VIEW_LOGS: case REQ_ADM_STATS:
    case REQ_ADM_CLOSE_ROOM: case REQ_ADM_KICK_SESSION: return role == ROLE_ADMIN;
    default: return 0;
    }
}

int auth_check_request(uint8_t opcode, const UserSession *sess,
                       const char *payload_token, const char **err_code) {
    UserRole role = (sess && sess->active) ? sess->role : ROLE_NONE;
    if (opcode == REQ_PING) return 0;

    if (!auth_can_execute(opcode, role)) {
        /* Người đã đăng nhập gọi lại REGISTER/LOGIN/RECONNECT -> INVALID_STATE; còn lại là PERMISSION_DENIED. */
        if (role != ROLE_NONE &&
            (opcode == REQ_REGISTER || opcode == REQ_LOGIN || opcode == REQ_RECONNECT)) {
            if (err_code) *err_code = "INVALID_STATE";
        } else {
            if (err_code) *err_code = "PERMISSION_DENIED";
        }
        return -1;
    }

    if (role == ROLE_NONE) return 0;

    if (!payload_token || strlen(payload_token) != 32 || strcmp(payload_token, sess->token) != 0) {
        if (err_code) *err_code = "PERMISSION_DENIED";
        return -1;
    }
    if (sess->must_change_pwd && opcode != REQ_CHANGE_PWD && opcode != REQ_LOGOUT) {
        if (err_code) *err_code = "MUST_CHANGE_PWD";
        return -1;
    }
    if (opcode == REQ_EXAM_READY || opcode == ACK_EXAM_RCV || opcode == REQ_UPDATE_ANS || opcode == REQ_SUBMIT_EXAM) {
        if (sess->exam_status != EXAM_ACTIVE && !sess->room_id) {
            if (err_code) *err_code = "INVALID_STATE";
            return -1;
        }
        /* Giảng viên chỉ được cập nhật đáp án/nộp bài khi đang ở chế độ luyện tập (room_id == 0). */
        if (role == ROLE_TEACHER && sess->room_id != 0) {
            if (err_code) *err_code = "PERMISSION_DENIED";
            return -1;
        }
    }
    return 0;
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

    /* Dọn phiên IDLE cũ của cùng user_id hoặc tái sử dụng slot trên cùng socket. */
    UserSession *slot = session_registry_find_by_fd(reg, fd, gen);
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        UserSession *cur = &reg->items[i];
        if (cur->active && cur != slot && strcmp(cur->user_id, user_id) == 0 &&
            cur->exam_status == EXAM_IDLE && !cur->room_id && !cur->pending && cur->socket_fd < 0) {
            session_registry_remove(reg, cur);
        }
    }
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

UserSession *session_registry_restore(SessionRegistry *reg, const char *token,
                                      const char *user_id, const char *username,
                                      const char *full_name, UserRole role,
                                      long room_id, int remaining_sec,
                                      int disconnect_count, const int *question_ids,
                                      const char *answers, const char *correct_opts,
                                      int total_questions, time_t now) {
    if (!reg || !token || strlen(token) != 32 || !user_id || !username ||
        role == ROLE_NONE || total_questions <= 0 || total_questions > 100) return NULL;
    UserSession *existing = session_registry_find_by_token(reg, token);
    if (existing) return existing;
    UserSession *slot = NULL;
    for (size_t i = 0; i < MAX_SESSIONS; ++i) {
        if (!reg->items[i].active) { slot = &reg->items[i]; break; }
    }
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->active = 1;
    snprintf(slot->token, sizeof(slot->token), "%s", token);
    snprintf(slot->user_id, sizeof(slot->user_id), "%s", user_id);
    snprintf(slot->username, sizeof(slot->username), "%s", username);
    snprintf(slot->full_name, sizeof(slot->full_name), "%s", full_name ? full_name : username);
    slot->role = role;
    slot->socket_fd = -1;
    slot->room_id = room_id;
    slot->exam_status = EXAM_ACTIVE;
    slot->remaining_sec = remaining_sec > 0 ? remaining_sec : 0;
    slot->paused = 1;
    slot->disconnect_count = disconnect_count;
    slot->disconnected_at = now;
    slot->last_active_time = now;
    slot->total_questions = total_questions;
    for (int i = 0; i < total_questions; ++i) {
        slot->question_ids[i] = question_ids ? question_ids[i] : 0;
        slot->answers[i] = answers ? answers[i] : 0;
        slot->correct_opts[i] = correct_opts ? correct_opts[i] : 0;
    }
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

int session_update_answer(UserSession *s, int q_index_1based, char option) {
    if (!s || !s->active || s->exam_status != EXAM_ACTIVE || s->paused) return -1;
    if (q_index_1based < 1 || q_index_1based > s->total_questions) return -1;
    if (option != 0 && option != '-' && (option < 'A' || option > 'D')) return -1;
    s->answers[q_index_1based - 1] = (option == '-') ? 0 : option;
    s->dirty = 1;
    return 0;
}

int session_grade_answers(const UserSession *s, int *correct_out) {
    if (!s || s->total_questions <= 0) return -1;
    int correct = 0;
    for (int i = 0; i < s->total_questions; ++i) {
        if (s->answers[i] && s->answers[i] == s->correct_opts[i]) ++correct;
    }
    if (correct_out) *correct_out = correct;
    return correct;
}
