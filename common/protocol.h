#ifndef NETQUIZ_PROTOCOL_H
#define NETQUIZ_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define PROTOCOL_HEADER_SIZE 16u
#define PROTOCOL_VERSION 0x01u
#define MAX_PAYLOAD_SIZE 65536u
#define MAX_FRAME_SIZE (PROTOCOL_HEADER_SIZE + MAX_PAYLOAD_SIZE)
#define SESSION_TTL_SEC 300
<<<<<<< HEAD
#define MAX_EXAM_DISCONNECTS 3
=======
#define MAX_DISCONNECT_COUNT 3
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
#define SNAPSHOT_INTERVAL_SEC 10

typedef enum { ROLE_NONE = 0, ROLE_TEACHER = 1, ROLE_STUDENT = 2, ROLE_ADMIN = 3 } UserRole;

typedef enum {
    REQ_REGISTER = 0x01, RES_REGISTER = 0x02,
    REQ_LOGIN = 0x03, RES_LOGIN = 0x04, REQ_LOGOUT = 0x05,
    REQ_RECONNECT = 0x06, RES_RECONNECT = 0x07,
    REQ_CREATE_ROOM = 0x10, RES_CREATE_ROOM = 0x11,
    REQ_LIST_ROOMS = 0x12, RES_LIST_ROOMS = 0x13,
    REQ_JOIN_ROOM = 0x14, RES_JOIN_ROOM = 0x15,
    REQ_START_ROOM = 0x16, NOTIFY_START_EXAM = 0x17, ACK_EXAM_RCV = 0x18,
    REQ_ASSIGN_STUDENTS = 0x19, RES_ASSIGN_STUDENTS = 0x1a,
    REQ_LIST_STUDENTS = 0x1b, RES_LIST_STUDENTS = 0x1c,
    REQ_UPDATE_ANS = 0x20, RES_UPDATE_ANS = 0x21,
    REQ_SUBMIT_EXAM = 0x22, RES_SUBMIT_EXAM = 0x23, NOTIFY_TIME_OUT = 0x24,
    REQ_PRACTICE = 0x30, RES_PRACTICE = 0x31,
    REQ_VIEW_RESULTS = 0x40, RES_VIEW_RESULTS = 0x41,
    REQ_VIEW_HISTORY = 0x42, RES_VIEW_HISTORY = 0x43,
    REQ_ADD_QUESTION = 0x50, REQ_REVIEW_QUES = 0x51,
<<<<<<< HEAD
    REQ_LIST_QUESTIONS = 0x52, RES_LIST_QUESTIONS = 0x53, REQ_SUBMIT_REVIEW = 0x54,
=======
    REQ_LIST_QUESTIONS = 0x52, RES_LIST_QUESTIONS = 0x53,
    REQ_SUBMIT_REVIEW = 0x54,
>>>>>>> 544f309eac9b4ca0d323492bb21597eddf3aee3e
    REQ_PING = 0x60, RES_PONG = 0x61,
    REQ_ADM_LIST_USERS = 0x70, RES_ADM_LIST_USERS = 0x71,
    REQ_ADM_CREATE_USER = 0x72, RES_ADM_CREATE_USER = 0x73,
    REQ_ADM_UPDATE_USER = 0x74, RES_ADM_UPDATE_USER = 0x75,
    REQ_ADM_RESET_PWD = 0x76, RES_ADM_RESET_PWD = 0x77,
    REQ_ADM_VIEW_LOGS = 0x78, RES_ADM_VIEW_LOGS = 0x79,
    REQ_ADM_STATS = 0x7a, RES_ADM_STATS = 0x7b,
    REQ_ADM_CLOSE_ROOM = 0x7c, RES_ADM_CLOSE_ROOM = 0x7d,
    REQ_ADM_KICK_SESSION = 0x7e, RES_ADM_KICK_SESSION = 0x7f,
    RES_ERROR = 0xff
} Opcode;

/* Host representation only. Never send this struct directly over the wire. */
typedef struct {
    uint8_t opcode;
    uint32_t seq_id;
    uint32_t payload_len;
    uint16_t checksum;
} PacketHeader;

uint16_t protocol_checksum(const void *data, size_t size);
int protocol_encode(uint8_t *out, size_t capacity, uint8_t opcode, uint32_t seq,
                    const void *payload, size_t size);
int protocol_decode_header(const uint8_t bytes[PROTOCOL_HEADER_SIZE], PacketHeader *out);
ssize_t readn(int fd, void *buffer, size_t size);
ssize_t writen(int fd, const void *buffer, size_t size);
int protocol_parse_port(const char *text, unsigned short *port);

#endif
