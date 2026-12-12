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

#ifdef __cplusplus
}
#endif
#endif
