#ifndef NETQUIZ_ROOM_RPC_H
#define NETQUIZ_ROOM_RPC_H
#include "db_engine.h"

void room_rpc_run(PGconn *conn, const DbJob *job, DbResult *result);

#endif
