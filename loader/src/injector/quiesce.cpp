#include "quiesce.hpp"

#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "logging.hpp"

namespace quiesce {
namespace {

constexpr int kMaxThreads = 256;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
int g_sig = 0;                  // chosen once, handler kept installed
int g_active = 0;               // a freeze is collecting answers
int g_gen = 0;                  // bumped to release held threads (futex word)
int g_arrived = 0;
int g_departed = 0;
uintptr_t g_pcs[kMaxThreads];
// The ScopedTarget in force and the thread it belongs to. One at a time: every
// DobbyHook/DobbyDestroy runs under zn_hook's g_inline_mutex. Not thread_local: below API 29 that
// is emulated (emutls), whose pthread key keeps a destructor inside libzygisk after libzygisk has
// unmapped itself, so a thread that used it would jump there when it ends.
void *g_target = nullptr;
pthread_t g_owner;
#ifndef __riscv
bool g_refused = false;  // a patch of the current ScopedTarget was refused
#endif

// The calling thread's target, null in every other thread.
void *own_target() {
    void *t = __atomic_load_n(&g_target, __ATOMIC_ACQUIRE);
    return t != nullptr && pthread_equal(g_owner, pthread_self()) ? t : nullptr;
}

int64_t now_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void sleep_us(long us) {
    struct timespec ts = {0, us * 1000};
    nanosleep(&ts, nullptr);
}

uintptr_t context_pc(void *ucv) {
    auto *uc = static_cast<ucontext_t *>(ucv);
#if defined(__aarch64__)
    return static_cast<uintptr_t>(uc->uc_mcontext.pc);
#elif defined(__arm__)
    return static_cast<uintptr_t>(uc->uc_mcontext.arm_pc);
#elif defined(__x86_64__)
    return static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__i386__)
    return static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EIP]);
#elif defined(__riscv)
    return static_cast<uintptr_t>(uc->uc_mcontext.__gregs[0]);
#else
    (void) uc;
    return 0;
#endif
}

// Async-signal-safe: atomics, clock_gettime and futex only.
void on_signal(int, siginfo_t *, void *uc) {
    int saved = errno;
    if (__atomic_load_n(&g_active, __ATOMIC_ACQUIRE) == 0) {
        errno = saved;  // late signal from an abandoned freeze: nothing to do
        return;
    }
    const int gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    const int idx = __atomic_fetch_add(&g_arrived, 1, __ATOMIC_ACQ_REL);
    if (idx < kMaxThreads) __atomic_store_n(&g_pcs[idx], context_pc(uc), __ATOMIC_RELEASE);
    const int64_t until = now_ms() + kMaxHoldMs;
    while (__atomic_load_n(&g_gen, __ATOMIC_ACQUIRE) == gen) {
        int64_t left = until - now_ms();
        if (left <= 0) break;  // never hold a thread for long, whatever the freezer does
        struct timespec ts = {0, static_cast<long>(left > 10 ? 10 : left) * 1000000L};
        syscall(SYS_futex, &g_gen, FUTEX_WAIT_PRIVATE, gen, &ts, nullptr, 0);
    }
    __atomic_fetch_add(&g_departed, 1, __ATOMIC_ACQ_REL);
    errno = saved;
}

// Picks a real-time signal nobody handles and installs the handler for good.
bool ensure_handler() {
    if (g_sig != 0) return true;
    for (int sig = SIGRTMAX; sig >= SIGRTMAX - 7 && sig > SIGRTMIN; sig--) {
        struct sigaction old = {};
        if (sigaction(sig, nullptr, &old) != 0) continue;
        if ((old.sa_flags & SA_SIGINFO) || old.sa_handler != SIG_DFL) continue;
        struct sigaction sa = {};
        sa.sa_sigaction = on_signal;
        sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
        sigfillset(&sa.sa_mask);
        if (sigaction(sig, &sa, nullptr) == 0) {
            g_sig = sig;
            return true;
        }
    }
    return false;
}

struct linux_dirent64_hdr {
    uint64_t d_ino;
    int64_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[];
};

// Other threads of this process; false if there are too many to track. Uses getdents64 on
// a stack buffer: no allocation, so it is safe while other threads are held (one of them
// may hold the allocator lock).
bool list_threads(pid_t self, pid_t *out, int *count) {
    *count = 0;
    int fd = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    alignas(8) char buf[4096];
    bool ok = true;
    for (;;) {
        long n = syscall(SYS_getdents64, fd, buf, sizeof(buf));
        if (n <= 0) {
            ok = ok && n == 0;
            break;
        }
        for (long off = 0; off < n;) {
            auto *e = reinterpret_cast<linux_dirent64_hdr *>(buf + off);
            off += e->d_reclen;
            pid_t tid = 0;
            const char *p = e->d_name;
            if (*p < '0' || *p > '9') continue;
            for (; *p >= '0' && *p <= '9'; p++) tid = tid * 10 + (*p - '0');
            if (tid == self || tid <= 0) continue;
            if (*count >= kMaxThreads) {
                ok = false;
                break;
            }
            out[(*count)++] = tid;
        }
        if (!ok) break;
    }
    close(fd);
    return ok;
}

void release_and_wait() {
    __atomic_fetch_add(&g_gen, 1, __ATOMIC_ACQ_REL);
    syscall(SYS_futex, &g_gen, FUTEX_WAKE_PRIVATE, INT32_MAX, nullptr, nullptr, 0);
    const int64_t until = now_ms() + 100;
    while (__atomic_load_n(&g_departed, __ATOMIC_ACQUIRE) <
               __atomic_load_n(&g_arrived, __ATOMIC_ACQUIRE) &&
           now_ms() < until) {
        sleep_us(50);
    }
}

}  // namespace

Freeze::Freeze(uintptr_t lo, uintptr_t hi) {
    pthread_mutex_lock(&g_lock);
    locked_ = true;
    const pid_t self = static_cast<pid_t>(syscall(SYS_gettid));
    static pid_t tids[kMaxThreads];
    int n = 0;
    if (!list_threads(self, tids, &n)) {
        LOGW("quiesce: too many threads, patching without it");
        return;
    }
    if (n == 0) {
        held_ = true;  // nothing else can run here
        return;
    }
    if (!ensure_handler()) {
        LOGW("quiesce: no free real-time signal, patching without it");
        return;
    }
    const pid_t pid = getpid();
    for (int attempt = 0; attempt < kAttempts; attempt++) {
        attempts_ = attempt + 1;
        __atomic_store_n(&g_arrived, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_departed, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_active, 1, __ATOMIC_RELEASE);
        int sent = 0;
        for (int i = 0; i < n; i++) {
            if (syscall(SYS_tgkill, pid, tids[i], g_sig) == 0) sent++;
        }
        const int64_t until = now_ms() + kAnswerTimeoutMs;
        while (__atomic_load_n(&g_arrived, __ATOMIC_ACQUIRE) < sent && now_ms() < until) {
            sleep_us(50);
        }
        int arrived = __atomic_load_n(&g_arrived, __ATOMIC_ACQUIRE);
        if (arrived < sent) {
            // Threads that exited after being listed never answer: count the live ones.
            static pid_t live[kMaxThreads];
            int alive = 0;
            if (list_threads(self, live, &alive) && alive <= arrived) sent = arrived;
        }
        if (arrived < sent) {
            // A thread blocks the signal or died meanwhile: give up, patch as before.
            __atomic_store_n(&g_active, 0, __ATOMIC_RELEASE);
            release_and_wait();
            LOGW("quiesce: %d of %d threads answered, patching without it", arrived, sent);
            return;
        }
        bool inside = false;
        for (int i = 0; i < arrived && i < kMaxThreads; i++) {
            uintptr_t pc = __atomic_load_n(&g_pcs[i], __ATOMIC_ACQUIRE);
            if (pc >= lo && pc < hi) inside = true;
        }
        if (!inside) {
            threads_ = arrived;
            held_ = true;
            return;  // held until the destructor
        }
        __atomic_store_n(&g_active, 0, __ATOMIC_RELEASE);
        release_and_wait();
        sleep_us(1000);  // let the thread leave the range
    }
    LOGW("quiesce: a thread stayed inside the patch range, patching without it");
}

Freeze::~Freeze() {
    if (held_ && threads_ > 0) {
        __atomic_store_n(&g_active, 0, __ATOMIC_RELEASE);
        release_and_wait();
    }
    if (locked_) pthread_mutex_unlock(&g_lock);
}

#ifndef __riscv
namespace {
uintptr_t page_size() {
    const long raw_pg = sysconf(_SC_PAGESIZE);
    return raw_pg > 0 ? static_cast<uintptr_t>(raw_pg) : 4096;
}

// The r/w/x of the first and the last page of [first, first + span) as they are now, from
// /proc/self/maps read with plain syscalls into a stack buffer (the other threads may be held
// inside malloc). r-x when maps cannot be read or the range spans more than two pages.
// PROT_BTI does not show in maps and is never given back: a patched page is no longer
// BTI-guarded, as before (Dobby's trampolines have no landing pads).
__attribute__((noinline)) void page_prots(uintptr_t first, size_t span, int prot[2]) {
    const uintptr_t pg = page_size();
    prot[0] = prot[1] = PROT_READ | PROT_EXEC;
    const int fd = span <= 2 * pg ? open("/proc/self/maps", O_RDONLY | O_CLOEXEC) : -1;
    char buf[4096];  // few reads while the other threads are held
    ssize_t got;
    int field = 0, p = 0;
    uintptr_t v[2] = {0, 0};
    while (fd >= 0 && (got = read(fd, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < got; i++) {
            const char c = buf[i];
            if (c == '\n') {
                field = p = 0;
                v[0] = v[1] = 0;
            } else if (field < 2) {  // "start-end "
                if (c == '-' || c == ' ') field++;
                else v[field] = v[field] * 16 + static_cast<uintptr_t>(c <= '9' ? c - '0' : c - 'a' + 10);
            } else if (field < 5) {  // "rwx": PROT_READ 1, PROT_WRITE 2, PROT_EXEC 4
                if (c != '-') p |= 1 << (field - 2);
                if (++field == 5) {
                    for (int k = 0; k < 2; k++) {
                        const uintptr_t page = first + k * (span - pg);
                        if (v[0] <= page && page < v[1]) prot[k] = p;
                    }
                }
            }
        }
    }
    if (fd >= 0) close(fd);
}

}  // namespace
#endif

ScopedTarget::ScopedTarget(void *target) {
    g_owner = pthread_self();
    __atomic_store_n(&g_target, target, __ATOMIC_RELEASE);
#ifndef __riscv
    g_refused = false;
    // Before DobbyHook makes the page r-x (Thumb targets carry bit 0).
    const uintptr_t pg = page_size();
    page_ = (reinterpret_cast<uintptr_t>(target) & ~static_cast<uintptr_t>(1)) & ~(pg - 1);
    int prot[2];
    page_prots(page_, pg, prot);
    prot_ = prot[0];
#endif
}
ScopedTarget::~ScopedTarget() {
    __atomic_store_n(&g_target, nullptr, __ATOMIC_RELEASE);
#ifndef __riscv
    if (prot_ & PROT_WRITE) mprotect(reinterpret_cast<void *>(page_), page_size(), prot_);
#endif
}
#ifndef __riscv
bool ScopedTarget::refused() const { return g_refused; }
#endif

bool is_target(void *address) {
    void *const target = own_target();
    if (target == nullptr || address == nullptr) return false;
    auto a = reinterpret_cast<uintptr_t>(address);
    // Thumb targets carry bit 0; the patch starts at the even address.
    auto t = reinterpret_cast<uintptr_t>(target) & ~static_cast<uintptr_t>(1);
    return a >= t && a < t + 64;
}

#ifndef __riscv
namespace {
// 0 when the bytes are written, else the errno of the refused protection change. Each page gets
// back the r/w/x it had (page_prots): resetting it to r-x left a 4 KiB-aligned ZN module's
// .data/.bss read-only on a 16 KiB page kernel, where they share a page with its code.
__attribute__((noinline)) int write_code(void *address, const uint8_t *buffer, uint32_t size) {
    const uintptr_t pg = page_size();
    const auto lo = reinterpret_cast<uintptr_t>(address);
    const uintptr_t first = lo & ~(pg - 1);
    const size_t span = ((lo + size + pg - 1) & ~(pg - 1)) - first;
    int prot[2];
    page_prots(first, span, prot);
    if (mprotect(reinterpret_cast<void *>(first), span, PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return errno ? errno : EACCES;
    memcpy(address, buffer, size);
    mprotect(reinterpret_cast<void *>(first), pg, prot[0]);
    if (span > pg) mprotect(reinterpret_cast<void *>(first + pg), span - pg, prot[1]);
    __builtin___clear_cache(reinterpret_cast<char *>(lo), reinterpret_cast<char *>(lo + size));
    return 0;
}
}  // namespace

int patch_code(void *address, const uint8_t *buffer, uint32_t size) {
    if (own_target() != nullptr && g_refused) return 1;
    int err;
    if (is_target(address)) {
        // The hooked function itself: written while the other threads are held outside it.
        const auto lo = reinterpret_cast<uintptr_t>(address);
        Freeze freeze(lo, lo + size);
        err = write_code(address, buffer, size);
    } else {
        err = write_code(address, buffer, size);  // fresh trampoline memory, no callers yet
    }
    if (err == 0) return 0;
    if (own_target() != nullptr) g_refused = true;
    LOGD("quiesce: code patch at %p refused: %s", address, strerror(err));
    return 1;
}
#endif  // !__riscv

}  // namespace quiesce

// Dobby's write to code, both its own trampolines and the hooked function. Linked with
// -Wl,--wrap=DobbyCodePatch (zygisk target, Dobby ABIs only), so Dobby's own unchecked
// version is not linked at all.
#if !defined(__riscv) && !defined(QUIESCE_NO_DOBBY_WRAP)
extern "C" int __wrap_DobbyCodePatch(void *address, uint8_t *buffer, uint32_t buffer_size) {
    return quiesce::patch_code(address, buffer, buffer_size);
}
#endif
