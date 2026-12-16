/* SPDX-License-Identifier: GPL-3.0-or-later
 * see COPYING and README.md.
 */

/* command-line interface and file recovery.
 * platform-specific filesystem operations live in batch.cpp.
 */

#include "asf.h"
#include "batch.h"
#include "cipher.h"
#include "key.h"
#include "fileio.h"
#include "crypto/crypto.h"
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static wmadecrypt_message_fn message_fn;
static void *message_data;

void wmadecrypt_set_message_handler(wmadecrypt_message_fn fn, void *data)
{
    message_fn = fn;
    message_data = data;
}

/* per-file messages go to stdout/stderr unless a frontend installed a
 * handler (the gui shows them in its log instead).
 */
static void report(int is_error, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;

    va_start(ap, fmt);

    if (!message_fn) {
        vfprintf(is_error ? stderr : stdout, fmt, ap);
        va_end(ap);
        return;
    }

    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    message_fn(is_error, buf, message_data);
}

static void usage(void)
{
    fputs("usage: wmadecrypt input.wma output.wma\n"
          "       wmadecrypt input-directory [output-directory]\n"
          "       wmadecrypt --key input.wma\n"
          "       wmadecrypt --extract-seed drmclien.dll [offset]\n"
          "       wmadecrypt --self-test\n", stderr);
}

/* null output means key inspection only.
 * batch mode skips files without legacy drm headers.
 * truncated is set only after successful restoration.
 */
enum recovery_result recover_file(const char *input, const char *output,
                                  int batch_mode, int *truncated)
{
    struct pv2_asf a = {0};
    struct pv2_stats stats;
    uint8_t raw[6], media[20];
    const char *err = "unknown error";
    char *tmp = NULL;
    FILE *in = NULL, *out = NULL;
    enum recovery_result rc = RECOVERY_FAILED;

    in = open_input(input);

    if (!in) {
        report(1, "input: %s\n", strerror(errno));
        goto done;
    }

    if (pv2_read_header(in, &a, &err)) {
        if (batch_mode && !strcmp(err, "no legacy content encryption object")) {
            report(0, "skipped (no legacy drm header): %s\n", input);
            rc = RECOVERY_SKIPPED;
        } else {
            report(1, "%s: %s\n", input, err);
        }

        goto done;
    }

    if (pv2_derive(a.kid, raw, media)) {
        report(1, "key derivation failed\n");
        goto done;
    }

    if (!output) {
        char x[13], y[41];

        pv2_hex(raw, 6, x);
        pv2_hex(media, 20, y);

        report(0, "kid: %s\ncontent key: %s\nmedia key: %s\n",
               a.kid, x, y);

        rc = RECOVERY_RESTORED;
        goto done;
    }

    /* avoid leaving partial output at the destination. */
    out = open_temporary(output, &tmp);

    if (!out) {
        report(1, "temporary output: %s\n", strerror(errno));
        goto done;
    }

    if (pv2_restore(in, out, &a, media, &stats, &err)) {
        report(1, "%s: %s\n", input, err);
        goto done;
    }

    /* fclose can report delayed write errors.
     * the stream is invalid even if fclose fails.
     */
    if (fclose(out)) {
        out = NULL;
        report(1, "close output: %s\n", strerror(errno));
        goto done;
    }

    out = NULL;

    /* publication must not overwrite an existing destination. */
    if (publish_output(tmp, output)) {
        report(1, "publish output (does the destination exist?): %s\n",
               strerror(errno));
        goto done;
    }

    report(0, "restored: %s\npackets: %" PRIu64 ", payload bytes: %" PRIu64 "\n",
           output, stats.packets, stats.payload_bytes);

    if (truncated)
        *truncated = stats.truncated != 0;

    if (stats.truncated)
        report(1,
               "%s: warning: source data object is truncated; missing audio cannot be restored\n",
               input);

    rc = RECOVERY_RESTORED;

done:
    /* close handles before unlinking on windows.
     * linux publication leaves the temporary hard link behind.
     */
    if (out)
        fclose(out);

    if (in)
        fclose(in);

    if (tmp) {
        remove_temporary(tmp);
        free(tmp);
    }

    pv2_free_header(&a);

    return rc;
}

int wmadecrypt_main(int argc, char **argv)
{
    enum path_kind kind;

    if (argc == 2 && !strcmp(argv[1], "--self-test")) {
        if (crypto_test()) {
            fputs("crypto self-test failed\n", stderr);
            return 1;
        }

        if (pv2_key_test()) {
            fputs("key self-test failed\n", stderr);
            return 1;
        }

        if (pv2_cipher_test()) {
            fputs("payload self-test failed\n", stderr);
            return 1;
        }

        puts("crypto, key and payload self-tests passed");

        return 0;
    }

    if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--extract-seed")) {
        /* offset in the examined drm client. */
        long offset = 0x17c0;

        if (argc == 4) {
            char *end;

            errno = 0;
            offset = strtol(argv[3], &end, 0);

            if (errno || end == argv[3] || *end || offset < 0) {
                usage();
                return 2;
            }
        }

        if (pv2_extract_seed(argv[2], offset)) {
            fputs("seed extraction failed\n", stderr);
            return 1;
        }

        return 0;
    }

    if (argc == 3 && !strcmp(argv[1], "--key"))
        return recover_file(argv[2], NULL, 0, NULL) == RECOVERY_RESTORED
               ? 0 : 1;

    if (argc < 2 || argc > 3 || argv[1][0] == '-') {
        usage();
        return 2;
    }

    kind = path_type(argv[1]);

    if (kind == PATH_ERROR || kind == PATH_MISSING) {
        fprintf(stderr, "cannot open input: %s\n", argv[1]);
        return 1;
    }

    if (kind == PATH_DIRECTORY)
        return recover_tree(argv[1], argc == 3 ? argv[2] : NULL);

    if (argc != 3 || kind != PATH_FILE) {
        usage();
        return 2;
    }

    return recover_file(argv[1], argv[2], 0, NULL) == RECOVERY_RESTORED
           ? 0 : 1;
}