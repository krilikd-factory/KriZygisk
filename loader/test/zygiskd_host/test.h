// Shared helpers of the daemon host tests.
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

/// The process group of a daemon an e2e case started: killed when a CHECK fails.
extern pid_t test_daemon_pgid;

#ifndef TEST_ABI
#define TEST_ABI "x86_64"
#endif

struct test_case {
    const char *name;
    void (*fn)(void);
};

#define CHECK(c, ...)                                                                              \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "%s:%d: CHECK(%s) failed. ", __FILE__, __LINE__, #c);                  \
            fprintf(stderr, "" __VA_ARGS__);                                                       \
            fputc('\n', stderr);                                                                   \
            fflush(NULL);                                                                          \
            if (test_daemon_pgid > 0) kill(-test_daemon_pgid, SIGKILL);                            \
            _exit(1);                                                                              \
        }                                                                                          \
    } while (0)

void rm_rf(const char *p);
char *tmpdir(const char *tag);
void put(const char *path, const char *text);
void put_n(const char *path, const void *data, size_t n);
char *get(const char *path);
void mkdirs(const char *p);
bool wait_for(int ms, bool (*f)(void *), void *ctx);
