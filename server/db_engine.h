#ifndef NETQUIZ_DB_ENGINE_H
#define NETQUIZ_DB_ENGINE_H
#include <libpq-fe.h>
#include <stdint.h>
typedef struct DbEngine DbEngine;
typedef struct {
    int client_fd;
    uint64_t client_generation;
    uint32_t seq_id;
    int ok;
} DbResult;
PGconn *db_connect(const char *url);
int db_check(const char *url);
int db_create_admin(const char *url, const char *username);
DbEngine *db_engine_start(const char *url);
int db_engine_notify_fd(const DbEngine *db);
int db_engine_submit_health(DbEngine *db, int fd, uint64_t generation, uint32_t seq);
int db_engine_pop(DbEngine *db, DbResult *result);
void db_engine_stop(DbEngine *db);
/* Job dispatch currently supports SELECT 1 only; extend with typed business jobs. */
#endif
