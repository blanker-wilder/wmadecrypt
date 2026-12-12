/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */
#ifndef PV2_KEY_H
#define PV2_KEY_H
#include <stddef.h>
#include <stdint.h>

int pv2_derive(const char kid[25], uint8_t raw[6], uint8_t media[20]);
void pv2_hex(const uint8_t *p, size_t n, char *out);
int pv2_extract_seed(const char *path, long offset);
int pv2_key_test(void);
#endif
