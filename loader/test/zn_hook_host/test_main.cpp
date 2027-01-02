// Host tests for loader/src/injector/zn_hook.cpp (ZN pltHook chain manager).
//
// The real zn_hook.cpp, the real pinned LSPlt and the real pinned YukiPLT are
// linked into this executable; only Android-only headers are shimmed (see
// shim/). ByteHook is NOT exercised here: the bytehook_* cases run a stand-in that keeps
// only the contract zn_hook relies on. Dobby is a byte-level stand-in too (it patches
// through the real quiesce::patch_code but generates no code). Every test runs in its own
// forked child so a crash is reported instead of ending the run and global hook
// state never leaks between tests.
//
//   zn_hook_host_test <fixture-dir> [test-name-substring]

#include <dlfcn.h>
#include <execinfo.h>
#include <ucontext.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include <bytehook.h>

#include "config_prop.hpp"
#include "linker.hpp"
#include "maps_trim.hpp"
#include "zn_hook.hpp"

using zn::hook::PltEngine;
using Fn = int (*)(int);

// ---------------------------------------------------------------------------
// Link-time fault injection and counters (-Wl,--wrap=...). Only calls made from
// objects linked into this executable (zn_hook, LSPlt, YukiPLT, tests) go
// through these wrappers.
// ---------------------------------------------------------------------------

static std::atomic<bool> g_fail_exec_mprotect{false};
static std::atomic<bool> g_fail_write_mprotect{false};
static std::atomic<bool> g_fail_memfd{false};
static std::atomic<long> g_mprotect_calls{0};
static std::atomic<long> g_maps_opens{0};
static std::function<void()> g_unlock_probe;
static thread_local bool g_in_probe = false;

extern "C" {
int __real_mprotect(void* addr, size_t len, int prot);
int __wrap_mprotect(void* addr, size_t len, int prot) {
    g_mprotect_calls.fetch_add(1, std::memory_order_relaxed);
    if ((g_fail_exec_mprotect.load() && (prot & PROT_EXEC)) ||
        (g_fail_write_mprotect.load() && (prot & PROT_WRITE))) {
        errno = EACCES;
        return -1;
    }
    return __real_mprotect(addr, len, prot);
}

long __real_syscall(long n, ...);
long __wrap_syscall(long n, ...) {
    va_list ap;
    va_start(ap, n);
    long a[6];
    for (auto& v : a) v = va_arg(ap, long);
    va_end(ap);
    if (n == __NR_memfd_create && g_fail_memfd.load()) {
        errno = EPERM;
        return -1;
    }
    return __real_syscall(n, a[0], a[1], a[2], a[3], a[4], a[5]);
}

static void count_maps(const char* path) {
    if (path != nullptr && strstr(path, "/maps") != nullptr) g_maps_opens.fetch_add(1);
}
// config.prop as the code under test sees it: absent, or this text.
static const char* g_config_text = nullptr;
FILE* __real_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode) {
    count_maps(path);
    return __real_fopen(path, mode);
}
int __real_open(const char* path, int flags, ...);
int __wrap_open(const char* path, int flags, ...) {
    count_maps(path);
    if (path != nullptr && strcmp(path, config_prop::kPath) == 0) {
        if (g_config_text == nullptr) {
            errno = ENOENT;
            return -1;
        }
        const int fd = memfd_create("config", MFD_CLOEXEC);
        const ssize_t len = static_cast<ssize_t>(strlen(g_config_text));
        if (fd < 0 || write(fd, g_config_text, len) != len || lseek(fd, 0, SEEK_SET) != 0) abort();
        return fd;
    }
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return __real_open(path, flags, mode);
}
int __real_openat(int dirfd, const char* path, int flags, ...);
int __wrap_openat(int dirfd, const char* path, int flags, ...) {
    count_maps(path);
    va_list ap;
    va_start(ap, flags);
    mode_t mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return __real_openat(dirfd, path, flags, mode);
}

// Runs the armed probe right after any mutex unlock issued by the linked code.
// LSPlt releases its state lock as the last step of CommitHook(), i.e. after the
// GOT write and before control returns to zn_hook: this exposes, on one thread
// and deterministically, what a concurrent caller would see in that window.
int __real_pthread_mutex_unlock(pthread_mutex_t* m);
int __wrap_pthread_mutex_unlock(pthread_mutex_t* m) {
    int r = __real_pthread_mutex_unlock(m);
    if (g_unlock_probe && !g_in_probe) {
        g_in_probe = true;
        g_unlock_probe();
        g_in_probe = false;
    }
    return r;
}
}

// ---------------------------------------------------------------------------
// Test plumbing
// ---------------------------------------------------------------------------

static std::string g_fx;
static int g_failures = 0;
#define CHECK(c)                                                                      \
    do {                                                                              \
        if (!(c)) {                                                                   \
            fprintf(stderr, "    CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)
#define NOTE(...) fprintf(stderr, "    " __VA_ARGS__)

static std::string fx(const char* name) { return g_fx + "/" + name; }

struct Lib {
    void* handle = nullptr;
    uintptr_t base = 0;
    Fn call = nullptr;
    Fn other = nullptr;
};

static Lib openLib(const std::string& path) {
    Lib l;
    l.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!l.handle) {
        NOTE("dlopen %s: %s\n", path.c_str(), dlerror());
        return l;
    }
    l.call = reinterpret_cast<Fn>(dlsym(l.handle, "fx_user_call"));
    l.other = reinterpret_cast<Fn>(dlsym(l.handle, "fx_user_other"));
    Dl_info info{};
    if (l.call && dladdr(reinterpret_cast<void*>(l.call), &info))
        l.base = reinterpret_cast<uintptr_t>(info.dli_fbase);
    return l;
}

// Independent slot discovery (does not use LSPlt or YukiPLT): JUMP_SLOT and
// GLOB_DAT records in DT_JMPREL / DT_RELA that name `sym`.
static std::vector<uintptr_t*> slotsFromDynamic(uintptr_t bias, const ElfW(Dyn) * dyn,
                                                const char* sym) {
    auto fix = [bias](uintptr_t v) { return v < bias ? v + bias : v; };
    const char* strtab = nullptr;
    const ElfW(Sym)* symtab = nullptr;
    uintptr_t jmprel = 0, rela = 0;
    size_t jmprelsz = 0, relasz = 0;
    for (auto* d = dyn; d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
        case DT_STRTAB: strtab = reinterpret_cast<const char*>(fix(d->d_un.d_ptr)); break;
        case DT_SYMTAB: symtab = reinterpret_cast<const ElfW(Sym)*>(fix(d->d_un.d_ptr)); break;
        case DT_JMPREL: jmprel = fix(d->d_un.d_ptr); break;
        case DT_PLTRELSZ: jmprelsz = d->d_un.d_val; break;
        case DT_RELA: rela = fix(d->d_un.d_ptr); break;
        case DT_RELASZ: relasz = d->d_un.d_val; break;
        default: break;
        }
    }
    std::vector<uintptr_t*> out;
    auto scan = [&](uintptr_t tab, size_t sz) {
        if (!tab || !strtab || !symtab) return;
        auto* r = reinterpret_cast<const ElfW(Rela)*>(tab);
        for (size_t i = 0; i < sz / sizeof(ElfW(Rela)); ++i) {
            const auto type = ELF64_R_TYPE(r[i].r_info);
            if (type != R_X86_64_JUMP_SLOT && type != R_X86_64_GLOB_DAT) continue;
            const auto s = ELF64_R_SYM(r[i].r_info);
            if (strcmp(strtab + symtab[s].st_name, sym) == 0)
                out.push_back(reinterpret_cast<uintptr_t*>(bias + r[i].r_offset));
        }
    };
    scan(jmprel, jmprelsz);
    scan(rela, relasz);
    return out;
}

static std::vector<uintptr_t*> slotsOf(const Lib& l, const char* sym) {
    struct Ctx {
        uintptr_t base;
        const char* sym;
        std::vector<uintptr_t*> out;
    } ctx{l.base, sym, {}};
    dl_iterate_phdr(
        [](dl_phdr_info* info, size_t, void* p) -> int {
            auto* c = static_cast<Ctx*>(p);
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                const auto& ph = info->dlpi_phdr[i];
                if (ph.p_type == PT_LOAD && ph.p_offset == 0 &&
                    info->dlpi_addr + ph.p_vaddr == c->base) {
                    for (int j = 0; j < info->dlpi_phnum; ++j) {
                        if (info->dlpi_phdr[j].p_type != PT_DYNAMIC) continue;
                        auto* dyn = reinterpret_cast<const ElfW(Dyn)*>(
                            info->dlpi_addr + info->dlpi_phdr[j].p_vaddr);
                        c->out = slotsFromDynamic(info->dlpi_addr, dyn, c->sym);
                    }
                    return 1;
                }
            }
            return 0;
        },
        &ctx);
    return ctx.out;
}

static uintptr_t slotValue(const std::vector<uintptr_t*>& s) { return s.empty() ? 0 : *s[0]; }

// Minimal loader for an ELF stored at `file_off` inside a container file (the
// way bionic maps an uncompressed library straight out of an APK). Maps the
// PT_LOAD segments only; no relocation, no constructors. Enough for GOT-slot
// bookkeeping, which is all the identity tests look at.
struct MiniImage {
    uintptr_t base = 0;
    size_t size = 0;
    std::vector<uintptr_t*> slots(const char* sym) const {
        auto* eh = reinterpret_cast<const ElfW(Ehdr)*>(base);
        auto* ph = reinterpret_cast<const ElfW(Phdr)*>(base + eh->e_phoff);
        for (int i = 0; i < eh->e_phnum; ++i)
            if (ph[i].p_type == PT_DYNAMIC)
                return slotsFromDynamic(base, reinterpret_cast<const ElfW(Dyn)*>(base + ph[i].p_vaddr),
                                        sym);
        return {};
    }
};

static MiniImage miniLoad(int fd, off_t file_off) {
    MiniImage img;
    ElfW(Ehdr) eh{};
    if (pread(fd, &eh, sizeof(eh), file_off) != sizeof(eh) || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0)
        return img;
    std::vector<ElfW(Phdr)> ph(eh.e_phnum);
    pread(fd, ph.data(), sizeof(ElfW(Phdr)) * eh.e_phnum, file_off + eh.e_phoff);
    const size_t pg = sysconf(_SC_PAGESIZE);
    uintptr_t hi = 0;
    for (auto& p : ph)
        if (p.p_type == PT_LOAD) hi = std::max<uintptr_t>(hi, p.p_vaddr + p.p_memsz);
    hi = (hi + pg - 1) & ~(pg - 1);
    void* res = mmap(nullptr, hi, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (res == MAP_FAILED) return img;
    const uintptr_t base = reinterpret_cast<uintptr_t>(res);
    for (auto& p : ph) {
        if (p.p_type != PT_LOAD) continue;
        const uintptr_t va = p.p_vaddr & ~(pg - 1);
        const uintptr_t off = p.p_offset & ~(pg - 1);
        const size_t len = ((p.p_vaddr + p.p_filesz + pg - 1) & ~(pg - 1)) - va;
        int prot = PROT_READ;
        if (p.p_flags & PF_W) prot |= PROT_WRITE;
        if (p.p_flags & PF_X) prot |= PROT_EXEC;
        if (mmap(reinterpret_cast<void*>(base + va), len, prot, MAP_PRIVATE | MAP_FIXED, fd,
                 file_off + off) == MAP_FAILED)
            return img;
    }
    img.base = base;
    img.size = hi;
    return img;
}

// Handlers. Each adds a distinct marker so the call path is visible in the value.
static void* g_orig[8];
static std::atomic<int> g_hits[8];
static int h1(int x) { g_hits[1]++; return reinterpret_cast<Fn>(g_orig[1])(x) + 100; }
static int h2(int x) { g_hits[2]++; return reinterpret_cast<Fn>(g_orig[2])(x) + 1000; }
static int h3(int x) { g_hits[3]++; return reinterpret_cast<Fn>(g_orig[3])(x) + 10000; }


static bool hook(uintptr_t base, void* h, int i, const char* sym = "fx_target") {
    return zn::hook::pltHook(reinterpret_cast<void*>(base), sym, h, &g_orig[i]);
}
// Unhook = call pltHook again with the previously returned original.
static bool unhook(uintptr_t base, int i, const char* sym = "fx_target") {
    void* out = nullptr;
    return zn::hook::pltHook(reinterpret_cast<void*>(base), sym, g_orig[i], &out);
}

static const char* engineName(PltEngine e) { return e == PltEngine::kLsplt ? "lsplt" : "yukiplt"; }

// The mapping that holds `a`: "<perms> file" or "<perms> anon".
static std::string pageKind(const void* a) {
    const auto addr = reinterpret_cast<uintptr_t>(a);
    FILE* f = __real_fopen("/proc/self/maps", "re");
    char line[512];
    std::string res = "unmapped";
    while (f && fgets(line, sizeof line, f)) {
        unsigned long lo, hi, ino = 0;
        char perms[8] = {};
        if (sscanf(line, "%lx-%lx %7s %*x %*x:%*x %lu", &lo, &hi, perms, &ino) >= 3 && addr >= lo &&
            addr < hi) {
            res = std::string(perms) + (ino ? " file" : " anon");
            break;
        }
    }
    if (f) fclose(f);
    return res;
}
// Mappings that are writable and executable at once.
static int rwxMappings() {
    FILE* f = __real_fopen("/proc/self/maps", "re");
    char line[512];
    int n = 0;
    while (f && fgets(line, sizeof line, f)) {
        char perms[8] = {};
        if (sscanf(line, "%*x-%*x %7s", perms) == 1 && perms[1] == 'w' && perms[2] == 'x') ++n;
    }
    if (f) fclose(f);
    return n;
}

// ByteHook stand-in, off unless a test switches it on (the weak definitions in the shim
// stay in force for every other binary). It keeps the part of manual mode zn_hook relies
// on: one hook per slot, the callback gets the slot's previous value before and after the
// write, and unhook writes that value back. It is not ByteHook.
static bool g_fake_bytehook = false;
static bool g_fake_bytehook_nomatch = false;
struct FakeBhHook {
    uintptr_t* slot;
    uintptr_t prev;
};
static void fakeBhWrite(uintptr_t* slot, uintptr_t value) {
    const uintptr_t pg = sysconf(_SC_PAGESIZE);
    void* page = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(slot) & ~(pg - 1));
    const bool ro = pageKind(slot)[1] != 'w';
    if (ro) __real_mprotect(page, pg, PROT_READ | PROT_WRITE);
    __atomic_store_n(slot, value, __ATOMIC_RELEASE);
    if (ro) __real_mprotect(page, pg, PROT_READ);
}
extern "C" int bytehook_init(int, bool) { return g_fake_bytehook ? 0 : -1; }
extern "C" bytehook_stub_t bytehook_hook_single(const char* caller, const char*, const char* sym,
                                                void* fn, bytehook_hooked_t cb, void* arg) {
    if (!g_fake_bytehook) return nullptr;
    if (g_fake_bytehook_nomatch) return new FakeBhHook{nullptr, 0};  // real bytehook.c:98-106: a task, no callback
    struct Ctx {
        const char* path;
        const char* sym;
        std::vector<uintptr_t*> out;
    } ctx{caller, sym, {}};
    dl_iterate_phdr(
        [](dl_phdr_info* info, size_t, void* p) -> int {
            auto* c = static_cast<Ctx*>(p);
            if (info->dlpi_name == nullptr || strcmp(info->dlpi_name, c->path) != 0) return 0;
            for (int j = 0; j < info->dlpi_phnum; ++j) {
                if (info->dlpi_phdr[j].p_type != PT_DYNAMIC) continue;
                c->out = slotsFromDynamic(
                    info->dlpi_addr,
                    reinterpret_cast<const ElfW(Dyn)*>(info->dlpi_addr + info->dlpi_phdr[j].p_vaddr),
                    c->sym);
            }
            return 1;
        },
        &ctx);
    if (ctx.out.size() != 1) return nullptr;
    auto* h = new FakeBhHook{ctx.out[0], *ctx.out[0]};
    cb(h, BYTEHOOK_STATUS_CODE_ORIG_ADDR, caller, sym, fn, reinterpret_cast<void*>(h->prev), arg);
    fakeBhWrite(h->slot, reinterpret_cast<uintptr_t>(fn));
    cb(h, BYTEHOOK_STATUS_CODE_OK, caller, sym, fn, reinterpret_cast<void*>(h->prev), arg);
    return h;
}
extern "C" int bytehook_unhook(bytehook_stub_t stub) {
    auto* h = static_cast<FakeBhHook*>(stub);
    if (h == nullptr) return -1;
    if (h->slot == nullptr) { delete h; return 0; }
    fakeBhWrite(h->slot, h->prev);
    delete h;
    return 0;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

// C1.1 JMPREL + C1.8 chain depth 3 + C1.10 out-of-order unhook + C1.11 last unhook.
static void t_jmprel_chain(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    CHECK(u.call && u.base);
    auto s = slotsOf(u, "fx_target");
    CHECK(s.size() == 1);
    const uintptr_t pristine = slotValue(s);
    CHECK(u.call(1) == 2);

    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(u.call(1) == 102);
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(hook(u.base, (void*)h3, 3));
    CHECK(u.call(1) == 11102);  // h3 -> h2 -> h1 -> real
    CHECK(unhook(u.base, 2));    // middle, out of order
    CHECK(u.call(1) == 10102);
    CHECK(unhook(u.base, 3));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));    // last
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    CHECK(!zn::hook::hasActiveHooks());
    NOTE("pristine=%#lx after=%#lx\n", (unsigned long)pristine, (unsigned long)slotValue(s));
}

// C1.2 GLOB_DAT (-fno-plt importer).
static void t_globdat(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_noplt.so"));
    CHECK(u.call && u.base);
    auto s = slotsOf(u, "fx_target");
    NOTE("GLOB_DAT/JUMP_SLOT slots for fx_target: %zu\n", s.size());
    const uintptr_t pristine = slotValue(s);
    const bool ok = hook(u.base, (void*)h1, 1);
    NOTE("hook=%d call=%d\n", ok, ok ? u.call(1) : -1);
    CHECK(ok);
    if (ok) {
        CHECK(u.call(1) == 102);
        CHECK(unhook(u.base, 1));
    }
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
}

// C1.3 a library that calls through its PLT and also keeps the pointer in its data: both ways
// are hooked, move to the stubs with a second module, and get the real function back.
static void t_two_ways(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_pointer.so"));
    auto other = reinterpret_cast<int (*)(int)>(dlsym(u.handle, "fx_user_other_way"));
    CHECK(other != nullptr);
    if (other == nullptr) return;
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(u.call(1) == 102 && other(1) == 102);
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(u.call(1) == 1102 && other(1) == 1102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 1002 && other(1) == 1002);
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 2 && other(1) == 2);
    CHECK(!zn::hook::hasActiveHooks());
}

// C1.4 missing symbol: clean failure, no chain, no residual state.
static void t_missing_symbol(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    void* o = nullptr;
    CHECK(!zn::hook::pltHook((void*)u.base, "fx_does_not_exist", (void*)h1, &o));
    CHECK(o == nullptr);
    CHECK(!zn::hook::hasActiveHooks());
    // A following, unrelated hook must still work and be the only effect.
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
}

// C1.5 two different files importing the same symbol: independent chains.
static void t_two_files(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib a = openLib(fx("libfx_user_a.so"));
    Lib b = openLib(fx("libfx_user_b.so"));
    CHECK(a.base && b.base && a.base != b.base);
    CHECK(hook(a.base, (void*)h1, 1));
    CHECK(hook(b.base, (void*)h2, 2));
    CHECK(a.call(1) == 102);
    CHECK(b.call(1) == 1002);
    CHECK(unhook(a.base, 1));
    CHECK(a.call(1) == 2);
    CHECK(b.call(1) == 1002);
    CHECK(unhook(b.base, 2));
    CHECK(b.call(1) == 2);
}

// C1.9 duplicate handler and recursive handler rejection.
static void t_duplicate(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    CHECK(hook(u.base, (void*)h1, 1));
    void* o = nullptr;
    CHECK(!zn::hook::pltHook((void*)u.base, "fx_target", (void*)h1, &o));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
}

// C1.6 anonymous / custom-linker image: must fail cleanly (explicit unsupported).
static void t_anonymous_image(PltEngine e) {
    zn::hook::setPltEngine(e);
    void* anon = mmap(nullptr, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    void* o = nullptr;
    CHECK(!zn::hook::pltHook(anon, "fx_target", (void*)h1, &o));
    zn_host::register_custom_image(reinterpret_cast<uintptr_t>(anon), 0x4000);
    CHECK(!zn::hook::pltHook(anon, "fx_target", (void*)h1, &o));
    CHECK(!zn::hook::hasActiveHooks());
}

// A2.3 ordering: is *original usable at the moment the GOT starts routing to the hook?
static void t_original_published_before_got(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    std::atomic<int> probes{0}, routed{0};
    g_unlock_probe = [&] {
        probes++;
        const int r = u.call(1);  // goes through the GOT being patched
        if (r == 102) routed++;
    };
    const bool ok = hook(u.base, (void*)h1, 1);
    g_unlock_probe = nullptr;
    NOTE("probes=%d routed_through_hook=%d\n", probes.load(), routed.load());
    CHECK(ok);
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
}

// H1: a request LSPlt cannot match must not stay queued (it would later patch an
// unrelated load and write through a dead stack pointer).
static void t_pending_request_leak(PltEngine e) {
    zn::hook::setPltEngine(e);
    int fd = open(fx("container.bin").c_str(), O_RDONLY | O_CLOEXEC);
    CHECK(fd >= 0);
    MiniImage b = miniLoad(fd, 0x40000);  // only the second library is mapped
    CHECK(b.base != 0);
    auto bs = b.slots("fx_target");
    const uintptr_t b_before = slotValue(bs);
    const bool hb = hook(b.base, (void*)h1, 1);
    NOTE("hook(B @ offset 0x40000)=%d B slot changed=%d\n", hb, slotValue(bs) != b_before);

    MiniImage a = miniLoad(fd, 0);  // now the first library appears at offset 0
    CHECK(a.base != 0);
    auto as = a.slots("fx_target");
    const uintptr_t a_before = slotValue(as);

    Lib u = openLib(fx("libfx_user_b.so"));  // an unrelated, ordinary hook
    CHECK(hook(u.base, (void*)h2, 2));
    const uintptr_t a_after = slotValue(as);
    NOTE("unrelated hook changed A's slot: %d (%#lx -> %#lx)\n", a_after != a_before,
         (unsigned long)a_before, (unsigned long)a_after);
    CHECK(a_after == a_before);  // no phantom hook on A
    close(fd);
}

// H3a: two libraries inside one container file share (dev, inode).
static void t_container_identity(PltEngine e) {
    zn::hook::setPltEngine(e);
    int fd = open(fx("container.bin").c_str(), O_RDONLY | O_CLOEXEC);
    MiniImage a = miniLoad(fd, 0);
    MiniImage b = miniLoad(fd, 0x40000);
    CHECK(a.base && b.base);
    auto as = a.slots("fx_target"), bs = b.slots("fx_target");
    CHECK(as.size() == 1 && bs.size() == 1);
    const uintptr_t a0 = slotValue(as), b0 = slotValue(bs);
    const bool ha = hook(a.base, (void*)h1, 1);
    const bool hb = hook(b.base, (void*)h2, 2);
    NOTE("hookA=%d hookB=%d A patched=%d B patched=%d\n", ha, hb, slotValue(as) != a0,
         slotValue(bs) != b0);
    CHECK(ha && hb);
    CHECK(slotValue(as) != a0);
    CHECK(slotValue(bs) != b0);  // B's own GOT must be patched, not chained onto A
    if (ha) CHECK(unhook(a.base, 1));
    if (hb) CHECK(unhook(b.base, 2));
    CHECK(slotValue(as) == a0);
    CHECK(slotValue(bs) == b0);
    close(fd);
}

// H3b / C1.7: dlclose + reload of the same file; a new hook must reach the new GOT.
static void t_dlclose_reload(PltEngine e) {
    zn::hook::setPltEngine(e);
    const std::string p = fx("libfx_reload.so");
    Lib u = openLib(p);
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(u.call(1) == 102);
    const uintptr_t first_base = u.base;
    dlclose(u.handle);  // the hooked library goes away without an unhook
    Lib v = openLib(p);
    NOTE("reloaded at same base: %d\n", v.base == first_base);
    const bool h = hook(v.base, (void*)h2, 2);
    const int r = v.call(1);
    NOTE("hook after reload=%d call=%d (want 1002, or an explicit refusal)\n", h, r);
    // A hook that reports success must be live. LSPlt keeps per-address backup state
    // for the unloaded copy, so on the LSPlt path an explicit refusal is acceptable.
    if (h) {
        CHECK(r == 1002);
    } else {
        CHECK(e == PltEngine::kLsplt);
        CHECK(r == 2);
    }
    if (h) {
        CHECK(unhook(v.base, 2));
        CHECK(v.call(1) == 2);
    }
}

// C1.3 APS2: a GLOB_DAT import that lives only in DT_ANDROID_RELA (packed). Not loadable
// by glibc, so it is mapped by miniLoad(); YukiPLT cannot resolve an image the system
// linker does not know, so this goes through the LSPlt path. Checks that exactly the
// one expected slot is written (no stray writes from mis-decoded relocations).
static void t_aps2(PltEngine e) {
    zn::hook::setPltEngine(e);
    int fd = open(fx("libfx_aps2.so").c_str(), O_RDONLY | O_CLOEXEC);
    MiniImage img = miniLoad(fd, 0);
    CHECK(img.base != 0);
    FILE* f = fopen(fx("aps2_fx_target.off").c_str(), "re");
    unsigned long off = 0;
    CHECK(f && fscanf(f, "%lx", &off) == 1);
    if (f) fclose(f);
    auto* slot = reinterpret_cast<uintptr_t*>(img.base + off);
    *slot = 0xabc0;  // stand-in for the value the linker would have stored
    // Snapshot every writable word of the image to detect stray writes.
    std::vector<std::pair<uintptr_t*, uintptr_t>> words;
    FILE* m = fopen("/proc/self/maps", "re");
    char line[512];
    while (m && fgets(line, sizeof line, m)) {
        unsigned long lo, hi;
        char perms[8];
        if (sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) == 3 && lo >= img.base &&
            hi <= img.base + img.size && perms[0] == 'r')
            for (auto* p = reinterpret_cast<uintptr_t*>(lo); p < reinterpret_cast<uintptr_t*>(hi); ++p)
                words.push_back({p, *p});
    }
    if (m) fclose(m);
    const bool h = hook(img.base, (void*)h1, 1);
    size_t changed = 0, changed_slot = 0;
    for (auto& [p, v] : words)
        if (*p != v) ++changed, changed_slot += (p == slot);
    NOTE("hook=%d words_changed=%zu expected_slot_changed=%zu\n", h, changed, changed_slot);
    CHECK(h);
    CHECK(changed == changed_slot);
    CHECK(changed_slot == 1);
    if (h) {
        CHECK(unhook(img.base, 1));
        CHECK(*slot == 0xabc0);
    }
    close(fd);
}

// C1.13 concurrency: callers on 4 threads while the chain is changed.
static void t_concurrency(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    std::atomic<bool> stop{false};
    std::atomic<long> calls{0}, bad{0};
    std::vector<std::thread> th;
    for (int i = 0; i < 4; ++i)
        th.emplace_back([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                const int r = u.call(1);
                if (r != 2 && r != 102 && r != 1002 && r != 1102) bad++;
                calls++;
            }
        });
    int rounds = 0;
    for (; rounds < 300; ++rounds) {
        if (!hook(u.base, (void*)h1, 1)) break;
        if (!hook(u.base, (void*)h2, 2)) break;
        if (!unhook(u.base, 1)) break;
        if (!unhook(u.base, 2)) break;
    }
    stop = true;
    for (auto& t : th) t.join();
    NOTE("rounds=%d calls=%ld unexpected=%ld\n", rounds, calls.load(), bad.load());
    CHECK(rounds == 300);
    CHECK(bad == 0);
    CHECK(u.call(1) == 2);
}

// C1.14 fork with YukiPLT fork protocol hooks.
static void t_fork(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    CHECK(hook(u.base, (void*)h1, 1));
    const bool prepared = zn::hook::prepareFork();
    pid_t pid = fork();
    if (pid == 0) {
        zn::hook::afterForkChild();
        int ok = u.call(1) == 102 && unhook(u.base, 1) && u.call(1) == 2;
        _exit(ok ? 0 : 3);
    }
    if (prepared) zn::hook::afterForkParent();
    int st = 0;
    waitpid(pid, &st, 0);
    NOTE("prepared=%d child status=%#x\n", prepared, st);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    CHECK(u.call(1) == 102);  // parent untouched by the child's unhook
    CHECK(unhook(u.base, 1));
}

// C1.15 no execmem: stub pool unavailable -> direct GOT chain.
static void t_no_execmem(PltEngine e) {
    zn::hook::setPltEngine(e);
    g_fail_exec_mprotect = true;
    g_fail_memfd = true;
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    const uintptr_t pristine = slotValue(s);
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(u.call(1) == 102);
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(u.call(1) == 1102);
    CHECK(!unhook(u.base, 1));  // out-of-order is refused in direct mode
    CHECK(u.call(1) == 1102);
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    g_fail_exec_mprotect = false;
    g_fail_memfd = false;
}

// C1.15b mprotect(PROT_WRITE) denied: YukiPLT fails cleanly and LSPlt (mremap) takes over.
static void t_mprotect_write_fault(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    const uintptr_t pristine = slotValue(s);
    g_fail_write_mprotect = true;
    const bool h = hook(u.base, (void*)h1, 1);
    const int r = u.call(1);
    g_fail_write_mprotect = false;
    NOTE("hook=%d call=%d\n", h, r);
    if (h) {
        CHECK(r == 102);
        CHECK(unhook(u.base, 1));
    } else {
        CHECK(r == 2);
    }
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
}

// A2.2 cost: /proc/self/maps opens and mprotect calls per operation.
static void t_cost(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    Lib b = openLib(fx("libfx_user_b.so"));
    struct P { const char* what; std::function<bool()> f; } ops[] = {
        {"first hook", [&] { return hook(u.base, (void*)h1, 1); }},
        {"chain hook", [&] { return hook(u.base, (void*)h2, 2); }},
        {"unlink", [&] { return unhook(u.base, 2); }},
        {"last unhook", [&] { return unhook(u.base, 1); }},
        {"2nd image first hook", [&] { return hook(b.base, (void*)h3, 3); }},
        {"2nd image last unhook", [&] { return unhook(b.base, 3); }},
    };
    for (auto& op : ops) {
        const long m0 = g_maps_opens, p0 = g_mprotect_calls;
        timespec t0{}, t1{};
        clock_gettime(CLOCK_MONOTONIC, &t0);
        const bool ok = op.f();
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const long us = (t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000;
        printf("COST engine=%s op=\"%s\" ok=%d maps_opens=%ld mprotect=%ld us=%ld\n",
               engineName(e), op.what, ok, g_maps_opens - m0, g_mprotect_calls - p0, us);
        CHECK(ok);
    }
}

// Residual state after the last unhook: GOT page back to file-backed mapping.
static void t_residual(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    auto mapping_of = [](uintptr_t a) {
        FILE* f = fopen("/proc/self/maps", "re");
        char line[512];
        std::string res;
        while (f && fgets(line, sizeof line, f)) {
            unsigned long lo, hi;
            if (sscanf(line, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi) {
                res = line;
                break;
            }
        }
        if (f) fclose(f);
        return res;
    };
    const std::string before = mapping_of(reinterpret_cast<uintptr_t>(s[0]));
    CHECK(hook(u.base, (void*)h1, 1));
    const std::string during = mapping_of(reinterpret_cast<uintptr_t>(s[0]));
    CHECK(unhook(u.base, 1));
    const std::string after = mapping_of(reinterpret_cast<uintptr_t>(s[0]));
    auto kind = [](const std::string& l) {
        unsigned long ino = 0;
        char perms[8] = {};
        sscanf(l.c_str(), "%*lx-%*lx %7s %*lx %*x:%*x %lu", perms, &ino);
        return std::string(perms) + (ino ? " file" : " anon");
    };
    printf("RESIDUAL engine=%s got_page before=[%s] during=[%s] after=[%s]\n", engineName(e),
           kind(before).c_str(), kind(during).c_str(), kind(after).c_str());
    CHECK(kind(after) == kind(before));
    CHECK(!zn::hook::hasActiveHooks());
}

// Crash report for a test child: faulting address, PC and a raw backtrace.
static void onSegv(int sig, siginfo_t* si, void* uc) {
    auto* ctx = static_cast<ucontext_t*>(uc);
    char buf[160];
    int n = snprintf(buf, sizeof buf, "    SIG%d addr=%p pc=%#llx\n", sig, si->si_addr,
                     (unsigned long long)ctx->uc_mcontext.gregs[REG_RIP]);
    write(2, buf, n);
    void* bt[16];
    backtrace_symbols_fd(bt, backtrace(bt, 16), 2);
    signal(sig, SIG_DFL);
    raise(sig);
}

// B4 lifecycle self-test: a full hook life (two images, chain, unlink, last unhook)
// and a sanitized classification of what it leaves in /proc/self/maps. Only counts
// and kinds are printed, never paths.
struct MapLine {
    unsigned long lo, hi, off, ino;
    std::string perms, path;
};
static std::vector<MapLine> readMaps() {
    std::vector<MapLine> v;
    FILE* f = fopen("/proc/self/maps", "re");
    char line[1024];
    while (f && fgets(line, sizeof line, f)) {
        MapLine m{};
        char perms[8] = {}, path[900] = {};
        unsigned dmaj, dmin;
        if (sscanf(line, "%lx-%lx %7s %lx %x:%x %lu %899[^\n]", &m.lo, &m.hi, perms, &m.off, &dmaj,
                   &dmin, &m.ino, path) >= 7) {
            m.perms = perms;
            m.path = path;
            v.push_back(m);
        }
    }
    if (f) fclose(f);
    return v;
}
static void t_lifecycle(PltEngine e, bool no_execmem) {
    zn::hook::setPltEngine(e);
    g_fail_exec_mprotect = no_execmem;
    g_fail_memfd = no_execmem;
    Lib a = openLib(fx("libfx_user_a.so"));
    Lib b = openLib(fx("libfx_user_b.so"));
    auto sa = slotsOf(a, "fx_target"), sb = slotsOf(b, "fx_target");
    const uintptr_t a0 = slotValue(sa), b0 = slotValue(sb);
    const auto before = readMaps();
    CHECK(hook(a.base, (void*)h1, 1));
    CHECK(hook(a.base, (void*)h2, 2));
    CHECK(hook(b.base, (void*)h3, 3));
    if (no_execmem) {
        CHECK(unhook(a.base, 2));  // direct mode: head first
        CHECK(unhook(a.base, 1));
    } else {
        CHECK(unhook(a.base, 1));  // out of order
        CHECK(unhook(a.base, 2));
    }
    CHECK(unhook(b.base, 3));
    const auto after = readMaps();

    int cleaned = 0, resident = 0, residual = 0, not_exposed = 0, unknown = 0;
    // Slots and the residency flag.
    cleaned += slotValue(sa) == a0;
    cleaned += slotValue(sb) == b0;
    residual += (slotValue(sa) != a0) + (slotValue(sb) != b0);
    if (!zn::hook::hasActiveHooks()) ++cleaned; else ++residual;
    // Mapping diff.
    auto same = [](const MapLine& x, const MapLine& y) {
        return x.lo == y.lo && x.hi == y.hi && x.perms == y.perms && x.ino == y.ino && x.off == y.off;
    };
    std::vector<const MapLine*> fresh;
    for (const auto& m : after) {
        bool seen = false;
        for (const auto& o : before) seen = seen || same(m, o);
        if (!seen) fresh.push_back(&m);
    }
    const unsigned long pg = sysconf(_SC_PAGESIZE);
    for (size_t i = 0; i < fresh.size(); ++i) {
        const MapLine& m = *fresh[i];
        const bool fixture = m.path.find("/libfx_") != std::string::npos;
        if (m.perms == "r-xp" && m.ino == 0 && m.hi - m.lo == pg) {
            ++resident;  // stub code page: retained by design for in-flight callers
        } else if (m.perms == "rw-p" && m.ino == 0 && m.hi - m.lo == pg && i > 0 &&
                   fresh[i - 1]->perms == "r-xp" && fresh[i - 1]->hi == m.lo) {
            ++resident;  // its slot page
        } else if (m.path.find("data-code-cache") != std::string::npos) {
            ++resident;  // memfd-backed stub code page (no anonymous execmem)
        } else if (fixture) {
            ++residual;  // a hooked image's pages were not restored
            fprintf(stderr, "    residual fixture mapping %s off=%#lx\n", m.perms.c_str(), m.off);
        } else {
            ++unknown;  // allocator growth etc.; not attributable from maps
        }
    }
    // Every fixture mapping that existed before must still exist unchanged.
    for (const auto& o : before) {
        if (o.path.find("/libfx_") == std::string::npos) continue;
        bool still = false;
        for (const auto& m : after) still = still || same(m, o);
        if (still) ++cleaned; else ++residual;
    }
#ifndef __riscv
    ++not_exposed;  // YukiPLT registry storage: trim requested, lives on the heap
#endif
    printf("LIFECYCLE engine=%s mode=%s cleaned=%d resident_required=%d residual_unexpected=%d "
           "not_exposed=%d unknown=%d\n",
           engineName(e), no_execmem ? "no-execmem" : "stub", cleaned, resident, residual,
           not_exposed, unknown);
    CHECK(residual == 0);
    g_fail_exec_mprotect = false;
    g_fail_memfd = false;
}

// ---------------------------------------------------------------------------
// Lazy stub slab: a hook that is alone on its slot sits in the GOT itself; the stub pair
// and the slab come with the second module.
// ---------------------------------------------------------------------------

static void* const kHandlers[4] = {nullptr, (void*)h1, (void*)h2, (void*)h3};
static const int kMark[4] = {0, 100, 1000, 10000};

// L1 one hook per slot: handler in the GOT, the real function as the original, no slab -
// after the hook, after the unhook, on a second image, and the second time round.
static void t_lazy_single(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib a = openLib(fx("libfx_user_a.so"));
    Lib b = openLib(fx("libfx_user_b.so"));
    auto sa = slotsOf(a, "fx_target"), sb = slotsOf(b, "fx_target");
    CHECK(sa.size() == 1 && sb.size() == 1);
    const uintptr_t a0 = slotValue(sa), b0 = slotValue(sb);
    const std::string page0 = pageKind(sa[0]);
    const int rwx0 = rwxMappings();
    CHECK(zn::hook::stubSlabCount() == 0);

    CHECK(hook(a.base, (void*)h1, 1));
    CHECK(slotValue(sa) == reinterpret_cast<uintptr_t>(&h1));
    CHECK(g_orig[1] == reinterpret_cast<void*>(a0));
    CHECK(a.call(1) == 102);
    CHECK(hook(b.base, (void*)h2, 2));
    CHECK(slotValue(sb) == reinterpret_cast<uintptr_t>(&h2));
    CHECK(g_orig[2] == reinterpret_cast<void*>(b0));
    CHECK(b.call(1) == 1002);
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(rwxMappings() <= rwx0);

    CHECK(unhook(a.base, 1));
    CHECK(unhook(b.base, 2));
    CHECK(a.call(1) == 2 && b.call(1) == 2);
    CHECK(slotValue(sa) == a0 && slotValue(sb) == b0);
    CHECK(pageKind(sa[0]) == page0);
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(!zn::hook::hasActiveHooks());

    CHECK(hook(a.base, (void*)h1, 1));
    CHECK(a.call(1) == 102);
    CHECK(unhook(a.base, 1));
    CHECK(a.call(1) == 2);
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(rwxMappings() <= rwx0);
}

// L2 the second module brings the stubs: one slab, the slot on a stub in a read+execute
// page, the first module's original still the real function, nothing writable+executable.
// Then the chain shrinks to one and grows again without leaving the stubs.
static void t_lazy_upgrade(PltEngine e, const char* lib) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx(lib));
    auto s = slotsOf(u, "fx_target");
    CHECK(s.size() == 1);
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    const int rwx0 = rwxMappings();

    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(zn::hook::stubSlabCount() == 1);
    CHECK(u.call(1) == 1102);  // h2 -> h1 -> real
    // YukiPLT moved the slot itself: the GOT page is still the image's own, not the
    // private copy LSPlt would have put there.
    if (e == PltEngine::kYukiPlt) CHECK(pageKind(s[0]) == page0);
    const uintptr_t head = slotValue(s);
    CHECK(head != reinterpret_cast<uintptr_t>(&h1) && head != reinterpret_cast<uintptr_t>(&h2));
    CHECK(pageKind(reinterpret_cast<void*>(head)).rfind("r-xp", 0) == 0);
    CHECK(g_orig[1] == reinterpret_cast<void*>(pristine));
    CHECK(g_orig[2] != nullptr && g_orig[2] != (void*)h1 && g_orig[2] != g_orig[1]);
    CHECK(pageKind(g_orig[2]).rfind("r-xp", 0) == 0);
    CHECK(rwxMappings() <= rwx0);

    CHECK(unhook(u.base, 2));  // back to one module, still on the stubs
    CHECK(u.call(1) == 102);
    CHECK(slotValue(s) == head);
    CHECK(hook(u.base, (void*)h3, 3));
    CHECK(u.call(1) == 10102);
    CHECK(unhook(u.base, 1));  // the first module leaves out of order, by the real function
    CHECK(u.call(1) == 10002);
    CHECK(!unhook(u.base, 1));  // and cannot leave twice, or push the others out
    CHECK(u.call(1) == 10002);
    CHECK(hook(u.base, (void*)h1, 1));  // back in, now with a stub of its own
    CHECK(g_orig[1] != reinterpret_cast<void*>(pristine));
    CHECK(u.call(1) == 10102);
    CHECK(unhook(u.base, 3));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    CHECK(pageKind(s[0]) == page0);
    CHECK(zn::hook::stubSlabCount() == 1);
    CHECK(rwxMappings() <= rwx0);
    CHECK(!zn::hook::hasActiveHooks());
}

// L3 three modules, every unhook order: the call path is right after each step and the
// slot and its page are back afterwards. The first module's hook predates the stubs.
static void t_lazy_orders(PltEngine e) {
    zn::hook::setPltEngine(e);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    CHECK(s.size() == 1);
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    const int rwx0 = rwxMappings();
    int order[3] = {1, 2, 3};
    do {
        int expect = 2;
        for (int i = 1; i <= 3; ++i) {
            CHECK(hook(u.base, kHandlers[i], i));
            expect += kMark[i];
            CHECK(u.call(1) == expect);
        }
        CHECK(g_orig[1] == reinterpret_cast<void*>(pristine));
        if (e == PltEngine::kYukiPlt) CHECK(pageKind(s[0]) == page0);
        for (int k = 0; k < 3; ++k) {
            const bool ok = unhook(u.base, order[k]);
            if (!ok) NOTE("order %d%d%d: unhook %d refused\n", order[0], order[1], order[2], order[k]);
            CHECK(ok);
            expect -= kMark[order[k]];
            CHECK(u.call(1) == expect);
        }
        CHECK(slotValue(s) == pristine);
        CHECK(pageKind(s[0]) == page0);
        CHECK(!zn::hook::hasActiveHooks());
    } while (std::next_permutation(order, order + 3));
    // The first module leaves a chain of three and tries again: refused, the others stay.
    for (int i = 1; i <= 3; ++i) CHECK(hook(u.base, kHandlers[i], i));
    CHECK(unhook(u.base, 1));
    CHECK(!unhook(u.base, 1));
    CHECK(u.call(1) == 11002);
    CHECK(unhook(u.base, 3));
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 2);
    // Two modules, the older one first.
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 1002);
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    CHECK(pageKind(s[0]) == page0);
    CHECK(zn::hook::stubSlabCount() == 1);
    CHECK(rwxMappings() <= rwx0);
    CHECK(!zn::hook::hasActiveHooks());
}

// L4 YukiPLT cannot take the slot again for the head stub (its page write is refused): the
// chain goes on in the GOT through LSPlt, head-first unhook only, and comes out clean.
static void t_lazy_upgrade_refused() {
    zn::hook::setPltEngine(PltEngine::kYukiPlt);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(slotValue(s) == reinterpret_cast<uintptr_t>(&h1));
    g_fail_write_mprotect = true;
    const bool second = hook(u.base, (void*)h2, 2);
    g_fail_write_mprotect = false;
    CHECK(second);
    CHECK(slotValue(s) == reinterpret_cast<uintptr_t>(&h2));  // in the GOT, not on a stub
    CHECK(g_orig[2] == (void*)h1);
    CHECK(u.call(1) == 1102);
    CHECK(!unhook(u.base, 1));  // no stubs: out of order is refused
    CHECK(u.call(1) == 1102);
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    CHECK(pageKind(s[0]) == page0);
    CHECK(!zn::hook::hasActiveHooks());
}

// L4b no stubs at all (no execmem): the chain lives in the GOT, and YukiPLT still keeps the
// slot through every hook and head unhook - the GOT page never becomes LSPlt's copy, and
// callers on other threads never see it move.
static void t_direct_chain_yuki(bool threads) {
    zn::hook::setPltEngine(PltEngine::kYukiPlt);
    g_fail_exec_mprotect = true;
    g_fail_memfd = true;
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    CHECK(s.size() == 1);
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    std::atomic<bool> stop{false};
    std::atomic<long> calls{0}, bad{0};
    std::vector<std::thread> th;
    for (int i = 0; threads && i < 4; ++i)
        th.emplace_back([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                const int r = u.call(1);
                if (r != 2 && r != 102 && r != 1102 && r != 11102) bad++;
                calls++;
            }
        });
    const int rounds = threads ? 300 : 3;
    int done = 0;
    for (; done < rounds; ++done) {
        bool ok = hook(u.base, (void*)h1, 1) && slotValue(s) == reinterpret_cast<uintptr_t>(&h1);
        ok = ok && hook(u.base, (void*)h2, 2) && slotValue(s) == reinterpret_cast<uintptr_t>(&h2);
        ok = ok && g_orig[2] == (void*)h1 && pageKind(s[0]) == page0;
        ok = ok && hook(u.base, (void*)h3, 3) && slotValue(s) == reinterpret_cast<uintptr_t>(&h3);
        ok = ok && g_orig[3] == (void*)h2 && pageKind(s[0]) == page0;
        ok = ok && !unhook(u.base, 2);  // only the head can leave
        ok = ok && unhook(u.base, 3) && slotValue(s) == reinterpret_cast<uintptr_t>(&h2);
        ok = ok && unhook(u.base, 2) && slotValue(s) == reinterpret_cast<uintptr_t>(&h1);
        ok = ok && pageKind(s[0]) == page0;
        ok = ok && unhook(u.base, 1) && slotValue(s) == pristine;
        if (!ok) break;
    }
    stop = true;
    for (auto& t : th) t.join();
    NOTE("rounds=%d calls=%ld unexpected=%ld\n", done, calls.load(), bad.load());
    CHECK(done == rounds);
    CHECK(bad == 0);
    CHECK(u.call(1) == 2);
    CHECK(pageKind(s[0]) == page0);
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(!zn::hook::hasActiveHooks());
    g_fail_exec_mprotect = false;
    g_fail_memfd = false;
}

// L5 ByteHook selected: its chains keep the stub pair from the first hook (it has no way
// to move a slot it owns later). With the stand-in engine, and with ByteHook unavailable
// (LSPlt takes the slot).
static void t_bytehook_eager(bool standin) {
    g_fake_bytehook = standin;
    zn::hook::setPltEngine(PltEngine::kByteHook);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    CHECK(s.size() == 1);
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    CHECK(zn::hook::stubSlabCount() == 0);
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(zn::hook::stubSlabCount() == 1);
    CHECK(slotValue(s) != reinterpret_cast<uintptr_t>(&h1));
    CHECK(g_orig[1] != reinterpret_cast<void*>(pristine));
    CHECK(u.call(1) == 102);
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(hook(u.base, (void*)h3, 3));
    CHECK(u.call(1) == 11102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 11002);
    CHECK(unhook(u.base, 3));
    CHECK(u.call(1) == 1002);
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    CHECK(pageKind(s[0]) == page0);
    g_fake_bytehook = false;
}

static void t_bytehook_nomatch() {
    g_fake_bytehook = g_fake_bytehook_nomatch = true;
    zn::hook::setPltEngine(PltEngine::kByteHook);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    const uintptr_t pristine = slotValue(s);
    const bool ok = hook(u.base, (void*)h1, 1);
    printf("NOMATCH pltHook=%d call(1)=%d (102 = hooked) slot_changed=%d\n", ok, u.call(1), slotValue(s) != pristine);
    CHECK(!ok || u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
    g_fake_bytehook = g_fake_bytehook_nomatch = false;
}

// LSPlt restore path (CommitHook(maps, true)), as HookContext::restore_plt_hook uses it.
static void t_lsplt_restore_multi() {
    for (const char* lib : {"libfx_user_a.so", "libfx_pointer.so"}) {
        Lib u = openLib(fx(lib));
        auto s = slotsOf(u, "fx_target");
        struct stat st{};
        stat(fx(lib).c_str(), &st);
        void* old = nullptr;
        CHECK(lsplt::RegisterHook(st.st_dev, st.st_ino, "fx_target", (void*)h1, &old));
        auto maps = lsplt::MapInfo::Scan();
        CHECK(lsplt::CommitHook(maps));
        for (auto a : s) printf("  %s slot %p = %p\n", lib, (void*)a, *(void**)a);
        CHECK(lsplt::RegisterHook(st.st_dev, st.st_ino, "fx_target", old, nullptr));
        const bool ok = lsplt::CommitHook(maps, true);
        int left = 0;
        for (auto a : s) left += *(void**)a == (void*)h1;
        printf("LSPLT_RESTORE %s slots=%zu commit=%d still_hooked=%d\n", lib, s.size(), ok, left);
        CHECK(!ok || left == 0);
    }
}

// L6 ByteHook without stubs (no execmem), as it was before: the second hook hands the slot
// to LSPlt. The calls are right and the slot comes back; LSPlt's copy of the GOT page is
// known to stay (it took the slot with a handler in it), so the page is only reported.
static void t_bytehook_direct_chain() {
    g_fake_bytehook = true;
    g_fail_exec_mprotect = true;
    g_fail_memfd = true;
    zn::hook::setPltEngine(PltEngine::kByteHook);
    Lib u = openLib(fx("libfx_user_a.so"));
    auto s = slotsOf(u, "fx_target");
    const uintptr_t pristine = slotValue(s);
    const std::string page0 = pageKind(s[0]);
    CHECK(hook(u.base, (void*)h1, 1));
    CHECK(slotValue(s) == reinterpret_cast<uintptr_t>(&h1));
    CHECK(hook(u.base, (void*)h2, 2));
    CHECK(u.call(1) == 1102);
    CHECK(!unhook(u.base, 1));
    CHECK(unhook(u.base, 2));
    CHECK(u.call(1) == 102);
    CHECK(unhook(u.base, 1));
    CHECK(u.call(1) == 2);
    CHECK(slotValue(s) == pristine);
    printf("BYTEHOOK_DIRECT got_page before=[%s] after=[%s]\n", page0.c_str(),
           pageKind(s[0]).c_str());
    g_fake_bytehook = false;
    g_fail_exec_mprotect = false;
    g_fail_memfd = false;
}

// ---------------------------------------------------------------------------
// Inline hooks through the Dobby stand-in (shim_impl.cpp): what zn_hook does when the code
// patch is refused, and the HyperOS child cleanup of the two spawner hooks. Bytes only: a
// patched target is never executed here.
// ---------------------------------------------------------------------------

static void ih1() {}
static void ih2() {}

// A page of "code" mapped read+execute like library text; the target sits inside it.
static uint8_t* codeTarget() {
    void* m = mmap(nullptr, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return nullptr;
    memset(m, 0xCC, 0x2000);
    __real_mprotect(m, 0x2000, PROT_READ | PROT_EXEC);
    return static_cast<uint8_t*>(m) + 128;
}
static bool isOriginal(const uint8_t* t) {
    for (size_t i = 0; i < zn_host::kDetourBytes; ++i)
        if (t[i] != 0xCC) return false;
    return t[-1] == 0xCC && t[zn_host::kDetourBytes] == 0xCC;
}
// The whole detour is there (never a part of it), and nothing around it changed.
static bool isDetour(const uint8_t* t) {
    for (size_t i = sizeof(void*); i < zn_host::kDetourBytes; ++i)
        if (t[i] != zn_host::kDetourFill) return false;
    return t[-1] == 0xCC && t[zn_host::kDetourBytes] == 0xCC;
}

// I1 hook, chain, unhook: one patch in, one patch out, the page read+execute again.
static void t_inline_basic() {
    uint8_t* t = codeTarget();
    CHECK(t && isOriginal(t));
    void *o1 = nullptr, *o2 = nullptr;
    CHECK(zn::hook::inlineHook(t, (void*)ih1, &o1));
    CHECK(o1 != nullptr && isDetour(t));
    CHECK(zn::hook::hasActiveHooks());
    CHECK(zn_host::dobby_hook_count() == 1);
    CHECK(zn::hook::inlineHook(t, (void*)ih2, &o2));  // chained on the stub, no second patch
    CHECK(o2 != nullptr && o2 != o1 && zn_host::dobby_hook_count() == 1);
    CHECK(zn::hook::inlineUnhook(t, nullptr));  // pops ih2
    CHECK(isDetour(t) && zn::hook::hasActiveHooks());
    CHECK(zn::hook::inlineUnhook(t, nullptr));  // last one: the bytes come back
    CHECK(isOriginal(t));
    CHECK(!zn::hook::hasActiveHooks());
    CHECK(zn_host::dobby_hook_count() == 0);
    bool rx = false;
    for (const auto& m : readMaps())
        if (reinterpret_cast<unsigned long>(t) >= m.lo && reinterpret_cast<unsigned long>(t) < m.hi)
            rx = m.perms == "r-xp";
    CHECK(rx);
}

// I2 the pages cannot be made writable+executable (no execmem/execmod): the hook fails
// closed. With the memfd fallback the stubs exist and the chain path is taken; without it
// the direct path.
static void t_inline_refused(bool no_memfd) {
    uint8_t* t = codeTarget();
    void* o = reinterpret_cast<void*>(0x1);
    g_fail_exec_mprotect = true;
    g_fail_memfd = no_memfd;
    const bool hooked = zn::hook::inlineHook(t, (void*)ih1, &o);
    g_fail_exec_mprotect = false;
    g_fail_memfd = false;
    CHECK(!hooked);                             // reported failed
    CHECK(o == nullptr);                        // no original handed out
    CHECK(isOriginal(t));                       // nothing written, and no fault on the way
    CHECK(!zn::hook::hasActiveHooks());         // no chain left behind
    CHECK(zn_host::dobby_hook_count() == 0);    // Dobby's record rolled back
    // The same target hooks normally once the denial is gone.
    CHECK(zn::hook::inlineHook(t, (void*)ih1, &o));
    CHECK(o != nullptr && isDetour(t));
    CHECK(zn::hook::inlineUnhook(t, nullptr));
    CHECK(isOriginal(t));
}

// I3 the restore is refused at unhook: reported failed, the detour stays whole.
static void t_inline_unhook_refused() {
    uint8_t* t = codeTarget();
    void* o = nullptr;
    CHECK(zn::hook::inlineHook(t, (void*)ih1, &o));
    g_fail_exec_mprotect = true;
    const bool unhooked = zn::hook::inlineUnhook(t, nullptr);
    g_fail_exec_mprotect = false;
    CHECK(!unhooked);
    CHECK(isDetour(t));
    CHECK(!zn::hook::hasActiveHooks());
}

// dev:inode of the file mapped at `addr`, as the loader takes them from /proc/self/maps.
static bool fileIdAt(uintptr_t addr, dev_t* dev, ino_t* ino) {
    FILE* f = fopen("/proc/self/maps", "re");
    char line[1024];
    bool found = false;
    while (f && fgets(line, sizeof line, f)) {
        unsigned long lo, hi, inode;
        unsigned dmaj, dmin;
        if (sscanf(line, "%lx-%lx %*s %*x %x:%x %lu", &lo, &hi, &dmaj, &dmin, &inode) == 5 &&
            addr >= lo && addr < hi && inode != 0) {
            *dev = makedev(dmaj, dmin);
            *ino = inode;
            found = true;
            break;
        }
    }
    if (f) fclose(f);
    return found;
}

// S1 the HyperOS spawner hooks, PLT path: two imports of the "spawner" file are hooked
// through filePltPatch, then taken out in a forked child the way hyosCleanupChildHooks()
// does. The child must end with its own GOT and mappings exactly as before the hooks; the
// parent keeps its hooks.
static void t_spawner_plt_cleanup() {
    Lib u = openLib(fx("libfx_user_a.so"));
    CHECK(u.call && u.other && u.base);
    auto st = slotsOf(u, "fx_target"), so = slotsOf(u, "fx_other");
    CHECK(st.size() == 1 && so.size() == 1);
    const uintptr_t t0 = slotValue(st), o0 = slotValue(so);
    dev_t dev = 0;
    ino_t ino = 0;
    CHECK(fileIdAt(u.base, &dev, &ino));
    const auto before = readMaps();
    auto fixtureMapsRestored = [&before] {
        const auto now = readMaps();
        size_t want = 0, have = 0;
        for (const auto& o : before) {
            if (o.path.find("/libfx_user_a") == std::string::npos) continue;
            ++want;
            for (const auto& m : now)
                have += m.lo == o.lo && m.hi == o.hi && m.perms == o.perms && m.ino == o.ino &&
                        m.off == o.off;
        }
        size_t extra = 0;  // the file mapped anywhere else: LSPlt's moved-away original
        for (const auto& m : now) {
            if (m.path.find("/libfx_user_a") == std::string::npos) continue;
            bool known = false;
            for (const auto& o : before) known = known || (m.lo == o.lo && m.hi == o.hi);
            extra += !known;
        }
        return want != 0 && want == have && extra == 0;
    };

    CHECK(zn::hook::filePltPatch(dev, ino, "fx_target", (void*)h1, &g_orig[1]));
    CHECK(zn::hook::filePltPatch(dev, ino, "fx_other", (void*)h2, &g_orig[2]));
    CHECK(reinterpret_cast<uintptr_t>(g_orig[1]) == t0 && reinterpret_cast<uintptr_t>(g_orig[2]) == o0);
    CHECK(u.call(1) == 102);     // fx_target(1) = 2, through h1
    CHECK(u.other(1) == 1002);   // fx_other(1) = 2, through h2
    CHECK(!fixtureMapsRestored());  // LSPlt works on a private copy of the GOT page

    fflush(stdout);
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        int bad = 0;
        // The saved originals stay set, as in the loader: a hook function still running
        // returns through them.
        if (!zn::hook::filePltPatch(dev, ino, "fx_target", g_orig[1], nullptr)) bad |= 1;
        if (!zn::hook::filePltPatch(dev, ino, "fx_other", g_orig[2], nullptr)) bad |= 2;
        if (slotValue(st) != t0 || slotValue(so) != o0) bad |= 4;
        if (u.call(1) != 2 || u.other(1) != 2) bad |= 8;
        if (!fixtureMapsRestored()) bad |= 16;
        if (reinterpret_cast<Fn>(g_orig[1])(1) != 2) bad |= 32;
        _exit(bad);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    NOTE("child status=%#x\n", status);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(u.call(1) == 102 && u.other(1) == 1002);  // the spawner itself stays hooked
    CHECK(zn::hook::filePltPatch(dev, ino, "fx_target", g_orig[1], nullptr));
    CHECK(zn::hook::filePltPatch(dev, ino, "fx_other", g_orig[2], nullptr));
    CHECK(slotValue(st) == t0 && slotValue(so) == o0);
    CHECK(fixtureMapsRestored());
}

// KZ40-2: Zygote's maps cache is trimmed to the hooked libraries' lines; LSPlt must still undo
// a hook against the trimmed copy, byte for byte, as restore_plt_hook does in every app.
static void t_maps_trim_unhook() {
    Lib u = openLib(fx("libfx_user_a.so"));
    CHECK(u.call && u.base);
    auto st = slotsOf(u, "fx_target");
    CHECK(st.size() == 1);
    const uintptr_t t0 = slotValue(st);
    dev_t dev = 0;
    ino_t ino = 0;
    CHECK(fileIdAt(u.base, &dev, &ino));
    std::vector<std::tuple<dev_t, ino_t, const char*, void**>> backup;
    backup.emplace_back(dev, ino, "fx_target", &g_orig[1]);
    CHECK(lsplt::RegisterHook(dev, ino, "fx_target", (void*)h1, &g_orig[1]));
    auto maps = lsplt::MapInfo::Scan();
    CHECK(lsplt::CommitHook(maps));
    CHECK(u.call(1) == 102 && slotValue(st) != t0);
    maps = lsplt::MapInfo::Scan();  // the later full rescan (hook_unloader / ZygoteInit)
    const size_t full = maps.size();
    trim_map_infos(maps, backup);
    NOTE("maps %zu -> %zu lines\n", full, maps.size());
    CHECK(!maps.empty() && maps.size() <= 8 && maps.size() * 3 < full);
    for (const auto& m : maps)
        CHECK((m.dev == dev && m.inode == ino) || (m.inode == 0 && (m.perms & PROT_WRITE)));
    CHECK(maps.capacity() == maps.size());
    CHECK(lsplt::RegisterHook(dev, ino, "fx_target", g_orig[1], nullptr));
    CHECK(lsplt::CommitHook(maps, true));
    CHECK(slotValue(st) == t0);
    CHECK(u.call(1) == 2);
}

// The trim rule itself on a made-up map: continuation lines, the readable stack line, everything else out.
static void t_maps_trim_rules() {
    using M = lsplt::MapInfo;
    const uint8_t r = PROT_READ, rw = PROT_READ | PROT_WRITE, rx = PROT_READ | PROT_EXEC;
    std::vector<M> maps = {
            {0x1000, 0x2000, r, true, 0, 7, 11, "/system/lib64/libandroid_runtime.so"},
            {0x2000, 0x3000, rx, true, 0x1000, 7, 11, "/system/lib64/libandroid_runtime.so"},
            {0x3000, 0x4000, rw, true, 0x2000, 7, 11, "/system/lib64/libandroid_runtime.so"},
            {0x4000, 0x5000, rw, true, 0, 0, 0, ""},                      // continuation
            {0x5000, 0x6000, rw, true, 0, 0, 0, "[anon:.bss]"},           // continuation of it
            {0x7000, 0x8000, rw, true, 0, 0, 0, ""},                      // gap: not ours
            {0x8000, 0x9000, r, true, 0, 7, 12, "/system/lib64/libc.so"},
            {0x9000, 0xa000, rw, true, 0x1000, 7, 12, "/system/lib64/libc.so"},
            {0xa000, 0xb000, rw, true, 0, 0, 0, ""},                      // libc's: out
            {0xb000, 0xc000, r, true, 0, 7, 13, "/apex/com.android.art/lib64/libart.so"},
            {0xc000, 0xc800, rw, true, 0, 0, 0, ""},                      // after r--: out
            {0xc800, 0xd000, 0, true, 0, 0, 0, "[anon:stack_and_tls:main]"},   // guard: out
            {0xd000, 0xe000, rw, true, 0, 0, 0, "[anon:stack_and_tls:main]"},
            {0xe000, 0xf000, rw, true, 0, 0, 0, "[anon:stack_and_tls:main]"},  // only the first
            {0xf000, 0x10000, rw, false, 0, 0, 0, "/dev/ashmem/x"},
    };
    std::vector<std::tuple<dev_t, ino_t, const char*, void**>> backup = {
            {7, 11, "fork", nullptr}, {7, 11, "strdup", nullptr}, {7, 13, "pthread_attr_setstacksize", nullptr}};
    trim_map_infos(maps, backup);
    std::vector<uintptr_t> starts;
    for (const auto& m : maps) starts.push_back(m.start);
    const std::vector<uintptr_t> want = {0x1000, 0x2000, 0x3000, 0x4000, 0x5000, 0xb000, 0xd000};
    CHECK(starts == want);
    CHECK(maps.size() == 7 && maps[4].path == "[anon:.bss]" && maps[6].path == "[anon:stack_and_tls:main]");
    std::vector<std::tuple<dev_t, ino_t, const char*, void**>> none;
    trim_map_infos(maps, none);
    CHECK(maps.size() == 1 && maps[0].start == 0xd000);
}

// S2 the inline fallback of the same cleanup: hooked in the "spawner", unhooked in the
// forked child with the hook function as the caller. With the patch refused in the child
// (an app domain without execmod) nothing is written and nothing faults.
static void t_spawner_inline_cleanup(bool refused) {
    uint8_t* t = codeTarget();
    void* o = nullptr;
    CHECK(zn::hook::inlineHook(t, (void*)ih1, &o));
    CHECK(isDetour(t));
    fflush(stdout);
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        g_fail_exec_mprotect = refused;
        const bool ok = zn::hook::inlineUnhook(t, (void*)ih1);
        g_fail_exec_mprotect = false;
        int bad = 0;
        if (ok == refused) bad |= 1;
        if (refused ? !isDetour(t) : !isOriginal(t)) bad |= 2;
        if (o == nullptr) bad |= 4;  // the saved original is left alone
        _exit(bad);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    NOTE("child status=%#x\n", status);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(isDetour(t));  // the parent's own hook is untouched
    CHECK(zn::hook::inlineUnhook(t, (void*)ih1));
    CHECK(isOriginal(t));
}

// ZNNext 79b66cd / bf59686: a misaligned original slot is refused before anything is written,
// and a caller that owns no handler on a target cannot take another module's hook off.
static void t_api_guards() {
    Lib u = openLib(fx("libfx_user_a.so"));
    alignas(void*) unsigned char raw[2 * sizeof(void*)] = {};
    void** bad = reinterpret_cast<void**>(raw + 1);
    CHECK(!zn::hook::pltHook((void*)u.base, "fx_target", (void*)h1, bad));
    CHECK(!zn::hook::hasActiveHooks());
    CHECK(u.call(1) == 2);
    uint8_t* t = codeTarget();
    void* o = nullptr;
    CHECK(zn::hook::inlineHook(t, (void*)ih1, &o));
    CHECK(!zn::hook::inlineUnhook(t, (void*)u.call));  // the fixture library owns no hook here
    CHECK(isDetour(t));
    CHECK(zn::hook::inlineUnhook(t, (void*)ih1));
    CHECK(isOriginal(t));
}

// Which engine each config.prop selects: the shared reader behind initPltEngineFromConfig().
static void t_engine_config() {
    const struct {
        const char* text;
        PltEngine want;
    } cases[] = {
        {nullptr, PltEngine::kYukiPlt},  // no config.prop
        {"\n", PltEngine::kYukiPlt},
        {"anonymous_memory=1\ncustom_linker=1\n", PltEngine::kYukiPlt},
        {"plt_engine=lsplt\n", PltEngine::kLsplt},
        {"plt_engine=lsplt", PltEngine::kLsplt},  // last line without a newline
        {"plt_engine=bytehook\r\n", PltEngine::kByteHook},
        {"plt_engine=yukiplt\n", PltEngine::kYukiPlt},
        {"custom_linker=1\nplt_engine=lsplt \t\nplt_engine=bytehook\n", PltEngine::kLsplt},
        // The first line that names an engine decides.
        {"plt_engine=bytehook\nplt_engine=lsplt\n", PltEngine::kByteHook},
        {"plt_engine=yukiplt\nplt_engine=lsplt\n", PltEngine::kYukiPlt},
        {"plt_engine=nonsense\nplt_engine=lsplt\n", PltEngine::kLsplt},
        // Only whole lines count.
        {" plt_engine=lsplt\n", PltEngine::kYukiPlt},
        {"plt_engine=lsplt2\n", PltEngine::kYukiPlt},
        {"#plt_engine=lsplt\n", PltEngine::kYukiPlt},
        {"plt_engine=\n", PltEngine::kYukiPlt},
    };
    for (const auto& c : cases) {
        g_config_text = c.text;
        // Start from the engine the file must not leave selected.
        zn::hook::setPltEngine(c.want == PltEngine::kLsplt ? PltEngine::kYukiPlt : PltEngine::kLsplt);
        zn::hook::initPltEngineFromConfig();
        if (zn::hook::getPltEngine() != c.want) {
            fprintf(stderr, "    config %s\n", c.text ? c.text : "(absent)");
        }
        CHECK(zn::hook::getPltEngine() == c.want);
    }
    // The feature toggles (clean.cpp) ask the same reader: one line, or two in one pass.
    static const char* const kToggles[] = {"anonymous_memory=1", "custom_linker=1"};
    const char* one = "custom_linker=1";
    g_config_text = nullptr;
    CHECK(config_prop::scan(kToggles, 2, false) == 0);
    CHECK(config_prop::scan(&one, 1, true) == 0);
    g_config_text = "custom_linker=0\nanonymous_memory=1\n";
    CHECK(config_prop::scan(kToggles, 2, false) == 1u);
    CHECK(config_prop::scan(&one, 1, true) == 0);
    g_config_text = "plt_engine=lsplt\ncustom_linker=1\r\nanonymous_memory=1\n";
    CHECK(config_prop::scan(kToggles, 2, false) == 3u);
    CHECK(config_prop::scan(kToggles, 2, true) == 2u);
    CHECK(config_prop::scan(&one, 1, true) == 1u);
    g_config_text = "custom_linker=10\nxcustom_linker=1\n";
    CHECK(config_prop::scan(kToggles, 2, false) == 0);
    g_config_text = nullptr;
}

struct Test {
    std::string name;
    std::function<void()> fn;
};

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixture-dir> [filter]\n", argv[0]);
        return 2;
    }
    g_fx = argv[1];
    const char* filter = argc > 2 ? argv[2] : nullptr;
    std::vector<Test> tests;
    for (PltEngine e : {PltEngine::kYukiPlt, PltEngine::kLsplt}) {
        const std::string n = engineName(e);
        tests.push_back({"jmprel_chain/" + n, [e] { t_jmprel_chain(e); }});
        tests.push_back({"globdat/" + n, [e] { t_globdat(e); }});
        tests.push_back({"two_ways/" + n, [e] { t_two_ways(e); }});
        tests.push_back({"aps2/" + n, [e] { t_aps2(e); }});
        tests.push_back({"missing_symbol/" + n, [e] { t_missing_symbol(e); }});
        tests.push_back({"two_files/" + n, [e] { t_two_files(e); }});
        tests.push_back({"duplicate/" + n, [e] { t_duplicate(e); }});
        tests.push_back({"anonymous_image/" + n, [e] { t_anonymous_image(e); }});
        tests.push_back({"original_before_got/" + n, [e] { t_original_published_before_got(e); }});
        tests.push_back({"pending_request_leak/" + n, [e] { t_pending_request_leak(e); }});
        tests.push_back({"container_identity/" + n, [e] { t_container_identity(e); }});
        tests.push_back({"dlclose_reload/" + n, [e] { t_dlclose_reload(e); }});
        tests.push_back({"concurrency/" + n, [e] { t_concurrency(e); }});
        tests.push_back({"fork/" + n, [e] { t_fork(e); }});
        tests.push_back({"no_execmem/" + n, [e] { t_no_execmem(e); }});
        tests.push_back({"mprotect_write_fault/" + n, [e] { t_mprotect_write_fault(e); }});
        tests.push_back({"cost/" + n, [e] { t_cost(e); }});
        tests.push_back({"residual/" + n, [e] { t_residual(e); }});
        tests.push_back({"lifecycle_stub/" + n, [e] { t_lifecycle(e, false); }});
        tests.push_back({"lifecycle_noexec/" + n, [e] { t_lifecycle(e, true); }});
        tests.push_back({"lazy_single/" + n, [e] { t_lazy_single(e); }});
        tests.push_back({"lazy_upgrade/" + n, [e] { t_lazy_upgrade(e, "libfx_user_a.so"); }});
        tests.push_back({"lazy_upgrade_globdat/" + n, [e] { t_lazy_upgrade(e, "libfx_noplt.so"); }});
        tests.push_back({"lazy_orders/" + n, [e] { t_lazy_orders(e); }});
    }
    // Engine-independent: inline hooks (Dobby stand-in) and the spawner cleanup (LSPlt).
    tests.push_back({"lazy_upgrade_refused/yukiplt", [] { t_lazy_upgrade_refused(); }});
    tests.push_back({"direct_chain/yukiplt", [] { t_direct_chain_yuki(false); }});
    tests.push_back({"direct_chain_concurrency/yukiplt", [] { t_direct_chain_yuki(true); }});
    tests.push_back({"bytehook_direct_chain/standin", [] { t_bytehook_direct_chain(); }});
    tests.push_back({"bytehook_nomatch/standin", [] { t_bytehook_nomatch(); }});
    tests.push_back({"restore_every_slot/lsplt", [] { t_lsplt_restore_multi(); }});
    tests.push_back({"bytehook_eager/standin", [] { t_bytehook_eager(true); }});
    tests.push_back({"bytehook_eager/unavailable", [] { t_bytehook_eager(false); }});
    tests.push_back({"engine_config/reader", [] { t_engine_config(); }});
    tests.push_back({"inline_basic/shim", [] { t_inline_basic(); }});
    tests.push_back({"inline_refused/stub", [] { t_inline_refused(false); }});
    tests.push_back({"inline_refused/direct", [] { t_inline_refused(true); }});
    tests.push_back({"inline_unhook_refused/shim", [] { t_inline_unhook_refused(); }});
    tests.push_back({"spawner_plt_cleanup/lsplt", [] { t_spawner_plt_cleanup(); }});
    tests.push_back({"spawner_inline_cleanup/ok", [] { t_spawner_inline_cleanup(false); }});
    tests.push_back({"spawner_inline_cleanup/refused", [] { t_spawner_inline_cleanup(true); }});
    tests.push_back({"api_guards", t_api_guards});
    tests.push_back({"maps_trim_unhook/lsplt", t_maps_trim_unhook});
    tests.push_back({"maps_trim_rules", t_maps_trim_rules});
    std::vector<std::string> names;
    for (const auto& t : tests) names.push_back(t.name);

    // Known engine limitation, not a zn_hook defect: LSPlt's first patch of a GOT page
    // moves the page away and the private copy in with two mremap() calls; a thread
    // that loads the GOT in between faults (see the PatchPLTEntry comment in lsplt.cc).
    auto xfail = [](const std::string& n) { return n == "concurrency/lsplt"; };
    int pass = 0, fail = 0, xfails = 0;
    for (size_t i = 0; i < tests.size(); ++i) {
        if (filter && names[i].find(filter) == std::string::npos) continue;
        fflush(stdout);
        fflush(stderr);
        pid_t pid = fork();
        if (pid == 0) {
            alarm(60);
            struct sigaction sa{};
            sa.sa_sigaction = onSegv;
            sa.sa_flags = SA_SIGINFO;
            sigaction(SIGSEGV, &sa, nullptr);
            sigaction(SIGBUS, &sa, nullptr);
            tests[i].fn();
            fflush(stdout);
            fflush(stderr);
            _exit(g_failures == 0 ? 0 : 1);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
            printf("RESULT %-32s PASS%s\n", names[i].c_str(), xfail(names[i]) ? " (XPASS)" : "");
            ++pass;
        } else if (xfail(names[i])) {
            printf("RESULT %-32s XFAIL (LSPlt mremap window) status=%#x\n", names[i].c_str(), st);
            ++xfails;
        } else if (WIFSIGNALED(st)) {
            printf("RESULT %-32s CRASH signal=%d\n", names[i].c_str(), WTERMSIG(st));
            ++fail;
        } else {
            printf("RESULT %-32s FAIL exit=%d\n", names[i].c_str(), WEXITSTATUS(st));
            ++fail;
        }
        fflush(stdout);
    }
    printf("SUMMARY pass=%d fail=%d xfail=%d\n", pass, fail, xfails);
    return fail == 0 ? 0 : 1;
}
