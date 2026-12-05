#ifndef NETQUIZ_SHA256_H
#define NETQUIZ_SHA256_H
#include <stddef.h>
int sha256_hex(const void *data, size_t size, char out[65]);
int random_hex(size_t bytes, char *out, size_t capacity);
int password_hash(const char *password, const char *salt, char out[65]);
int secure_equal(const char *a, const char *b);
#endif
