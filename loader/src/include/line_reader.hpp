#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Reads a text file line by line without stdio. fopen() and getline() keep the text in blocks that
// libc allocates and frees itself, out of reach of hygiene.cpp's --wrap=free / --wrap=realloc: the
// /proc/self/maps lines that name libzygisk.so and the modules, and the mount table, stayed readable
// in the freed heap of every app (the leak NyaZygisk 522fa82 closed with setvbuf). Here the read
// buffer is on the stack and wiped, and the line block is ours, so hygiene.cpp wipes it.
class LineReader {
public:
    explicit LineReader(const char *path) : fd_(open(path, O_RDONLY | O_CLOEXEC)) {}
    ~LineReader() {
        if (fd_ >= 0) close(fd_);
        free(line_);
        memset(io_, 0, sizeof(io_));
        __asm__ volatile("" : : "r"(io_) : "memory");  // keep the memset
    }
    LineReader(const LineReader &) = delete;
    LineReader &operator=(const LineReader &) = delete;

    explicit operator bool() const { return fd_ >= 0; }

    // The next line, NUL-terminated and without its '\n', valid until the next call; nullptr at
    // the end of the file, on a read error or without memory. `len` may be null.
    char *next(size_t *len = nullptr) {
        if (fd_ < 0) return nullptr;
        size_t n = 0;
        for (;;) {
            if (pos_ == end_) {
                const ssize_t r = TEMP_FAILURE_RETRY(read(fd_, io_, sizeof(io_)));
                if (r <= 0) {
                    if (r < 0 || n == 0) return nullptr;
                    break;  // a last line without '\n'
                }
                pos_ = 0;
                end_ = static_cast<size_t>(r);
            }
            const char *from = io_ + pos_;
            const auto *nl = static_cast<const char *>(memchr(from, '\n', end_ - pos_));
            const size_t part = nl ? static_cast<size_t>(nl - from) : end_ - pos_;
            if (n + part + 1 > cap_) {
                size_t cap = cap_ ? cap_ : 512;
                while (cap < n + part + 1) cap *= 2;
                char *grown = static_cast<char *>(realloc(line_, cap));
                if (grown == nullptr) return nullptr;
                line_ = grown;
                cap_ = cap;
            }
            memcpy(line_ + n, from, part);
            n += part;
            pos_ += part + (nl ? 1 : 0);
            if (nl) break;
        }
        line_[n] = '\0';
        if (len) *len = n;
        return line_;
    }

private:
    int fd_;
    char *line_ = nullptr;
    size_t cap_ = 0, pos_ = 0, end_ = 0;
    char io_[4096];
};
