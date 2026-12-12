/* SPDX-License-Identifier: GPL-3.0-or-later
 * license; see COPYING and README.md.
 */

/*
 * cross-platform filesystem operations and batch restoration.
 *
 * c++17 keeps the platform-specific filesystem mess out of the c99
 * media-processing code (aka less of a pain in the ass).
 *
 * paths crossing the c/c++ interface are utf-8.
 *
 * most of this code was derived from a personal project that went nowhere.
 */

#include "batch.h"
#include "fileio.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <random>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using std::string;
using std::error_code;

static fs::path native(const char *path)
{
    return fs::u8path(path);
}

/* also exclude windows junctions and other reparse points. */
static bool is_link(const fs::path &path, const fs::file_status &status)
{
    if (fs::is_symlink(status)) return true;

#ifdef _WIN32
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    (void)path;
    return false;
#endif
}

static path_kind kind(const fs::path &path)
{
    error_code ec;
    auto status = fs::symlink_status(path, ec);

    if (status.type() == fs::file_type::not_found) return PATH_MISSING;
    if (ec) return PATH_ERROR;
    if (is_link(path, status)) return PATH_OTHER;
    if (fs::is_directory(status)) return PATH_DIRECTORY;
    if (fs::is_regular_file(status)) return PATH_FILE;

    return PATH_OTHER;
}

/* trailing slashes can cause symlinks to be followed. */
static fs::path without_trailing_slash(fs::path path)
{
    while (path != path.root_path() && path.has_relative_path() && !path.has_filename())
        path = path.parent_path();

    return path;
}

extern "C" path_kind path_type(const char *path)
{
    try { return kind(without_trailing_slash(native(path))); }
    catch (...) { return PATH_ERROR; }
}

extern "C" FILE *open_input(const char *path)
{
#ifdef _WIN32
    try { return _wfopen(native(path).c_str(), L"rb"); }
    catch (...) { errno = EINVAL; return nullptr; }
#else
    return fopen(path, "rb");
#endif
}

/* use malloc so the c side can free the string. */
static char *copy_string(const string &s)
{
    char *p = static_cast<char *>(malloc(s.size() + 1));
    if (p) memcpy(p, s.c_str(), s.size() + 1);
    return p;
}

/* keep temporary output on the destination filesystem.
 * the caller owns the stream and filename.
 */
extern "C" FILE *open_temporary(const char *output, char **temporary)
{
    *temporary = nullptr;

    try {
        string name;
        int fd = -1;

#ifdef _WIN32
        std::random_device random;

        for (int attempt = 0; attempt < 32; ++attempt) {
            unsigned char suffix[8];
            static const char hex[] = "0123456789abcdef";

            for (auto &byte : suffix)
                byte = static_cast<unsigned char>(random());

            name = string(output) + ".tmp.";

            for (unsigned char c : suffix) {
                name += hex[c >> 4];
                name += hex[c & 15];
            }

            fd = _wopen(native(name.c_str()).c_str(),
                        _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                        _S_IREAD | _S_IWRITE);

            if (fd >= 0 || errno != EEXIST) break;
        }
#else
        name = string(output) + ".tmp.XXXXXX";
        fd = mkstemp(name.data());
#endif

        if (fd < 0) return nullptr;

        *temporary = copy_string(name);

        if (!*temporary) {
#ifdef _WIN32
            _close(fd);
#else
            close(fd);
#endif
            remove_temporary(name.c_str());
            errno = ENOMEM;
            return nullptr;
        }

#ifdef _WIN32
        FILE *out = _fdopen(fd, "wb");
        if (!out) _close(fd);
#else
        FILE *out = fdopen(fd, "wb");
        if (!out) close(fd);
#endif

        /* caller must remove the temporary file even if fdopen fails. */
        return out;

    } catch (...) {
        errno = EINVAL;
        return nullptr;
    }
}

/* use link() on linux since rename() can overwrite the destination.
 * caller removes the temporary directory entry afterwards.
 */
extern "C" int publish_output(const char *temporary, const char *output)
{
#ifdef _WIN32
    try {
        if (MoveFileExW(native(temporary).c_str(), native(output).c_str(), 0))
            return 0;

        DWORD error = GetLastError();

        errno = (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
                ? EEXIST : EACCES;

        return -1;

    } catch (...) {
        errno = EINVAL;
        return -1;
    }
#else
    return link(temporary, output);
#endif
}

extern "C" void remove_temporary(const char *temporary)
{
    try {
        error_code ec;
        fs::remove(native(temporary), ec);

        if (ec)
            fprintf(stderr, "warning: couldn't remove temporary file: %s\n", temporary);

    } catch (...) {
        fprintf(stderr, "warning: couldn't remove temporary file: %s\n", temporary);
    }
}

/* compare resolved path components, not string prefixes.
 * e.g. music2 is not inside music.
 */
static bool within(const fs::path &parent, const fs::path &path)
{
    auto a = parent.begin(), b = path.begin();

    for (; a != parent.end(); ++a, ++b) {
        if (b == path.end()) return false;

#ifdef _WIN32
        if (CompareStringOrdinal(a->c_str(), -1, b->c_str(), -1, TRUE) != CSTR_EQUAL)
            return false;
#else
        if (*a != *b) return false;
#endif
    }

    return true;
}

/* parent must already exist; don't accept directory links. */
static bool ensure_directory(const fs::path &path)
{
    error_code ec;
    fs::create_directory(path, ec);

    if (!ec && kind(path) == PATH_DIRECTORY) return true;

    fprintf(stderr, "cannot create or use directory: %s\n",
            path.u8string().c_str());

    return false;
}

/* resolve aliases and '..' before checking for overlapping trees.
 * an empty path means the destination is invalid.
 */
static fs::path destination_path(fs::path name)
{
    name = without_trailing_slash(name);

    if (kind(name) == PATH_DIRECTORY)
        return fs::canonical(name);

    if (kind(name) != PATH_MISSING || name.filename().empty() ||
        name.filename() == "." || name.filename() == "..")
        return {};

    auto parent = name.has_parent_path() ? name.parent_path() : fs::path(".");

    return fs::canonical(parent) / name.filename();
}

static bool is_wma(const fs::path &name)
{
    string ext = name.extension().u8string();

    for (char &c : ext)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';

    return ext == ".wma";
}

/* truncated is a subset of restored. */
struct batch_stats {
    size_t restored = 0;
    size_t skipped = 0;
    size_t failed = 0;
    size_t truncated = 0;
};

static void walk(const fs::path &input, const fs::path &output,
                 batch_stats &stats, unsigned depth)
{
    error_code ec;

    if (depth > 256) {
        fprintf(stderr, "directory depth limit: %s\n",
                input.u8string().c_str());

        ++stats.failed;
        return;
    }

    fs::directory_iterator it(input, ec), end;

    while (!ec && it != end) {
        auto src = it->path(), dst = output / src.filename();
        auto type = kind(src);

        if (type == PATH_ERROR || type == PATH_MISSING) {
            fprintf(stderr, "cannot inspect: %s\n",
                    src.u8string().c_str());

            ++stats.failed;

        } else if (type == PATH_DIRECTORY) {
            if (ensure_directory(dst))
                walk(src, dst, stats, depth + 1);
            else
                ++stats.failed;

        } else if (type == PATH_FILE && is_wma(src)) {
            auto existing = kind(dst);

            if (existing == PATH_ERROR) {
                fprintf(stderr, "cannot inspect destination: %s\n",
                        dst.u8string().c_str());

                ++stats.failed;

            } else if (existing != PATH_MISSING) {
                printf("skipped (destination exists): %s\n",
                       dst.u8string().c_str());

                ++stats.skipped;

            } else {
                int truncated = 0;

                auto result = recover_file(src.u8string().c_str(),
                                           dst.u8string().c_str(),
                                           1, &truncated);

                if (result == RECOVERY_RESTORED) {
                    ++stats.restored;
                    if (truncated) ++stats.truncated;
                } else if (result == RECOVERY_SKIPPED) {
                    ++stats.skipped;
                } else {
                    ++stats.failed;
                }
            }
        }

        it.increment(ec);
    }

    if (ec) {
        fprintf(stderr, "cannot scan directory: %s\n",
                input.u8string().c_str());

        ++stats.failed;
    }
}

/* default destination is a sibling directory with a -restored suffix. */
extern "C" int recover_tree(const char *input, const char *output)
{
    try {
        batch_stats stats;

        auto src = fs::canonical(native(input));
        auto dst = destination_path(
            output ? native(output) : fs::path(src).concat("-restored")
        );

        if (dst.empty()) {
            fputs("invalid destination directory (parent must exist)\n", stderr);
            return 1;
        }

        if (within(src, dst) || within(dst, src)) {
            fputs("input and output directories must be separate, non-overlapping trees\n",
                  stderr);
            return 1;
        }

        if (!ensure_directory(dst)) return 1;

        printf("scanning: %s\noutput: %s\n",
               src.u8string().c_str(),
               dst.u8string().c_str());

        walk(src, dst, stats, 0);

        printf("\nsummary: %zu restored (%zu truncated), %zu skipped, %zu failed\n",
               stats.restored, stats.truncated,
               stats.skipped, stats.failed);

        return stats.failed ? 1 : 0;

    } catch (const std::exception &error) {
        fprintf(stderr, "filesystem error: %s\n", error.what());
        return 1;
    }
}

#ifdef _WIN32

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