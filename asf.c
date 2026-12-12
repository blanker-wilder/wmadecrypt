/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */

/*
 * asf container parsing and restoration.
 *
 * intentionally supports a narrow subset of asf files rather than
 * implementing a general-purpose asf demuxer.
 *
 * header sizes, packet boundaries and trailing index objects are
 * preserved wherever possible. unsupported layouts are rejected
 * to avoid silently producing corrupt output.
 */

#include "asf.h"
#include "bytes.h"
#include "cipher.h"
#include <stdlib.h>
#include <string.h>

/* defensive allocation limits for untrusted file metadata.
 * these are implementation limits, not limits of the asf specification.
 */
#define HEADER_LIMIT (32u * 1024u * 1024u)
#define PACKET_LIMIT (1024u * 1024u)

/* asf object guids in their on-disk byte order (not printed uuid order). */
static const uint8_t header_id[16] = {0x30,0x26,0xb2,0x75,0x8e,0x66,0xcf,0x11,0xa6,0xd9,0,0xaa,0,0x62,0xce,0x6c};
static const uint8_t drm_id[16] = {0xfb,0xb3,0x11,0x22,0x23,0xbd,0xd2,0x11,0xb4,0xb7,0,0xa0,0xc9,0x55,0xfc,0x6e};
static const uint8_t ext_drm_id[16] = {0x14,0xe6,0x8a,0x29,0x22,0x26,0x17,0x4c,0xb9,0x35,0xda,0xe0,0x7e,0xe9,0x28,0x9c};
static const uint8_t file_id[16] = {0xa1,0xdc,0xab,0x8c,0x47,0xa9,0xcf,0x11,0x8e,0xe4,0,0xc0,0x0c,0x20,0x53,0x65};
static const uint8_t stream_id[16] = {0x91,0x07,0xdc,0xb7,0xb7,0xa9,0xcf,0x11,0x8e,0xe6,0,0xc0,0x0c,0x20,0x53,0x65};
static const uint8_t audio_id[16] = {0x40,0x9e,0x69,0xf8,0x4d,0x5b,0xcf,0x11,0xa8,0xfd,0,0x80,0x5f,0x5c,0x44,0x2b};
static const uint8_t data_id[16] = {0x36,0x26,0xb2,0x75,0x8e,0x66,0xcf,0x11,0xa6,0xd9,0,0xaa,0,0x62,0xce,0x6c};
static const uint8_t padding_id[16] = {0x74,0xd4,0x06,0x18,0xdf,0xca,0x09,0x45,0xa4,0xba,0x9a,0xab,0xcb,0x96,0xaa,0xe8};

/* validate the standard base64 alphabet without decoding the input. */
static int b64(unsigned c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '+' || c == '/';
}

/* two observed textual forms of a 24-character key identifier.
 * the older one has 24 base64 alphabet characters (18 decoded bytes).
 * the runtime 10 sample has 22 characters and two '=' signs (16 bytes).
 * do not decode, strip padding, or normalize case: the hash uses the text.
 */
static int supported_kid(const uint8_t *kid, size_t len)
{
    if (len != 24) return 0;
    for (size_t i = 0; i < 22; ++i)
        if (!b64(kid[i])) return 0;
    return (b64(kid[22]) && b64(kid[23])) ||
           (kid[22] == '=' && kid[23] == '=');
}

/* the label identifies the personal license path, not the entire drm scheme. */
static int personal(const uint8_t *p, size_t n)
{
    const char text[] = "personalv2";
    for (size_t i = 0; i + sizeof(text)-1 <= n; ++i) {
        size_t j;
        for (j = 0; j < sizeof(text)-1; ++j) {
            unsigned c = p[i+j];
            if (c >= 'A' && c <= 'Z') c += 'a'-'A';
            if (c != (unsigned char)text[j]) break;
        }
        if (j == sizeof(text)-1) return 1;
    }
    return 0;
}

/* content encryption object: secret data, protection type, kid, license url.
 * each field has a little-endian length followed by that many bytes.
 * secret data is checked for the observed shape; the derivation uses the kid.
 */
static int drm_fields(const uint8_t *p, size_t n, char kid[25])
{
    for (unsigned i = 0; i < 4; ++i) {
        size_t len, text_len;
        if (n < 4) return -1;
        len = rd32(p); p += 4; n -= 4;
        if (len > n) return -1;
        text_len = len;
        while (text_len && p[text_len-1] == 0) --text_len;
        if (i == 0 && len != 24) return -1;
        if (i == 1 && (text_len != 3 || memcmp(p, "DRM", 3))) return -1;
        if (i == 2) {
            if (!supported_kid(p, text_len)) return -1;
            memcpy(kid, p, 24); kid[24] = 0;
        }
        if (i == 3 && !personal(p, text_len)) return -1;
        p += len; n -= len;
    }
    return 0;
}

/* release owned header storage and reset all parsed metadata.
 * safe to call on a zero-initialized or previously cleared structure.
 */
void pv2_free_header(struct pv2_asf *a)
{
    free(a->header);
    memset(a, 0, sizeof(*a));
}

/* read and validate the complete asf header object.
 *
 * retain the original header bytes and record relevant object offsets
 * so the container can be modified without rebuilding its structure.
 *
 * returns 0 on success or -1 on failure, with a diagnostic in *err.
 * the caller owns the parsed header on success.
 * a must not already own an allocated header.
 */
int pv2_read_header(FILE *in, struct pv2_asf *a, const char **err)
{
    uint8_t first[30];
    uint64_t len;
    uint32_t count;
    size_t pos = 30;

    memset(a, 0, sizeof(*a));
    *err = "invalid asf header";

    if (fread(first, 1, sizeof(first), in) != sizeof(first) || memcmp(first, header_id, 16)) return -1;

    len = rd64(first+16); count = rd32(first+24);

    if (len < 30 || len > HEADER_LIMIT || count > (len-30)/24) return -1;

    a->header_len = (size_t)len;
    a->header = malloc(a->header_len);
    if (!a->header) { *err = "out of memory"; return -1; }

    memcpy(a->header, first, 30);
    if (fread(a->header+30, 1, a->header_len-30, in) != a->header_len-30) goto fail;

    /* each child object begins with a 16-byte guid and an 8-byte size.
     * validate its bounds before interpreting any object-specific fields.
     */
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t *p;
        uint64_t size;

        if (a->header_len-pos < 24) goto fail;

        p = a->header+pos; size = rd64(p+16);
        if (size < 24 || size > a->header_len-pos) goto fail;

        if (!memcmp(p, drm_id, 16)) {
            if (a->drm_off || drm_fields(p+24, (size_t)size-24, a->kid)) {
                *err = "unsupported drm header (requires a supported 24-character personalv2 kid)"; goto fail;
            }
            a->drm_off = pos; a->drm_len = (size_t)size;

        } else if (!memcmp(p, ext_drm_id, 16)) {
            *err = "extended drm is not supported"; goto fail;

        } else if (!memcmp(p, file_id, 16)) {
            /* require equal minimum and maximum packet sizes.
             * variable-size packet layouts are outside the supported subset.
             */
            if (size < 104 || a->packet_size || rd32(p+92) != rd32(p+96)) goto fail;
            a->packet_size = rd32(p+96);
            if (a->packet_size < 27 || a->packet_size > PACKET_LIMIT) goto fail;

        } else if (!memcmp(p, stream_id, 16)) {
            /* one audio stream, without inter-packet audio scrambling. */
            uint32_t type_len, ec_len;

            if (size < 78 || a->stream_off || memcmp(p+24, audio_id, 16)) {
                *err = "only a single audio stream is supported"; goto fail;
            }

            type_len = rd32(p+64); ec_len = rd32(p+68);

            if ((uint64_t)type_len + ec_len > size-78 ||
                (ec_len && p[78+(size_t)type_len] != 1)) {
                *err = "unsupported audio scrambling"; goto fail;
            }

            a->stream_off = pos;
            a->stream_id = rd16(p+72) & 127;
            if (!a->stream_id) goto fail;
        }

        pos += (size_t)size;
    }

    /* require the declared objects to account for the entire header
     * and ensure all metadata required by the packet parser is present.
     */
    if (pos != a->header_len || !a->stream_off || !a->packet_size) goto fail;
    if (!a->drm_off) { *err = "no legacy content encryption object"; goto fail; }

    return 0;

fail:
    pv2_free_header(a);
    return -1;
}

/* preserve the file's offsets: replace the drm object with equal-size padding. */
static void clear_header(struct pv2_asf *a)
{
    uint8_t *p = a->header+a->drm_off;
    memcpy(p, padding_id, 16);
    memset(p+24, 0, a->drm_len-24);
    p = a->header+a->stream_off+72;
    wr16(p, (uint16_t)(rd16(p) & 0x7fff));
}

/* narrow parser for the exact fixed-size, single-payload layout in the corpus.
 *
 * packet offsets are specific to this layout and must not be treated
 * as universal asf packet offsets.
 *
 * validate the expected structure before modifying payload bytes.
 * reject other layouts rather than accidentally corrupting their headers.
 */
static int decrypt_packet(uint8_t *p, size_t got, uint32_t nominal,
                          unsigned stream, const uint8_t media[20], size_t *used)
{
    size_t payload;

    if (got < 27 || p[0] != 0x82 || p[1] || p[2] || p[3] != 0x08 || p[4] != 0x5d) return -1;
    if ((p[12] & 127) != stream || rd32(p+14) != 0 || p[18] != 8) return -1;
    if (p[5] > nominal-27) return -1;

    payload = nominal-27-p[5];
    if (rd32(p+19) != payload) return -1;

    /* a short final read may end inside a payload. the cipher needs its
     * original last word, so this best-effort output is not a repair.
     */
    if (payload > got-27) payload = got-27;
    if (!payload) return -1;

    pv2_decrypt_payload(media, p+27, payload);
    *used = payload;

    return 0;
}

/* restore the data object using bounded, packet-at-a-time processing.
 *
 * memory usage does not grow with the size of the input file.
 * the input stream must be positioned immediately after the header.
 * the parsed header is modified in place during restoration.
 *
 * the caller retains ownership of both file streams and the parsed
 * header, and is responsible for handling partial output on failure.
 *
 * returns 0 on success or -1 on failure, with a diagnostic in *err.
 * success may include truncated input, as indicated by stats->truncated.
 */
int pv2_restore(FILE *in, FILE *out, struct pv2_asf *a,
                const uint8_t media[20], struct pv2_stats *stats, const char **err)
{
    uint8_t data[50], *packet;
    uint64_t remaining;
    int rc = -1;

    memset(stats, 0, sizeof(*stats));
    *err = "invalid asf data object";

    if (fread(data, 1, sizeof(data), in) != sizeof(data) || memcmp(data, data_id, 16) || rd64(data+16) < 50) return -1;

    /* verify that the declared data size and packet count agree
     * with the fixed packet size obtained from the file properties.
     */
    remaining = rd64(data+16)-50;
    if (!remaining || remaining % a->packet_size || rd64(data+40) != remaining/a->packet_size) return -1;

    packet = malloc(a->packet_size);
    if (!packet) { *err = "out of memory"; return -1; }

    clear_header(a);

    *err = "output write failed";
    if (fwrite(a->header, 1, a->header_len, out) != a->header_len || fwrite(data, 1, sizeof(data), out) != sizeof(data)) goto done;

    /* process only the declared data object.
     * distinguish premature end-of-file from an actual read error.
     * successfully processed truncated input is reported through stats.
     */
    while (remaining) {
        size_t n = fread(packet, 1, a->packet_size, in), used = 0;

        if (ferror(in)) { *err = "input read failed"; goto done; }
        if (n != a->packet_size) stats->truncated = 1;
        if (!n) break;

        if (decrypt_packet(packet, n, a->packet_size, a->stream_id, media, &used)) {
            *err = "unsupported or malformed asf packet"; goto done;
        }

        if (fwrite(packet, 1, n, out) != n) { *err = "output write failed"; goto done; }

        ++stats->packets;
        stats->payload_bytes += used;
        remaining -= n;

        if (n != a->packet_size) break;
    }

    if (!stats->packets) { *err = "no audio payloads"; goto done; }

    /* copy any trailing index objects unchanged.
     * truncated files remain truncated; missing data is not synthesized.
     */
    if (!stats->truncated) {
        size_t n;
        while ((n = fread(packet, 1, a->packet_size, in)) != 0) {
            if (fwrite(packet, 1, n, out) != n) { *err = "output write failed"; goto done; }
        }
        if (ferror(in)) { *err = "input read failed"; goto done; }
    }

    rc = 0;

done:
    free(packet);
    return rc;
}