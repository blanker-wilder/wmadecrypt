/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMADECRYPT_BATCH_H
#define WMADECRYPT_BATCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* a single file recovery returns restored, skipped, or failed. */
enum recovery_result {
    RECOVERY_RESTORED,
    RECOVERY_SKIPPED,
    RECOVERY_FAILED
};

enum recovery_result recover_file(const char *input, const char *output,
                                  int batch_mode, int *truncated);
int recover_tree(const char *input, const char *output);

/* recover_file normally prints its messages to stdout (progress) and
 * stderr (errors). a frontend such as the gui can redirect them; each
 * call receives one formatted message, possibly with embedded newlines.
 * pass null to restore the default.
 */
typedef void (*wmadecrypt_message_fn)(int is_error, const char *message,
                                      void *data);
void wmadecrypt_set_message_handler(wmadecrypt_message_fn fn, void *data);

#ifdef __cplusplus
}
#endif
#endif
