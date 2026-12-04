// KriZygisk BTI probe (arm64 only). It is not part of the KriZygisk module and installs nothing.
//
// The question it answers on a real phone: does an inline hook made with the pinned Dobby (the
// engine behind the ZN API inlineHook) survive on pages the linker mapped with PROT_BTI? Dobby
// overwrites the function's first instruction, which may be the landing pad (bti c / paciasp),
// and it jumps back into the middle of the function with "br x17". On a BTI-guarded page both
// raise a Branch Target exception (SIGILL). A second variant applies the fix this repository
// would ship if the answer is "crashes": keep a landing pad at the entry, hook the next
// instruction, run a relocated paciasp in a thunk, and return with "ret x17", which the BTI
// check does not cover.
//
// Every hook runs in a forked child, so a crash only ends that child. Output is plain text:
// CPU features, whether libc text is BTI-guarded, and per function: ok / SIGILL / ... for the
// stock Dobby hook and for the fixed variant. No identifiers of the phone are printed.

#include <android/api-level.h>
#include <dlfcn.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>

#include "dobby.h"

#ifndef HWCAP2_BTI
#define HWCAP2_BTI (1UL << 17)
#endif
#ifndef HWCAP_PACA
#define HWCAP_PACA (1UL << 30)
#endif
#ifndef PR_GET_SHADOW_STACK_STATUS
#define PR_GET_SHADOW_STACK_STATUS 74
#endif

namespace {

constexpr uint32_t kBtiC = 0xd503245fu, kBtiJ = 0xd503249fu, kBtiJC = 0xd50324dfu;
constexpr uint32_t kPacia = 0xd503233fu, kPacib = 0xd503237fu;
constexpr uint32_t kBrX17 = 0xd61f0220u, kRetX17 = 0xd65f0220u;

bool is_bti(uint32_t w) { return w == kBtiC || w == kBtiJ || w == kBtiJC; }
bool is_pac(uint32_t w) { return w == kPacia || w == kPacib; }

const char* kind(uint32_t w) {
    if (w == kBtiC) return "bti c";
    if (w == kBtiJ) return "bti j";
    if (w == kBtiJC) return "bti jc";
    if (w == kPacia) return "paciasp";
    if (w == kPacib) return "pacibsp";
    return "other";
}

// "bt" in VmFlags of the mapping that holds addr: the kernel enforces BTI there.
const char* guarded(uintptr_t addr) {
    FILE* f = fopen("/proc/self/smaps", "re");
    if (!f) return "unknown";
    char line[512];
    bool in = false;
    const char* res = "unknown";
    while (fgets(line, sizeof(line), f)) {
        unsigned long lo, hi;
        if (sscanf(line, "%lx-%lx ", &lo, &hi) == 2) {
            in = addr >= lo && addr < hi;
            continue;
        }
        if (in && strncmp(line, "VmFlags:", 8) == 0) {
            res = strstr(line, " bt") ? "yes" : "no";
            break;
        }
    }
    fclose(f);
    return res;
}

// One target per prototype, so the replacement can call the original with the real arguments.
volatile int g_calls;
size_t (*o_strlen)(const char*);
char* (*o_strdup)(const char*);
int (*o_fstat)(int, struct stat*);
int (*o_atoi)(const char*);
FILE* (*o_fopen)(const char*, const char*);
int (*o_setenv)(const char*, const char*, int);

size_t h_strlen(const char* s) { g_calls++; return o_strlen(s); }
char* h_strdup(const char* s) { g_calls++; return o_strdup(s); }
int h_fstat(int fd, struct stat* st) { g_calls++; return o_fstat(fd, st); }
int h_atoi(const char* s) { g_calls++; return o_atoi(s); }
FILE* h_fopen(const char* p, const char* m) { g_calls++; return o_fopen(p, m); }
int h_setenv(const char* n, const char* v, int o) { g_calls++; return o_setenv(n, v, o); }

struct Target {
    const char* name;
    void* repl;
    void** orig;
    bool (*run)(void* fn);  // calls fn through a pointer (an indirect branch, as PLT and callbacks do)
};

bool r_strlen(void* fn) { return reinterpret_cast<size_t (*)(const char*)>(fn)("probe") == 5; }
bool r_strdup(void* fn) {
    char* p = reinterpret_cast<char* (*)(const char*)>(fn)("probe");
    bool ok = p && strcmp(p, "probe") == 0;
    free(p);
    return ok;
}
bool r_fstat(void* fn) {
    struct stat st;
    reinterpret_cast<int (*)(int, struct stat*)>(fn)(1, &st);  // any answer will do: it ran
    return true;
}
bool r_atoi(void* fn) { return reinterpret_cast<int (*)(const char*)>(fn)("42") == 42; }
bool r_fopen(void* fn) {
    FILE* f = reinterpret_cast<FILE* (*)(const char*, const char*)>(fn)("/proc/self/stat", "re");
    if (f) fclose(f);
    return f != nullptr;
}
bool r_setenv(void* fn) {
    return reinterpret_cast<int (*)(const char*, const char*, int)>(fn)("KZ_BTI_PROBE", "1", 1) == 0;
}

const Target kTargets[] = {
    {"strlen", (void*)h_strlen, (void**)&o_strlen, r_strlen},
    {"strdup", (void*)h_strdup, (void**)&o_strdup, r_strdup},
    {"fstat", (void*)h_fstat, (void**)&o_fstat, r_fstat},
    {"atoi", (void*)h_atoi, (void**)&o_atoi, r_atoi},
    {"fopen", (void*)h_fopen, (void**)&o_fopen, r_fopen},
    {"setenv", (void*)h_setenv, (void**)&o_setenv, r_setenv},
};

bool patch_word(void* at, uint32_t w) {
    return DobbyCodePatch(at, reinterpret_cast<uint8_t*>(&w), 4) == 0;
}

// Turn each literal "ldr x17; br x17" of the trampoline into "ldr x17; ret x17", up to and
// including the jump back to the hooked function (its literal points just past from).
int retify(void* tramp, uintptr_t from) {
    auto* w = static_cast<uint32_t*>(tramp);
    int n = 0;
    for (int i = 1; i < 64; i++) {
        if (w[i] != kBrX17 || (w[i - 1] & 0xff00001fu) != 0x58000011u) continue;
        int32_t imm19 = static_cast<int32_t>((w[i - 1] >> 5) & 0x7ffff) << 13 >> 13;
        uintptr_t lit = *reinterpret_cast<uint64_t*>(reinterpret_cast<uintptr_t>(&w[i - 1]) + imm19 * 4);
        if (!patch_word(&w[i], kRetX17)) return -1;
        n++;
        if (lit > from && lit <= from + 48) return n;
    }
    return -n - 100;  // the jump back was not found
}

// paciasp/pacibsp moved off the entry: the original path runs it first, then the trampoline.
void* pac_thunk(uint32_t pac, void* tramp) {
    auto* p = static_cast<uint32_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (p == MAP_FAILED) return nullptr;
    p[0] = pac;
    p[1] = 0x58000070u;  // ldr x16, #12 (the literal at +16)
    p[2] = 0xd61f0200u;  // br x16
    p[3] = 0xd503201fu;  // nop
    *reinterpret_cast<uint64_t*>(&p[4]) = reinterpret_cast<uint64_t>(tramp);
    __builtin___clear_cache(reinterpret_cast<char*>(p), reinterpret_cast<char*>(p + 6));
    if (mprotect(p, 4096, PROT_READ | PROT_EXEC) != 0) return nullptr;
    return p;
}

// Child body. 0 ok, 3 hook refused, 4 wrong result, 5 fixed-variant setup failed.
int child(const Target& t, void* fn, bool fixed) {
    alarm(5);
    uint32_t w0 = *static_cast<uint32_t*>(fn);
    if (!fixed) {
        if (DobbyHook(fn, (dobby_dummy_func_t)t.repl, (dobby_dummy_func_t*)t.orig) != 0) return 3;
    } else {
        bool land = is_bti(w0) || is_pac(w0);
        void* at = static_cast<char*>(fn) + (land ? 4 : 0);
        void* tramp = nullptr;
        if (DobbyHook(at, (dobby_dummy_func_t)t.repl, (dobby_dummy_func_t*)&tramp) != 0) return 3;
        if (retify(tramp, reinterpret_cast<uintptr_t>(at)) <= 0) return 5;
        *t.orig = tramp;
        if (is_pac(w0)) {
            void* th = pac_thunk(w0, tramp);
            if (!th || !patch_word(fn, kBtiJC)) return 5;
            *t.orig = th;
        }
    }
    g_calls = 0;
    if (!t.run(fn) || g_calls != 1) return 4;
    return 0;
}

const char* verdict(int st) {
    static char buf[32];
    if (WIFSIGNALED(st)) {
        switch (WTERMSIG(st)) {
            case SIGILL: return "SIGILL";
            case SIGSEGV: return "SIGSEGV";
            case SIGBUS: return "SIGBUS";
            case SIGALRM: return "hang";
        }
        snprintf(buf, sizeof(buf), "signal %d", WTERMSIG(st));
        return buf;
    }
    switch (WEXITSTATUS(st)) {
        case 0: return "ok";
        case 3: return "hook refused";
        case 4: return "wrong result";
        case 5: return "fix setup failed";
    }
    snprintf(buf, sizeof(buf), "exit %d", WEXITSTATUS(st));
    return buf;
}

const char* run_one(const Target& t, void* fn, bool fixed) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) _exit(child(t, fn, fixed));
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid) return "fork failed";
    return verdict(st);
}

}  // namespace

int main() {
#if !defined(__aarch64__)
    puts("KriZygisk BTI probe: arm64 only");
    return 0;
#else
    unsigned long hw = getauxval(AT_HWCAP), hw2 = getauxval(AT_HWCAP2);
    unsigned long gcs = 0;
    bool gcs_known = prctl(PR_GET_SHADOW_STACK_STATUS, &gcs, 0, 0, 0) == 0;
    printf("KriZygisk BTI probe 1\n");
    printf("cpu bti: %s\n", (hw2 & HWCAP2_BTI) ? "yes" : "no");
    printf("cpu pac: %s\n", (hw & HWCAP_PACA) ? "yes" : "no");
    printf("shadow stack: %s\n", !gcs_known ? "not supported" : (gcs & 1) ? "on" : "off");
    printf("android api: %d\n", android_get_device_api_level());
    int bad_stock = 0, bad_fixed = 0, guarded_n = 0;
    for (const Target& t : kTargets) {
        void* fn = dlsym(RTLD_DEFAULT, t.name);
        if (!fn) {
            printf("%-7s not found\n", t.name);
            continue;
        }
        uint32_t w0 = *static_cast<uint32_t*>(fn);
        const char* g = guarded(reinterpret_cast<uintptr_t>(fn));
        if (strcmp(g, "yes") == 0) guarded_n++;
        const char* a = run_one(t, fn, false);
        if (strcmp(a, "ok") != 0) bad_stock++;
        char b[48];
        snprintf(b, sizeof(b), "%s", run_one(t, fn, true));
        if (strcmp(b, "ok") != 0) bad_fixed++;
        printf("%-7s entry=%-7s guarded=%-7s stock=%-13s fixed=%s\n", t.name, kind(w0), g, a, b);
    }
    const char* v;
    if (bad_stock == 0 && bad_fixed == 0)
        v = guarded_n ? "stock hooks work on guarded pages: no port needed" : "libc is not BTI-guarded here: no port needed";
    else if (bad_fixed == 0)
        v = "stock hooks crash, the fixed variant works: port it";
    else if (bad_stock == 0)
        v = "the fixed variant fails where stock works: keep stock, send this output";
    else
        v = "both fail: send this output";
    printf("verdict: %s\n", v);
    return 0;
#endif
}
