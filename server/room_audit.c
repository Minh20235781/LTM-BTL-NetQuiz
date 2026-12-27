#include "room_audit.h"
#include "db_engine.h"
#include "logger.h"
#include <stdio.h>
#include <string.h>

/* Dùng chung thông tin vai trò, IP, seq cho phòng thi và bảng quản trị. */
static const char *room_action(uint8_t opcode) {
    switch (opcode) {
    case REQ_LIST_SUBJECTS: return "LIST_SUBJECTS";
    case REQ_ADM_SAVE_SUBJECT: return "ADM_SAVE_SUBJECT";
    case REQ_LIST_QUESTIONS: return "LIST_QUESTIONS";
    case REQ_ADD_QUESTION: return "ADD_QUESTION";
    case REQ_EDIT_QUESTION: return "EDIT_QUESTION";
    case REQ_SUBMIT_REVIEW: return "SUBMIT_REVIEW";
    case REQ_REVIEW_QUES: return "REVIEW_QUESTION";
    case REQ_ADM_VIEW_LOGS: return "ADM_VIEW_LOGS";
    case REQ_ADM_STATS: return "ADM_STATS";
    case REQ_CREATE_ROOM: return "CREATE_ROOM";
    case REQ_LIST_STUDENTS: return "LIST_STUDENTS";
    case REQ_ASSIGN_STUDENTS: return "ASSIGN_STUDENTS";
    case REQ_LIST_ROOMS: return "LIST_ROOMS";
    case REQ_JOIN_ROOM: return "JOIN_ROOM";
    case REQ_START_ROOM: return "START_ROOM";
    case ACK_EXAM_RCV: return "ACK_EXAM_RCV";
    case REQ_UPDATE_ANS: return "UPDATE_ANS";
    case REQ_SUBMIT_EXAM: return "SUBMIT_EXAM";
    case REQ_ADM_CLOSE_ROOM: return "ADM_CLOSE_ROOM";
    default: return NULL;
    }
}

RoomAudit room_audit_context(const UserSession *session, const char *ip, uint8_t opcode, uint32_t seq) {
    RoomAudit audit = {.action = room_action(opcode), .seq = seq};
    if (!audit.action && opcode != REQ_RECONNECT) return audit;
    if (session) {
        audit.role = session->role;
        memcpy(audit.username, session->username, sizeof(audit.username));
        if (!ip) ip = session->ip;
    }
    if (ip) snprintf(audit.ip, sizeof(audit.ip), "%s", ip);
    return audit;
}

void room_audit_write(DbEngine *db, const RoomAudit *audit, const char *result, const char *detail) {
    if (!audit->action) return;
    const char *role = audit->role == ROLE_TEACHER ? "TEACHER" :
                       audit->role == ROLE_STUDENT ? "STUDENT" :
                       audit->role == ROLE_ADMIN ? "ADMIN" : "NONE";
    char message[320], line[440];
    snprintf(message, sizeof(message), "role=%s seq=%u room_id=%ld %s", role, audit->seq,
             audit->room_id, detail);
    snprintf(line, sizeof(line), "ip=%s user=%s %s", audit->ip[0] ? audit->ip : "-",
             audit->username[0] ? audit->username : "-", message);
    logger_write(audit->action, result, line);
    if (db && db_engine_submit_log(db, audit->ip, audit->username, audit->action, result, message))
        logger_write("ROOM_AUDIT", "FAIL", "DB_QUEUE_UNAVAILABLE");
}

void room_audit_error(DbEngine *db, const RoomAudit *audit, const char *code) {
    if (!audit->action) return;
    int denied = !strcmp(code, "PERMISSION_DENIED") || !strcmp(code, "INVALID_TOKEN") ||
                 !strcmp(code, "MUST_CHANGE_PWD") || !strcmp(code, "JOIN_DENIED") ||
                 !strcmp(code, "START_DENIED") || !strcmp(code, "EXAM_DENIED") ||
                 !strcmp(code, "CLOSE_DENIED");
    char detail[128];
    snprintf(detail, sizeof(detail), "reason=%s", code);
    room_audit_write(db, audit, denied ? "DENIED" : "FAIL", detail);
}
