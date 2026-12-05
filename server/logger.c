#include "logger.h"
#include <stdio.h>
#include <time.h>

static FILE *log_file;
int logger_open(const char *path) {
    log_file = fopen(path, "a");
    return log_file ? 0 : -1;
}
void logger_write(const char *action, const char *result, const char *detail) {
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S%z", &tm);
    fprintf(stderr, "%s [%s] %s %s\n", timestamp, result, action, detail ? detail : "");
    if (log_file) {
        fprintf(log_file, "%s [%s] %s %s\n", timestamp, result, action, detail ? detail : "");
        fflush(log_file);
    }
}
void logger_close(void) {
    if (log_file) fclose(log_file);
    log_file = NULL;
}
