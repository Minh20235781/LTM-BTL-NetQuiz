#include "sha256.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <string.h>

static void to_hex(const unsigned char *data, size_t size, char *out) {
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        out[i * 2] = digits[data[i] >> 4]; out[i * 2 + 1] = digits[data[i] & 15];
    }
    out[size * 2] = '\0';
}
int sha256_hex(const void *data, size_t size, char out[65]) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    if (!EVP_Digest(data, size, digest, &n, EVP_sha256(), NULL) || n != 32) return -1;
    to_hex(digest, n, out);
    return 0;
}
int random_hex(size_t bytes, char *out, size_t capacity) {
    unsigned char buffer[32];
    if (!out || bytes == 0 || bytes > sizeof(buffer) || capacity < bytes * 2 + 1 ||
        RAND_bytes(buffer, (int)bytes) != 1) return -1;
    to_hex(buffer, bytes, out);
    OPENSSL_cleanse(buffer, sizeof(buffer));
    return 0;
}
int password_hash(const char *password, const char *salt, char out[65]) {
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    if (!ctx || !password || !salt) { EVP_MD_CTX_free(ctx); return -1; }
    int ok = EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1 &&
        EVP_DigestUpdate(ctx, password, strlen(password)) == 1 &&
        EVP_DigestUpdate(ctx, salt, strlen(salt)) == 1 &&
        EVP_DigestFinal_ex(ctx, digest, &n) == 1 && n == 32;
    EVP_MD_CTX_free(ctx);
    if (!ok) return -1;
    to_hex(digest, n, out);
    OPENSSL_cleanse(digest, sizeof(digest));
    return 0;
}
int secure_equal(const char *a, const char *b) {
    if (!a || !b || strlen(a) != strlen(b)) return 0;
    return CRYPTO_memcmp(a, b, strlen(a)) == 0;
}
