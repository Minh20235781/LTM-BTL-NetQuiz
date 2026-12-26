#ifndef NETQUIZ_QUESTION_BANK_H
#define NETQUIZ_QUESTION_BANK_H
#include "db_engine.h"

void question_bank_run(PGconn *conn, const DbJob *job, DbResult *out,
                       const char **args, size_t count);
#endif
