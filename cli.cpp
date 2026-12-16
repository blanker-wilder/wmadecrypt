/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */

/* command-line entry point. kept apart from batch.cpp so the gui can
 * link the same recovery code with its own main().
 */

#include "fileio.h"

#ifdef _WIN32
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>
#include <windows.h>

namespace fs = std::filesystem;
using std::string;

/* use wmain to avoid losing unicode filenames to the ansi code page. */
int wmain(int argc, wchar_t **argv)
{
    try {
        SetConsoleOutputCP(CP_UTF8);

        std::vector<string> args;
        std::vector<char *> pointers;

        /* collect pointers after the vector has finished growing. */
        for (int i = 0; i < argc; ++i)
            args.push_back(fs::path(argv[i]).u8string());

        for (auto &arg : args)
            pointers.push_back(arg.data());

        pointers.push_back(nullptr);

        return wmadecrypt_main(argc, pointers.data());

    } catch (const std::exception &error) {
        fprintf(stderr, "argument error: %s\n", error.what());
        return 1;
    }
}

#else

int main(int argc, char **argv)
{
    return wmadecrypt_main(argc, argv);
}

#endif