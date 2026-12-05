#include "db_engine.h"
#include "logger.h"
#include "network_engine.h"
#include "protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void usage(const char *name) {
    printf("Usage: %s [PORT]\n       %s --no-db [PORT]\n"
           "       %s --check-db\n       %s --create-admin USERNAME\n"
           "DATABASE_URL is required unless --no-db is used. SERVER_HOST defaults to 127.0.0.1.\n",
           name, name, name, name);
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--help")) { usage(argv[0]); return 0; }
    const char *url = getenv("DATABASE_URL");
    if (argc == 2 && !strcmp(argv[1], "--check-db")) return db_check(url);
    if (argc == 3 && !strcmp(argv[1], "--create-admin")) return db_create_admin(url, argv[2]);
    int no_db = argc > 1 && !strcmp(argv[1], "--no-db");
    int position = no_db ? 2 : 1;
    if (argc > position + 1) { usage(argv[0]); return 1; }
    const char *port_text = argc > position ? argv[position] : getenv("SERVER_PORT");
    unsigned short port;
    if (protocol_parse_port(port_text ? port_text : "8888", &port)) { fprintf(stderr, "Invalid port.\n"); return 1; }
    if (!no_db && (!url || !*url)) { fprintf(stderr, "Set DATABASE_URL or use --no-db for TCP smoke mode.\n"); return 1; }
    const char *host = getenv("SERVER_HOST");
    if (!host || !*host) host = "127.0.0.1";
    mkdir("logs", 0700);
    if (logger_open("logs/server_activity.log")) { perror("logs/server_activity.log"); return 1; }
    DbEngine *db = no_db ? NULL : db_engine_start(url);
    if (!no_db && !db) { logger_write("START", "ERROR", "DB workers could not start"); logger_close(); return 1; }
    logger_write("START", "OK", no_db ? "TCP smoke mode; no database" : "DB worker pool ready; connection verified on first DB job");
    int rc = network_run(host, port, db);
    db_engine_stop(db); logger_close(); return rc;
}
