// Host test for the module-callback boundary (loader/src/injector/module_boundary.cpp) and the
// program headers libzygisk reports to a module's unwinder (UnwindOnlyPhdrs, linker/interpose.hpp).
// Built like libzygisk: no exceptions and no unwind tables here, only the boundary has them.
#include <dlfcn.h>
#include <link.h>
#include <stdio.h>
#include <string.h>

#include <exception>

#include "../../src/injector/module_boundary.hpp"
#include "../../src/linker/interpose.hpp"

static int g_bad = 0;
#define CHECK(c, ...)                                                                              \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            printf("FAIL %s:%d ", __FILE__, __LINE__);                                             \
            printf(__VA_ARGS__);                                                                   \
            printf("\n");                                                                          \
            ++g_bad;                                                                               \
        }                                                                                          \
    } while (0)

using Cb = void (*)(void *, void *);

static void module_case(const char *path) {
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    CHECK(h != nullptr, "dlopen %s: %s", path, dlerror());
    if (h == nullptr) return;
    auto ok = reinterpret_cast<Cb>(dlsym(h, "cb_ok"));
    auto thr = reinterpret_cast<Cb>(dlsym(h, "cb_throw_int"));
    auto err = reinterpret_cast<Cb>(dlsym(h, "cb_throw_error"));
    auto one = reinterpret_cast<Cb>(dlsym(h, "cb_one_arg"));
    int n = 0;
    CHECK(kz_call_module(ok, &n, nullptr) && n == 1, "%s: a returning callback", path);
    // Many times: every caught exception must be freed (the leak check of the ASan build).
    for (int i = 0; i < 1000; i++) {
        CHECK(!kz_call_module(thr, &n, nullptr), "%s: throw int not reported", path);
        CHECK(!kz_call_module(err, nullptr, nullptr), "%s: runtime_error not reported", path);
    }
    CHECK(n == 1001, "%s: the throwing callback ran %d times", path, n - 1);
    CHECK(kz_call_module(one, &n, nullptr), "%s: one-argument callback", path);
    CHECK(!kz_call_module(one, nullptr, nullptr), "%s: one-argument throw", path);
    // Our runtime's count stays sane whichever runtime threw.
    CHECK(std::uncaught_exceptions() == 0, "%s: uncaught_exceptions %d", path,
          std::uncaught_exceptions());
    printf("ok %s\n", path);
}

struct Main {
    uintptr_t addr = 0;
    bool found = false;
};

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) module_case(argv[i]);

    // UnwindOnlyPhdrs on this executable, against what the system loader reports for it.
    extern const ElfW(Ehdr) __ehdr_start;
    ElfW(Phdr) ph[8];
    uintptr_t bias = 1;
    const size_t n = linker::UnwindOnlyPhdrs(&__ehdr_start, ph, 8, &bias);
    Main m;
    dl_iterate_phdr(
        [](dl_phdr_info *info, size_t, void *data) {
            auto *mm = static_cast<Main *>(data);
            for (int i = 0; i < info->dlpi_phnum; i++) {
                if (info->dlpi_phdr[i].p_type == PT_PHDR || info->dlpi_phdr[i].p_type == PT_LOAD) {
                    mm->addr = info->dlpi_addr;
                    mm->found = true;
                    return 1;  // the first object is the executable
                }
            }
            return 0;
        },
        &m);
    CHECK(m.found && bias == m.addr, "bias %#lx, loader %#lx", (unsigned long) bias,
          (unsigned long) m.addr);
    bool eh = false, code = false;
    const auto pc = reinterpret_cast<uintptr_t>(&kz_call_module);
    for (size_t i = 0; i < n; i++) {
        CHECK(ph[i].p_type == PT_LOAD || ph[i].p_type == PT_GNU_EH_FRAME, "kept type %u",
              (unsigned) ph[i].p_type);
        if (ph[i].p_type == PT_GNU_EH_FRAME) eh = true;
        if (ph[i].p_type == PT_LOAD && pc >= bias + ph[i].p_vaddr &&
            pc - (bias + ph[i].p_vaddr) < ph[i].p_memsz)
            code = true;
    }
    CHECK(eh && code, "eh_frame_hdr %d, boundary inside a PT_LOAD %d", eh, code);
    // A full array keeps to its capacity.
    CHECK(linker::UnwindOnlyPhdrs(&__ehdr_start, ph, 1, &bias) == 1, "capacity");
    printf("RESULT bad=%d\n", g_bad);
    return g_bad != 0;
}
