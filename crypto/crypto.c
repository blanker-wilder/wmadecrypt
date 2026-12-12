/* SPDX-License-Identifier: GPL-3.0-or-later
 * little wrappers so the rest of the program doesn't need to know the
 * upstream api. three old primitives, not an entire crypto framework.
 */
#include "crypto.h"
#include "sha1.h"
#include "sha256.h"
#include "des.h"
#include <string.h>

void crypto_sha1(const uint8_t *data, size_t len, uint8_t out[20])
{
    SHA1_CTX ctx;
    sha1_init(&ctx);
    sha1_update(&ctx, data, len);
    sha1_final(&ctx, out);
}

void crypto_sha256(const uint8_t *data, size_t len, uint8_t out[32])
{
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

void crypto_des_decrypt(const uint8_t key[8], const uint8_t in[8], uint8_t out[8])
{
    uint8_t schedule[16][6];
    des_key_setup(key, schedule, DES_DECRYPT);
    des_crypt(in, out, (const uint8_t (*)[6])schedule);
}

/* published known answers, plus the existing media tests in key/cipher.c.
 * check both digest padding branches and a high-bit des key.
 */
int crypto_test(void)
{
    static const uint8_t msg[] = "abc";
    static const uint8_t longmsg[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    static const uint8_t sha1_abc[20] = {
        0xa9,0x99,0x3e,0x36,0x47,0x06,0x81,0x6a,0xba,0x3e,0x25,0x71,0x78,0x50,0xc2,0x6c,0x9c,0xd0,0xd8,0x9d
    };
    static const uint8_t sha1_long[20] = {
        0x84,0x98,0x3e,0x44,0x1c,0x3b,0xd2,0x6e,0xba,0xae,0x4a,0xa1,0xf9,0x51,0x29,0xe5,0xe5,0x46,0x70,0xf1
    };
    static const uint8_t sha256_abc[32] = {
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
    };
    static const uint8_t sha256_long[32] = {
        0x24,0x8d,0x6a,0x61,0xd2,0x06,0x38,0xb8,0xe5,0xc0,0x26,0x93,0x0c,0x3e,0x60,0x39,
        0xa3,0x3c,0xe4,0x59,0x64,0xff,0x21,0x67,0xf6,0xec,0xed,0xd4,0x19,0xdb,0x06,0xc1
    };
    static const uint8_t key[8] = {0x13,0x34,0x57,0x79,0x9b,0xbc,0xdf,0xf1};
    static const uint8_t encrypted[8] = {0x85,0xe8,0x13,0x54,0x0f,0x0a,0xb4,0x05};
    static const uint8_t plain[8] = {0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef};
    uint8_t out[32];
    crypto_sha1(msg, sizeof(msg)-1, out);
    if (memcmp(out, sha1_abc, 20)) return -1;
    crypto_sha1(longmsg, sizeof(longmsg)-1, out);
    if (memcmp(out, sha1_long, 20)) return -1;
    crypto_sha256(msg, sizeof(msg)-1, out);
    if (memcmp(out, sha256_abc, 32)) return -1;
    crypto_sha256(longmsg, sizeof(longmsg)-1, out);
    if (memcmp(out, sha256_long, 32)) return -1;
    crypto_des_decrypt(key, encrypted, out);
    return memcmp(out, plain, 8) ? -1 : 0;
}
