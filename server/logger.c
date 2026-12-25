#include "logger.h"
#include <pthread.h>
#include <stdio.h>
#include <time.h>

static FILE *log_file;
/* Khóa mutex bảo vệ luồng ghi stderr và file log khỏi bị đan xen dòng khi gọi từ nhiều luồng. */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

int logger_open(const char *path) {
    pthread_mutex_lock(&log_lock);
    if (log_file) fclose(log_file);
    log_file = fopen(path, "a");
    int ok = log_file ? 0 : -1;
    pthread_mutex_unlock(&log_lock);
    return ok;
}
void logger_write(const char *action, const char *result, const char *detail) {
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S%z", &tm);
    pthread_mutex_lock(&log_lock);
    fprintf(stderr, "%s [%s] %s %s\n", timestamp, result, action, detail ? detail : "");
    if (log_file) {
        fprintf(log_file, "%s [%s] %s %s\n", timestamp, result, action, detail ? detail : "");
        fflush(log_file);
    }
    pthread_mutex_unlock(&log_lock);
}
void logger_close(void) {
    pthread_mutex_lock(&log_lock);
    if (log_file) fclose(log_file);
    log_file = NULL;
    pthread_mutex_unlock(&log_lock);
}
