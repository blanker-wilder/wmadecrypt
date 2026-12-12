/* adapted from Brad Conte's sha256.h, public domain; see LICENSE. */
#ifndef WMADECRYPT_SHA256_H
#define WMADECRYPT_SHA256_H
#include "types.h"
#define SHA256_BLOCK_SIZE 32
typedef struct {
    BYTE data[64];
    WORD datalen;
    uint64_t bitlen;
    WORD state[8];
} SHA256_CTX;
void sha256_init(SHA256_CTX *ctx);
void sha256_update(SHA256_CTX *ctx, const BYTE data[], size_t len);
void sha256_final(SHA256_CTX *ctx, BYTE hash[]);
#endif
