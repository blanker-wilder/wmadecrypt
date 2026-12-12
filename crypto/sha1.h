/* adapted from Brad Conte's sha1.h, public domain; see LICENSE. */
#ifndef WMADECRYPT_SHA1_H
#define WMADECRYPT_SHA1_H
#include "types.h"
#define SHA1_BLOCK_SIZE 20
typedef struct {
    BYTE data[64];
    WORD datalen;
    uint64_t bitlen;
    WORD state[5];
    WORD k[4];
} SHA1_CTX;
void sha1_init(SHA1_CTX *ctx);
void sha1_update(SHA1_CTX *ctx, const BYTE data[], size_t len);
void sha1_final(SHA1_CTX *ctx, BYTE hash[]);
#endif
