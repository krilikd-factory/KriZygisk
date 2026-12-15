// Host test for loader/src/injector/quiesce.cpp: real threads, real signals.
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "quiesce.hpp"

static int g_fail = 0;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

static int64_t ms() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct Spinners {
    std::atomic<bool> stop{false};
    std::atomic<long> ticks{0};
    std::vector<std::thread> th;
    explicit Spinners(int n) {
        for (int i = 0; i < n; i++)
            th.emplace_back([this] {
                while (!stop.load(std::memory_order_relaxed)) ticks.fetch_add(1, std::memory_order_relaxed);
            });
    }
    ~Spinners() {
        stop = true;
        for (auto &t : th) t.join();
    }
};

// mprotect as SELinux refuses it without execmem/execmod: any request for PROT_EXEC fails
// with EACCES while g_deny_exec is set (run.sh links with -Wl,--wrap=mprotect).
static bool g_deny_exec = false;
static int g_mprotect_calls = 0;
extern "C" int __real_mprotect(void *addr, size_t len, int prot);
extern "C" int __wrap_mprotect(void *addr, size_t len, int prot) {
    g_mprotect_calls++;
    if (g_deny_exec && (prot & PROT_EXEC)) {
        errno = EACCES;
        return -1;
    }
    return __real_mprotect(addr, len, prot);
}

// A write to a page patch_code left read-only (a refused patch, or a writable page that lost
// PROT_WRITE) would fault: report it as a failed check instead of a bare crash.
static void on_fault(int) {
    static const char msg[] = "FAIL a write faulted: a page patch_code changed lost PROT_WRITE, or a refused patch wrote to it\n";
    if (write(1, msg, sizeof(msg) - 1) < 0) {}
    _exit(1);
}

// Two pages of "code" mapped read+execute, as a library's text is, filled with `fill`.
static uint8_t *code_pages(size_t pg, uint8_t fill) {
    void *m = mmap(nullptr, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return nullptr;
    memset(m, fill, 2 * pg);
    __real_mprotect(m, 2 * pg, PROT_READ | PROT_EXEC);
    return static_cast<uint8_t *>(m);
}

// Protection letters of the mapping that holds `a`, e.g. "r-xp".
static std::string perms_at(const void *a) {
    FILE *f = fopen("/proc/self/maps", "re");
    char line[512];
    std::string out;
    while (f && fgets(line, sizeof line, f)) {
        unsigned long lo, hi;
        char perms[8] = {};
        if (sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) == 3 &&
            reinterpret_cast<unsigned long>(a) >= lo && reinterpret_cast<unsigned long>(a) < hi) {
            out = perms;
            break;
        }
    }
    if (f) fclose(f);
    return out;
}

static bool all_bytes(const uint8_t *p, size_t n, uint8_t v) {
    for (size_t i = 0; i < n; i++)
        if (p[i] != v) return false;
    return true;
}

static void test_patch_code() {
    const size_t pg = sysconf(_SC_PAGESIZE);
    const uint8_t patch[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    struct sigaction sa = {}, old_segv = {}, old_bus = {};
    sa.sa_handler = on_fault;
    sigaction(SIGSEGV, &sa, &old_segv);
    sigaction(SIGBUS, &sa, &old_bus);
    {
        uint8_t *code = code_pages(pg, 0xCC);
        check(code != nullptr, "patch: code pages mapped");
        check(quiesce::patch_code(code + 32, patch, sizeof patch) == 0, "patch: written when allowed");
        check(memcmp(code + 32, patch, sizeof patch) == 0 && all_bytes(code, 32, 0xCC) &&
                  all_bytes(code + 48, 2 * pg - 48, 0xCC),
              "patch: exactly the patch bytes changed");
        check(perms_at(code) == "r-xp", "patch: page left read+execute, not writable");
        munmap(code, 2 * pg);
    }
    {
        uint8_t *code = code_pages(pg, 0xCC);  // the patch straddles the page boundary
        check(quiesce::patch_code(code + pg - 8, patch, sizeof patch) == 0, "patch: across two pages");
        check(memcmp(code + pg - 8, patch, sizeof patch) == 0, "patch: both halves written");
        check(perms_at(code) == "r-xp" && perms_at(code + pg) == "r-xp", "patch: both pages read+execute again");
        munmap(code, 2 * pg);
    }
    {
        // A 4 KiB-aligned module on a 16 KiB page kernel: one page holds its code and its
        // .data/.bss, mapped rwx by the linker. The page keeps its write permission after a
        // patch (it was reset to r-x, and the module's next store to its data faulted).
        uint8_t *m = code_pages(pg, 0xCC);
        __real_mprotect(m, pg, PROT_READ | PROT_WRITE | PROT_EXEC);
        check(perms_at(m) == "rwxp", "shared page: mapped rwx");
        check(quiesce::patch_code(m + 32, patch, sizeof patch) == 0, "shared page: patched");
        check(memcmp(m + 32, patch, sizeof patch) == 0, "shared page: patch bytes written");
        check(perms_at(m) == "rwxp", "shared page: still rwx after the patch");
        m[pg - 8] = 0x5A;  // the module's .bss: faults (on_fault) if the page lost PROT_WRITE
        check(m[pg - 8] == 0x5A, "shared page: the module's data is still writable");
        check(perms_at(m + pg) == "r-xp", "shared page: the r-x page next to it untouched");
        // A patch over the boundary of the rwx page and an r-x page: each gets its own back.
        check(quiesce::patch_code(m + pg - 8, patch, sizeof patch) == 0, "shared page: patch across rwx and r-x");
        check(perms_at(m) == "rwxp" && perms_at(m + pg) == "r-xp", "shared page: rwx and r-x each restored");
        munmap(m, 2 * pg);
    }
    {
        // What DobbyHook does on Android: it makes the target's page r-x itself before the
        // patch, outside patch_code. The ScopedTarget around it gives a writable page its
        // r/w/x back when it ends (on API 37.2 the module's next store faulted without this).
        uint8_t *m = code_pages(pg, 0xCC);
        __real_mprotect(m, pg, PROT_READ | PROT_WRITE | PROT_EXEC);
        {
            quiesce::ScopedTarget scope(m + 32);
            __real_mprotect(m, pg, PROT_READ | PROT_EXEC);  // DobbyHook's SetPermission
            check(quiesce::patch_code(m + 32, patch, sizeof patch) == 0 && !scope.refused(),
                  "Dobby order: target patched after its page was made r-x");
        }
        check(memcmp(m + 32, patch, sizeof patch) == 0, "Dobby order: patch bytes written");
        check(perms_at(m) == "rwxp", "Dobby order: the shared page is rwx again after the scope");
        m[pg - 8] = 0x5B;  // the module's .bss
        check(m[pg - 8] == 0x5B, "Dobby order: the module's data is still writable");
        uint8_t *code = code_pages(pg, 0xCC);  // an ordinary r-x target stays r-x
        {
            quiesce::ScopedTarget scope(code + 32);
            check(quiesce::patch_code(code + 32, patch, sizeof patch) == 0, "Dobby order: r-x target patched");
        }
        check(perms_at(code) == "r-xp", "Dobby order: an r-x target is not made writable");
        munmap(code, 2 * pg);
        munmap(m, 2 * pg);
    }
    {
        uint8_t *code = code_pages(pg, 0xCC);
        g_deny_exec = true;
        const int rc = quiesce::patch_code(code + 32, patch, sizeof patch);
        g_deny_exec = false;
        check(rc == 1, "refused mprotect: patch reports the error");
        check(all_bytes(code, 2 * pg, 0xCC), "refused mprotect: original bytes intact");
        check(perms_at(code) == "r-xp", "refused mprotect: page protection unchanged");
        check(quiesce::patch_code(code + 32, patch, sizeof patch) == 0,
              "outside a scope a refusal does not stop the next patch");
        munmap(code, 2 * pg);
    }
    {
        // Dobby's order for one hook: its trampoline memory first, the hooked function last,
        // and it reports success whatever the patches returned.
        uint8_t *tramp = code_pages(pg, 0x90);
        uint8_t *func = code_pages(pg, 0xCC);
        {
            quiesce::ScopedTarget scope(func + 64);
            check(!scope.refused(), "scope: nothing refused at the start");
            g_deny_exec = true;
            check(quiesce::patch_code(tramp, patch, sizeof patch) == 1, "scope: trampoline write refused");
            g_deny_exec = false;  // even if the function's own pages could be changed now
            const int calls = g_mprotect_calls;
            check(quiesce::patch_code(func + 64, patch, sizeof patch) == 1,
                  "scope: the function is not patched after a refusal");
            check(g_mprotect_calls == calls, "scope: no protection change was even tried");
            check(scope.refused(), "scope: the hook is reported failed");
        }
        check(all_bytes(func, 2 * pg, 0xCC) && all_bytes(tramp, 2 * pg, 0x90),
              "scope: function and trampoline bytes intact");
        {
            quiesce::ScopedTarget scope(func + 64);
            check(!scope.refused(), "a new scope starts clean");
            check(quiesce::patch_code(func + 64, patch, sizeof patch) == 0 && !scope.refused() &&
                      memcmp(func + 64, patch, sizeof patch) == 0,
                  "a new scope patches the function");
        }
        munmap(tramp, 2 * pg);
        munmap(func, 2 * pg);
    }
    {
        // The hooked function is patched with the other threads held, then they run on.
        Spinners s(3);
        usleep(20000);
        uint8_t *func = code_pages(pg, 0xCC);
        {
            quiesce::ScopedTarget scope(func);
            check(quiesce::patch_code(func, patch, sizeof patch) == 0 && !scope.refused(),
                  "patch of the target with three threads running");
            g_deny_exec = true;
            check(quiesce::patch_code(func, patch, sizeof patch) == 1 && scope.refused(),
                  "refused patch of the target with three threads running");
            g_deny_exec = false;
        }
        long a = s.ticks.load();
        usleep(20000);
        check(s.ticks.load() > a, "threads run again after both patches");
        munmap(func, 2 * pg);
    }
    sigaction(SIGSEGV, &old_segv, nullptr);
    sigaction(SIGBUS, &old_bus, nullptr);
}

int main() {
    {
        quiesce::Freeze f(0x1000, 0x2000);
        check(f.held() && f.threads() == 0, "single thread: nothing to hold");
    }
    {
        Spinners s(4);
        usleep(20000);
        quiesce::Freeze f(0x1000, 0x2000);  // no code lives there
        check(f.held() && f.threads() == 4, "four threads held outside the range");
        long a = s.ticks.load();
        usleep(30000);
        long b = s.ticks.load();
        check(a == b, "held threads do not run");
        f.~Freeze();
        new (&f) quiesce::Freeze(0, 0);  // re-construct trivially so the scope exit is balanced
        usleep(20000);
        check(s.ticks.load() > b, "threads run again after release");
    }
    {
        Spinners s(3);
        usleep(20000);
        int64_t t0 = ms();
        quiesce::Freeze f(0, UINTPTR_MAX);  // every PC is "inside"
        check(!f.held() && f.attempts() == quiesce::kAttempts, "a thread inside the range: not held, all attempts used");
        check(ms() - t0 < 500, "giving up is quick");
        long a = s.ticks.load();
        usleep(20000);
        check(s.ticks.load() > a, "threads keep running after giving up");
    }
    {
        std::atomic<bool> unblock{false}, done{false};
        std::thread blocker([&] {
            sigset_t all;
            sigfillset(&all);
            pthread_sigmask(SIG_BLOCK, &all, nullptr);
            while (!unblock) usleep(1000);
            pthread_sigmask(SIG_UNBLOCK, &all, nullptr);  // the pending signal arrives now
            done = true;
        });
        usleep(20000);
        int64_t t0 = ms();
        {
            quiesce::Freeze f(0x1000, 0x2000);
            check(!f.held(), "a thread blocking the signal: not held");
        }
        check(ms() - t0 < 300, "no long wait for a blocked thread");
        unblock = true;
        blocker.join();
        check(done.load(), "late signal handled, process still alive");
    }
    {
        Spinners s(2);
        usleep(20000);
        alignas(quiesce::Freeze) unsigned char buf[sizeof(quiesce::Freeze)];
        auto *f = new (buf) quiesce::Freeze(0x1000, 0x2000);
        check(f->held(), "held for the self-release test");
        long a = s.ticks.load();
        usleep((quiesce::kMaxHoldMs + 300) * 1000);
        check(s.ticks.load() > a, "held threads free themselves after kMaxHoldMs");
        f->~Freeze();
    }
    {
        Spinners s(2);
        std::atomic<int> held{0};
        std::thread a([&] { quiesce::Freeze f(0x1000, 0x2000); if (f.held()) held++; usleep(5000); });
        std::thread b([&] { quiesce::Freeze f(0x1000, 0x2000); if (f.held()) held++; usleep(5000); });
        a.join();
        b.join();
        check(held.load() == 2, "two freezers in turn, no deadlock");
    }
    {
        int x = 0;
        check(!quiesce::is_target(&x), "no target set");
        {
            quiesce::ScopedTarget t(&x);
            check(quiesce::is_target(&x), "target matches");
            check(quiesce::is_target(reinterpret_cast<char *>(&x) + 63), "inside the 64-byte window");
            check(!quiesce::is_target(reinterpret_cast<char *>(&x) + 64), "past the window");
        }
        check(!quiesce::is_target(&x), "target cleared at scope exit");
        quiesce::ScopedTarget thumb(reinterpret_cast<char *>(0x4001));
        check(quiesce::is_target(reinterpret_cast<void *>(0x4000)), "Thumb bit ignored");
        bool other = true;
        std::thread([&] { other = quiesce::is_target(reinterpret_cast<void *>(0x4000)); }).join();
        check(!other, "target is per thread");
    }
    test_patch_code();
    printf("quiesce: %s (%d failure(s))\n", g_fail ? "FAILURES" : "all passed", g_fail);
    return g_fail ? 1 : 0;
}
