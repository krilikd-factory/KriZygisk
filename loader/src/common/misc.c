#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>

#include "logging.hpp"
#include "zkd_misc.h"

#ifndef LOG_DISABLED
// PLOGE (logging.hpp). errno is read first and left as the caller had it; the message is
// formatted into a buffer of __android_log_print's own size (1024), so the line is the same.
void kz_ploge(const char *fmt, ...) {
    int e = errno;
    if (KZ_LOG_OPEN()) {
        char msg[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "%s failed with %d: %s", msg, e, strerror(e));
    }
    errno = e;
}
#endif

// 0 = not decided yet, 1 = keeps, 2 = clears. The answer never changes, so a race between two
// first callers only repeats the same uname().
static _Atomic int g_keeps_ptrace_message = 0;

bool kernel_keeps_ptrace_message(void) {
    int cached = atomic_load_explicit(&g_keeps_ptrace_message, memory_order_relaxed);
    if (cached != 0) return cached == 1;

    bool keeps = false;
    struct utsname uts;
    memset(&uts, 0, sizeof(uts));
    if (uname(&uts) == -1) {
        PLOGE("uname");
    } else {
        int major = 0, minor = 0;
        if (sscanf(uts.release, "%d.%d", &major, &minor) != 2) {
            LOGW("cannot read a version out of kernel release %s", uts.release);
        } else {
            keeps = major < 5 || (major == 5 && minor < 3);
            LOGV("kernel %s %s the ptrace event message", uts.release, keeps ? "keeps" : "clears");
        }
    }
    atomic_store_explicit(&g_keeps_ptrace_message, keeps ? 1 : 2, memory_order_relaxed);
    return keeps;
}

// libc++abi's demangler is large and never needed here: anything that would pull it in gets
// "invalid mangled name" instead.
char *__cxa_demangle(const char *mangled, char *buf, size_t *n, int *status) {
    (void) mangled;
    (void) buf;
    (void) n;
    if (status != NULL) *status = -2;
    return NULL;
}
