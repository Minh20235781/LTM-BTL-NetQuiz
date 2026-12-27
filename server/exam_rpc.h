#ifndef NETQUIZ_EXAM_RPC_H
#define NETQUIZ_EXAM_RPC_H
#include "auth_session.h"
#include "network_engine.h"

typedef struct ExamPaper {
    int duration;
    int64_t ids[100];
    char order[100][5];
    char correct[100];
    size_t length;
    char data[MAX_PAYLOAD_SIZE];
} ExamPaper;

typedef struct {
    UserSession session;
    ExamPaper paper;
} ExamRecord;

enum { EXAM_SAVE = 1, EXAM_RESTORE = 2, EXAM_EXPIRE = 3 };

void exam_db_run(PGconn *conn, const DbJob *job, DbResult *result);
int exam_request(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, UserSession *s,
                 int fd, uint64_t gen, const PacketHeader *h, const uint8_t *payload, RoomAudit *audit);
void exam_result(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, const DbResult *res);
void exam_tick(NetworkServer *srv, DbEngine *db, SessionRegistry *reg, time_t now);
void exam_disconnect(SessionRegistry *reg, UserSession *s);
#endif
