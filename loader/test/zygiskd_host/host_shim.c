// Bionic pieces for the host build of the whole daemon (e2e cases): logcat goes to $ZD_LOG,
// system properties come from the environment, android_dlopen_ext is a plain dlopen.
// syscall() is wrapped (-Wl,--wrap=syscall): ZD_HOST_NO_MEMFD=1 plays a kernel before 3.17.
#include <android/dlext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "zd.h"

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    const char *path = getenv("ZD_LOG");
    if (path == NULL) return 0;
    char msg[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    static const char lv[] = "??VDIWEF";
    char line[4200];
    int n = snprintf(line, sizeof(line), "%c %s: %s\n", lv[prio & 7], tag, msg);
    int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        (void) !write(fd, line, (size_t) (n < (int) sizeof(line) ? n : (int) sizeof(line) - 1));
        close(fd);
    }
    return 0;
}

int __system_property_get(const char *name, char *value) {
    const char *v = "";
    if (strcmp(name, "ro.product.cpu.abi") == 0) v = getenv("ZD_PROP_ABI") ? getenv("ZD_PROP_ABI") : "x86_64";
    else if (strcmp(name, "ro.build.version.sdk") == 0) v = "35";
    snprintf(value, 92, "%s", v);
    return (int) strlen(value);
}

void *android_dlopen_ext(const char *filename, int flags, const android_dlextinfo *extinfo) {
    (void) extinfo;
    return dlopen(filename, flags);
}

long __real_syscall(long n, ...);
long __wrap_syscall(long n, ...) {
    va_list ap;
    va_start(ap, n);
    long a[6];
    for (int i = 0; i < 6; i++) a[i] = va_arg(ap, long);
    va_end(ap);
    if (n == __NR_memfd_create && getenv("ZD_HOST_NO_MEMFD")) {
        errno = ENOSYS;
        return -1;
    }
    return __real_syscall(n, a[0], a[1], a[2], a[3], a[4], a[5]);
}
