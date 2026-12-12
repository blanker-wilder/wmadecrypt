/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */
#ifndef PV2_CIPHER_H
#define PV2_CIPHER_H
#include <stddef.h>
#include <stdint.h>

void pv2_decrypt_payload(const uint8_t media[20], uint8_t *data, size_t len);
int pv2_cipher_test(void);
#endif
