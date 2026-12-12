/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */
#ifndef PV2_ASF_H
#define PV2_ASF_H
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>

struct pv2_asf {
    uint8_t *header;
    size_t header_len, drm_off, drm_len, stream_off;
    uint32_t packet_size;
    unsigned stream_id;
    char kid[25];
};
struct pv2_stats {
    uint64_t packets, payload_bytes;
    unsigned truncated;
};
/* returns zero on success; error text points to a static string. */
int pv2_read_header(FILE *in, struct pv2_asf *asf, const char **error);
void pv2_free_header(struct pv2_asf *asf);
int pv2_restore(FILE *in, FILE *out, struct pv2_asf *asf,
                const uint8_t media[20], struct pv2_stats *stats, const char **error);
#endif
