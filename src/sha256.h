/* SHA-256 and what BBS passwords build on it (sha256.c) */
#ifndef GE_SHA256_H
#define GE_SHA256_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHA256_LEN 32

typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } Sha256;

void sha256_init(Sha256 *s);
void sha256_update(Sha256 *s, const void *data, size_t n);
void sha256_final(Sha256 *s, uint8_t out[SHA256_LEN]);
void sha256(const void *data, size_t n, uint8_t out[SHA256_LEN]);
void hmac_sha256(const void *key, size_t kn, const void *data, size_t n, uint8_t out[SHA256_LEN]);
void pbkdf2_sha256(const void *pw, size_t pn, const void *salt, size_t sn, int rounds, uint8_t out[SHA256_LEN]);

void hex_of(const uint8_t *p, size_t n, char *out);       /* out: 2n + 1 chars */
bool hex_to(const char *s, uint8_t *out, size_t n);       /* exactly 2n hex digits */
bool same_bytes(const uint8_t *a, const uint8_t *b, size_t n);   /* in constant time */
bool random_bytes(uint8_t *out, size_t n);                /* from the system; false if it has none */

#endif
