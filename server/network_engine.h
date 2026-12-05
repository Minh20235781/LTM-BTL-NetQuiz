#ifndef NETQUIZ_NETWORK_ENGINE_H
#define NETQUIZ_NETWORK_ENGINE_H
#include "db_engine.h"
int network_run(const char *host, unsigned short port, DbEngine *db);
#endif
