/* SPDX-License-Identifier: LGPL-2.1-or-later
 * asf payload cipher, adapted from the public asfcrypt.c implementation.
 * original copyright (c) 2007 Reimar Doeffinger; derived from freeme/freeme2.
 * native c adaptation and modifications, december 2026.
 * see COPYING.LESSER and README.md. no libav* code is linked at runtime.
 */
#include "cipher.h"
#include "bytes.h"
#include "crypto/crypto.h"
#include <string.h>

/* rc4 is used only for compatibility with the old media format. */
static void rc4_xor(const uint8_t *key, unsigned keylen, uint8_t *p, size_t n)
{
    /* initialize and permute the state, then xor the generated keystream. */
    uint8_t s[256], t;
    unsigned i, j = 0;
    for (i = 0; i < 256; ++i) s[i] = (uint8_t)i;
    for (i = 0; i < 256; ++i) {
        j = (j + s[i] + key[i % keylen]) & 255;
        t = s[i]; s[i] = s[j]; s[j] = t;
    }
    i = j = 0;
    while (n--) {
        i = (i + 1) & 255;
        j = (j + s[i]) & 255;
        t = s[i]; s[i] = s[j]; s[j] = t;
        *p++ ^= s[(s[i] + s[j]) & 255];
    }
}

/* multiswap works on 32-bit halves. unsigned overflow is intentional:
 * it implements arithmetic modulo 2^32. odd multipliers are invertible
 * in that ring, which lets us undo the chain for the last complete word.
 */
static uint32_t swap_halves(uint32_t x) { return (x << 16) | (x >> 16); }
static uint32_t inverse_odd(uint32_t x)
{
    uint32_t r = 1;
    for (unsigned i = 0; i < 5; ++i) r *= 2u - x * r;
    return r;
}
static uint32_t forward(const uint32_t *k, uint32_t x)
{
    for (unsigned i = 0; i < 5; ++i) {
        if (i) x = swap_halves(x);
        x *= k[i];
    }
    return x + k[5];
}
static uint32_t backward(const uint32_t *k, uint32_t x)
{
    x -= k[5];
    for (int i = 4; i >= 0; --i) {
        x *= k[i];
        if (i) x = swap_halves(x);
    }
    return x;
}
static uint64_t chain(const uint32_t k[12], uint64_t state, uint64_t word)
{
    uint32_t a = forward(k, (uint32_t)word + (uint32_t)state);
    uint32_t b = forward(k + 6, (uint32_t)(word >> 32) + a);
    return (uint64_t)((uint32_t)(state >> 32) + a + b) << 32 | b;
}
static uint64_t unchain(const uint32_t k[12], uint64_t state, uint64_t word)
{
    uint32_t b = (uint32_t)word;
    uint32_t a = (uint32_t)(word >> 32) - b - (uint32_t)(state >> 32);
    uint32_t hi = backward(k + 6, b) - a;
    uint32_t lo = backward(k, a) - (uint32_t)state;
    return (uint64_t)hi << 32 | lo;
}

void pv2_decrypt_payload(const uint8_t media[20], uint8_t *data, size_t len)
{
    uint8_t material[64] = {0}, packet_key[8];
    uint32_t k[12];
    uint64_t state = 0, word;
    uint8_t in[8], out[8];
    size_t last;

    /* the historical cipher uses a simple xor for very short payloads. */
    if (len < 16) {
        for (size_t i = 0; i < len; ++i) data[i] ^= media[i];
        return;
    }
    /* expand the first twelve media-key bytes into multiswap material. */
    rc4_xor(media, 12, material, sizeof(material));
    for (unsigned i = 0; i < 12; ++i) k[i] = rd32(material + 4*i) | 1u;

    /* the last complete 64-bit word carries the wrapped packet key. */
    last = (len / 8 - 1) * 8;
    for (unsigned i = 0; i < 8; ++i) in[i] = data[last+i] ^ material[56+i];
    crypto_des_decrypt(media + 12, in, out);
    for (unsigned i = 0; i < 8; ++i) packet_key[i] = out[i] ^ material[48+i];

    /* decrypt the payload and reconstruct its final complete word. */
    rc4_xor(packet_key, 8, data, len);
    for (size_t i = 0; i < last; i += 8) state = chain(k, state, rd64(data+i));
    for (unsigned i = 0; i < 12; ++i) if (i % 6 != 5) k[i] = inverse_odd(k[i]);
    word = rd64(packet_key);
    word = (word << 32) | (word >> 32);
    wr64(data + last, unchain(k, state, word));
}

/* synthetic ciphertext test, checked against the public reference decoder. */
int pv2_cipher_test(void)
{
    static const uint8_t key[20] = {
        0x97,0xc4,0xce,0xcc,0x3f,0xed,0x40,0x16,0x43,0xb2,
        0xbf,0xd2,0x34,0xf3,0xfa,0x24,0x8d,0x84,0xd3,0xdb
    };
    static const uint8_t expected[32] = {
        0x96,0xa9,0xed,0xd3,0x03,0x80,0xe7,0xc0,0xbc,0x87,0x04,0x22,0xf7,0x57,0x0a,0x04,
        0x99,0x2a,0x3f,0x0c,0xb2,0x9d,0x39,0x36,0x29,0x91,0x82,0x8e,0xf3,0x87,0x7b,0x75
    };
    uint8_t payload[2973], digest[32], short_payload[8] = {0};
    pv2_decrypt_payload(key, short_payload, sizeof(short_payload));
    if (memcmp(short_payload, key, sizeof(short_payload))) return -1;
    for (size_t i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)(i*37+13);
    pv2_decrypt_payload(key, payload, sizeof(payload));
    crypto_sha256(payload, sizeof(payload), digest);
    return memcmp(digest, expected, sizeof(digest)) ? -1 : 0;
}
