/* local glue around the borrowed primitives; no external crypto library. */
#ifndef WMADECRYPT_CRYPTO_H
#define WMADECRYPT_CRYPTO_H
#include <stddef.h>
#include <stdint.h>
void crypto_sha1(const uint8_t *data, size_t len, uint8_t out[20]);
void crypto_sha256(const uint8_t *data, size_t len, uint8_t out[32]);
void crypto_des_decrypt(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);
int crypto_test(void);
#endif
