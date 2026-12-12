/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */

/* legacy personalv2 key derivation and research utilities. */

#include "key.h"
#include "fileio.h"
#include "crypto/crypto.h"
#include <stdio.h>
#include <string.h>

/* recovered from the legacy drm client.
 * the terminating nul is excluded from the hash.
 */
static const uint8_t seed[] = "7fRfjh2785mOM8olplNaf7wycOEpqawaHEa6463Q";

/* kid must be validated by the caller.
 * intermediate digests are binary, not hex strings.
 */
int pv2_derive(const char kid[25], uint8_t raw[6], uint8_t media[20])
{
    uint8_t seed_digest[20], message[30], part_digest[20];

    crypto_sha1(seed, sizeof(seed) - 1, seed_digest);
    memset(raw, 0, 6);

    /* use the original ascii kid, including any base64 padding. */
    memcpy(message + 6, kid, 24);

    for (unsigned part = 0; part < 3; ++part) {
        memcpy(message, seed_digest + 6 * part, 6);
        crypto_sha1(message, sizeof(message), part_digest);

        for (unsigned byte = 0; byte < 6; ++byte)
            raw[byte] ^= part_digest[byte];
    }

    /* both tested formats use six bytes despite the seven-byte
     * license field.
     */
    crypto_sha1(raw, 6, media);

    return 0;
}

/* out must have room for 2*n+1 bytes. */
void pv2_hex(const uint8_t *p, size_t n, char *out)
{
    static const char digits[] = "0123456789abcdef";

    for (size_t i = 0; i < n; ++i) {
        out[2*i] = digits[p[i] >> 4];
        out[2*i+1] = digits[p[i] & 15];
    }

    out[2*n] = '\0';
}

/* extract the seed from a known client block offset.
 * only used for research, not needed for restoration.
 */
int pv2_extract_seed(const char *path, long offset)
{
    FILE *f = open_input(path);
    uint8_t b[4096], out[41];
    unsigned state, count, maxgap, gap, counter = 2, n = 0;
    int i = 4091;

    if (!f) {
        perror(path);
        return -1;
    }

    if (fseek(f, offset, SEEK_SET) ||
        fread(b, 1, sizeof(b), f) != sizeof(b)) {
        fclose(f);
        return -1;
    }

    fclose(f);

    /* block metadata is big-endian. */
    state = (unsigned)b[4092] * 256 + b[4093];
    count = (unsigned)b[4094] * 256 + b[4095];

    if (count != sizeof(out)) return -1;

    maxgap = 4094 / count;
    gap = maxgap;

    while (i >= 0 && n < count) {
        state = ((state * 0x343fdu + 0x269ec3u) >> 16) & 0x7fffu;

        if (counter < gap) {
            ++counter;

            if (counter == 1) {
                if (--i < 0) break;

                b[i] = (uint8_t)(state >> 8);
                ++counter;
            }
        } else {
            gap = state % (maxgap - 2) + 2;
            counter = 0;
            out[n++] = b[i] ^ 0xffu;
        }

        --i;
    }

    /* comparison includes the terminating nul. */
    if (n != sizeof(out) || memcmp(out, seed, sizeof(seed)))
        return -1;

    printf("seed: %s\n", (const char *)out);

    return 0;
}

int pv2_key_test(void)
{
    /* archived recording and controlled runtime 10 rip, respectively. */
    static const struct {
        const char *kid, *content_hex, *media_hex;
    } vectors[] = {
        { "1eE/IleCh5FdtGMxy2DTcsV+", "faf6715d6744",
          "97c4cecc3fed401643b2bfd234f3fa248d84d3db" },

        { "brD3LyyF+YvXZDN9I2W3ps==", "ce55c29e27eb",
          "6c07f4d6339a3ed108b0f9f208d0d597b9bd4470" }
    };

    uint8_t raw[6], media[20];
    char a[13], b[41];

    for (size_t i = 0; i < sizeof(vectors)/sizeof(vectors[0]); ++i) {
        if (pv2_derive(vectors[i].kid, raw, media))
            return -1;

        pv2_hex(raw, sizeof(raw), a);
        pv2_hex(media, sizeof(media), b);

        if (strcmp(a, vectors[i].content_hex) ||
            strcmp(b, vectors[i].media_hex))
            return -1;
    }

    return 0;
}