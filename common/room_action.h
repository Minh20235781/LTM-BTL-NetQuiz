#ifndef NETQUIZ_ROOM_ACTION_H
#define NETQUIZ_ROOM_ACTION_H
#include "protocol.h"

/* Chỉ các nghiệp vụ phòng thi thuộc task 7–12. */
static inline const char *room_action(uint8_t opcode) {
    switch (opcode) {
    case REQ_CREATE_ROOM: return "CREATE_ROOM";
    case REQ_ADD_QUESTION: return "ADD_QUESTION";
    case REQ_SUBMIT_REVIEW: return "SUBMIT_REVIEW";
    case REQ_REVIEW_QUES: return "REVIEW_QUESTION";
    case REQ_LIST_STUDENTS: return "LIST_STUDENTS";
    case REQ_ASSIGN_STUDENTS: return "ASSIGN_STUDENTS";
    case REQ_LIST_ROOMS: return "LIST_ROOMS";
    case REQ_JOIN_ROOM: return "JOIN_ROOM";
    case REQ_START_ROOM: return "START_ROOM";
    case NOTIFY_START_EXAM: return "NOTIFY_START_EXAM";
    case ACK_EXAM_RCV: return "ACK_EXAM_RCV";
    case REQ_UPDATE_ANS: return "UPDATE_ANS";
    case REQ_SUBMIT_EXAM: return "SUBMIT_EXAM";
    case NOTIFY_TIME_OUT: return "NOTIFY_TIME_OUT";
    case REQ_ADM_CLOSE_ROOM: return "ADM_CLOSE_ROOM";
    default: return NULL;
    }
}
#endif
