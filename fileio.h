/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMADECRYPT_FILEIO_H
#define WMADECRYPT_FILEIO_H
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* the core uses utf-8 paths and ordinary FILE streams. the filesystem
 * adapter deals with native filenames, directories and safe publication. */
enum path_kind { PATH_ERROR, PATH_MISSING, PATH_FILE, PATH_DIRECTORY, PATH_OTHER };
enum path_kind path_type(const char *path);
FILE *open_input(const char *path);
FILE *open_temporary(const char *output, char **temporary);
int publish_output(const char *temporary, const char *output);
void remove_temporary(const char *temporary);
int wmadecrypt_main(int argc, char **argv);

#ifdef __cplusplus
}
#endif
#endif
