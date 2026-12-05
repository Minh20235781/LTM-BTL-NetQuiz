#ifndef NETQUIZ_LOGGER_H
#define NETQUIZ_LOGGER_H
int logger_open(const char *path);
void logger_write(const char *action, const char *result, const char *detail);
void logger_close(void);
/* TODO (Trong): enqueue parameterized activity_logs inserts via DB Engine. */
#endif
