#ifndef NETQUIZ_CLIENT_NETWORK_H
#define NETQUIZ_CLIENT_NETWORK_H
#include <stddef.h>
/* Blocking helper: call from a worker, never GTK Main Loop. */
int client_ping(const char *ipv4, unsigned short port, char *message, size_t capacity);
#endif
