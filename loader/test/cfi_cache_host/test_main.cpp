// The CFI part of clean.cpp (cut out by run.sh into cfi_part.inc) against a maps file that names
// a real mapping "[anon:cfi shadow]": the kernel here may not name anonymous memory itself.
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "cfi.hpp"
#include "line_reader.hpp"
#include "logging.hpp"

extern "C" int __android_log_print(int, const char *, const char *, ...) { return 0; }
extern "C" void kz_ploge(const char *, ...) {}

struct SavedCfiShadow {
    uintptr_t dst_addr = 0;
    std::vector<uint8_t> shadow_data;
};

#include "cfi_part.inc"

// Every open of /proc/self/maps goes to the test's file and is counted.
static const char *g_maps;
static int g_scans;
extern "C" int __real_open(const char *, int, ...);
extern "C" int __wrap_open(const char *path, int flags, ...) {
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    if (strcmp(path, "/proc/self/maps") == 0) {
        g_scans++;
        path = g_maps;
    }
    return __real_open(path, flags, mode);
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static long thread_syscr() {
    char b[512];
    int fd = __real_open("/proc/thread-self/io", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof(b) - 1) : -1;
    if (fd >= 0) close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    const char *p = strstr(b, "syscr: ");
    return p ? atol(p + 7) : -1;
}

static void write_maps(uintptr_t start, uintptr_t end, bool with_shadow) {
    FILE *f = fopen(g_maps, "w");
    fprintf(f, "10000000-10001000 r-xp 00000000 00:00 0 /system/lib64/libc.so\n");
    if (with_shadow) fprintf(f, "%lx-%lx r--p 00000000 00:00 0 [anon:cfi shadow]\n", start, end);
    fclose(f);
}

// A module at 256 MiB has its slots 2 KiB into the shadow; four pages hold them.
constexpr uintptr_t kBase = 0x10000000;
constexpr size_t kShadow = 4 * 4096;

// In a forked child, as in an app: registers a module and reports the maps scans and counted reads.
static void child_registers(uintptr_t base, int want_scans, bool want_slots) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        g_scans = 0;
        long a = thread_syscr(), b = thread_syscr();
        uint64_t slots = register_cfi_unchecked(base, 0x1000);
        long reads = (thread_syscr() - b) - (b - a);
        if (g_scans != want_scans || (slots != 0) != want_slots || (want_scans == 0 && reads != 0)) {
            printf("child: scans %d, slots %llx, reads %ld\n", g_scans, (unsigned long long) slots, reads);
            fflush(stdout);
            _exit(1);
        }
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    g_maps = argv[2];
    auto *shadow = static_cast<uint8_t *>(
        mmap(nullptr, kShadow, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(shadow != MAP_FAILED);
    const uintptr_t s = reinterpret_cast<uintptr_t>(shadow);

    if (strcmp(argv[1], "primed") == 0) {
        write_maps(s, s + kShadow, true);
        prime_cfi_shadow();
        CHECK(g_scans == 1);
        prime_cfi_shadow();
        CHECK(g_scans == 1);  // once only
        child_registers(kBase, 0, true);
        // Beyond the remembered shadow: scans again, then gives up as before.
        child_registers(kBase + (kShadow << 17), 1, false);
    } else {
        // No shadow yet when the Zygote forks: the child finds it itself, as before.
        write_maps(s, s + kShadow, false);
        prime_cfi_shadow();
        CHECK(g_scans == 1);
        write_maps(s, s + kShadow, true);
        child_registers(kBase, 1, true);
    }
    if (fails) return 1;
    printf("cfi_cache_host %s: ok\n", argv[1]);
}
