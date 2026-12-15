// Host contract of the C daemon (loader/src/daemon): the 72 cases of the former Rust suite
// (zygiskd/hosttest at ac79dd9), translated one to one, plus cases where that suite was thin
// (wire format, end-to-end protocol against the loader's client: see e2e.c).
//
// Real Linux inotify on temporary directories, real child processes, real socket pairs. Each
// case runs in its own forked process (fresh globals, exact descriptor counts), several at a
// time. Usage: t [-j N] [name-substring...]
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "zd.h"
#include "test.h"

const char *zd_log_tag = "zygiskd-host";
pid_t test_daemon_pgid;

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    if (getenv("KZ_VERBOSE") == NULL) return 0;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%d %s] ", prio, tag);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return 0;
}

// PLOGE of the loader's client (common/daemon.c, socket_utils.c): kz_ploge is in common/misc.c
// on the phone, which this harness does not link. Same line, through the log stub above.
void kz_ploge(const char *fmt, ...) {
    int e = errno;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    __android_log_print(6, "zygisk-core64", "%s failed with %d: %s", msg, e, strerror(e));
    errno = e;
}

int __system_property_get(const char *name, char *value) {
    const char *v = strcmp(name, "ro.product.cpu.abi") == 0 ? TEST_ABI : "";
    if (strcmp(name, "ro.build.version.sdk") == 0) v = "35";
    strcpy(value, v);
    return (int) strlen(v);
}

// ---------------------------------------------------------------------------------------------
// Helpers

static int rm_cb(const char *p, const struct stat *st, int flag, struct FTW *ftw) {
    (void) st, (void) flag, (void) ftw;
    remove(p);
    return 0;
}

void rm_rf(const char *p) { nftw(p, rm_cb, 16, FTW_DEPTH | FTW_PHYS); }

char *tmpdir(const char *tag) {
    char *t = xasprintf("/tmp/kz-%s-%d-XXXXXX", tag, (int) getpid());
    if (mkdtemp(t) == NULL) {
        perror("mkdtemp");
        _exit(1);
    }
    return t;
}

void put(const char *path, const char *text) { put_n(path, text, strlen(text)); }

void put_n(const char *path, const void *data, size_t n) {
    if (!write_file(path, data, n)) {
        fprintf(stderr, "write %s: %s\n", path, strerror(errno));
        _exit(1);
    }
}

char *get(const char *path) {
    char *t = read_file(path, NULL, 0, NULL);
    return t;
}

void mkdirs(const char *p) {
    char *c = xstrdup(p);
    for (char *s = c + 1; *s; s++) {
        if (*s == '/') {
            *s = '\0';
            mkdir(c, 0755);
            *s = '/';
        }
    }
    mkdir(c, 0755);
    free(c);
}

bool wait_for(int ms, bool (*f)(void *), void *ctx) {
    uint64_t end = mono_ns() + (uint64_t) ms * 1000000;
    while (mono_ns() < end) {
        if (f(ctx)) return true;
        sleep_ms(10);
    }
    return f(ctx);
}

// ---------------------------------------------------------------------------------------------
// Runner

extern const struct test_case tests_watch[], tests_cg[], tests_kh[], tests_misc[], tests_magisk[], tests_e2e[];

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    int jobs = 6;
    int argi = 1;
    if (argc > 2 && strcmp(argv[1], "-j") == 0) {
        jobs = atoi(argv[2]);
        argi = 3;
    }
    const struct test_case *groups[] = {tests_misc, tests_magisk, tests_watch, tests_cg, tests_kh, tests_e2e};
    const struct test_case *all[256];
    size_t n = 0;
    for (size_t g = 0; g < sizeof(groups) / sizeof(*groups); g++)
        for (const struct test_case *t = groups[g]; t->name; t++) {
            bool want = argi >= argc;
            for (int a = argi; a < argc; a++)
                if (strstr(t->name, argv[a])) want = true;
            if (want) all[n++] = t;
        }
    // The long idle case first, so it overlaps the rest.
    for (size_t i = 0; i < n; i++)
        if (strstr(all[i]->name, "idle_65s")) {
            const struct test_case *x = all[i];
            memmove(all + 1, all, i * sizeof(*all));
            all[0] = x;
        }
    pid_t pids[256];
    size_t next = 0, running = 0, passed = 0, failed = 0;
    const char *failures[256];
    uint64_t start = mono_ns();
    while (next < n || running > 0) {
        while (running < (size_t) jobs && next < n) {
            pid_t pid = fork();
            if (pid == 0) {
                alarm(150);
                all[next]->fn();
                fflush(NULL);
                exit(0);
            }
            pids[next++] = pid;
            running++;
        }
        int st;
        pid_t done = wait(&st);
        if (done < 0) break;
        for (size_t i = 0; i < next; i++)
            if (pids[i] == done) {
                running--;
                if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
                    passed++;
                    printf("test %s ... ok\n", all[i]->name);
                } else {
                    failures[failed++] = all[i]->name;
                    printf("test %s ... FAILED (%s %d)\n", all[i]->name,
                           WIFEXITED(st) ? "exit" : "signal",
                           WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
                }
                fflush(stdout);
            }
    }
    for (size_t i = 0; i < failed; i++) printf("failed: %s\n", failures[i]);
    printf("test result: %s. %zu passed; %zu failed; finished in %.2fs\n", failed ? "FAILED" : "ok",
           passed, failed, (double) (mono_ns() - start) / 1e9);
    return failed ? 1 : 0;
}
