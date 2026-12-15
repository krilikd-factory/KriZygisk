// C++ helpers over zkd_misc.h's line reader, plus RAII FILE/DIR handles.
#pragma once

#include <dirent.h>
#include <stdio.h>

#include <memory>
#include <string_view>

#include "fn_ref.hpp"
#include "zkd_misc.h"

inline void file_readline(bool trim, FILE *fp, FnRef<bool(std::string_view)> fn) {
    zkd_file_readline(
        trim, fp,
        [](const char *line, size_t len, void *ctx) -> bool {
            return (*static_cast<const FnRef<bool(std::string_view)> *>(ctx))(
                std::string_view(line, len));
        },
        const_cast<void *>(static_cast<const void *>(&fn)));
}

using sFILE = std::unique_ptr<FILE, decltype(&fclose)>;
using sDIR = std::unique_ptr<DIR, decltype(&closedir)>;

inline sDIR make_dir(DIR *dp) {
    return sDIR(dp, [](DIR *dp) { return dp ? closedir(dp) : 1; });
}

inline sFILE make_file(FILE *fp) {
    return sFILE(fp, [](FILE *fp) { return fp ? fclose(fp) : 1; });
}

static inline sDIR open_dir(const char *path) { return make_dir(opendir(path)); }

static inline sDIR xopen_dir(const char *path) { return make_dir(opendir(path)); }

static inline sDIR xopen_dir(int dirfd) { return make_dir(fdopendir(dirfd)); }

static inline sFILE open_file(const char *path, const char *mode) {
    return make_file(fopen(path, mode));
}

static inline sFILE xopen_file(const char *path, const char *mode) {
    return make_file(fopen(path, mode));
}

static inline sFILE xopen_file(int fd, const char *mode) { return make_file(fdopen(fd, mode)); }

inline void file_readline(bool trim, const char *file, FnRef<bool(std::string_view)> fn) {
    if (auto fp = open_file(file, "re")) file_readline(trim, fp.get(), fn);
}

inline void file_readline(const char *file, FnRef<bool(std::string_view)> fn) {
    file_readline(false, file, fn);
}
