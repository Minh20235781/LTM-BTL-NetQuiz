#ifndef NETQUIZ_ROOM_RPC_H
#define NETQUIZ_ROOM_RPC_H
#include "db_engine.h"

void room_rpc_run(PGconn *conn, const DbJob *job, DbResult *result);

/* Dùng chung cách đóng gói các dòng SQL và mã lỗi cho các màn hình. */
void rpc_error(DbResult *result, const char *code);
void rpc_rows(DbResult *result, uint8_t opcode, PGresult *rows);
#endif
