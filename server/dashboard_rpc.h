#ifndef NETQUIZ_DASHBOARD_RPC_H
#define NETQUIZ_DASHBOARD_RPC_H
#include "db_engine.h"

void dashboard_rpc_run(PGconn *conn, const DbJob *job, DbResult *result);
#endif
