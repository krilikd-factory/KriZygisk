// ProtectedDataGuard (include/solist.hpp) against fake linkers: with an exported destructor
// (17 QPR2), with the destructor inlined away (17 QPR3 / 18: rebuilt from ref_count_ and
// protect_data), and with neither (setup must refuse). Nested guards unprotect once, protect
// back to PROT_READ only when the last one goes.
#include <dlfcn.h>
#include <stdio.h>
#include <sys/mman.h>

#include "solist.hpp"

static int fails = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, name); \
            fails++;                                                     \
        }                                                                \
    } while (0)

static void run(const char *dir, const char *name, bool expect_setup) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    CHECK(h != nullptr);
    if (!h) return;
    ElfParser::ElfImage img(name);
    bool ok = Linker::ProtectedDataGuard::setup(img);
    CHECK(ok == expect_setup);
    if (!ok || !expect_setup) return;
    auto *prot = static_cast<int *>(dlsym(h, "fake_last_prot"));
    auto *calls = static_cast<int *>(dlsym(h, "fake_prot_calls"));
    auto *ref = static_cast<size_t *>(dlsym(h, "__dl__ZN18ProtectedDataGuard10ref_count_E"));
    CHECK(prot && calls && ref);
    if (!prot || !calls || !ref) return;
    {
        Linker::ProtectedDataGuard g;
        CHECK(*ref == 1 && *prot == (PROT_READ | PROT_WRITE) && *calls == 1);
        {
            Linker::ProtectedDataGuard g2;
            CHECK(*ref == 2 && *calls == 1);
        }
        CHECK(*ref == 1 && *prot == (PROT_READ | PROT_WRITE) && *calls == 1);
    }
    CHECK(*ref == 0 && *prot == PROT_READ && *calls == 2);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    run(dir, "libfake_linker_dtor.so", true);
    run(dir, "libfake_linker_inlined.so", true);
    run(dir, "libfake_linker_noref.so", false);
    if (fails) return 1;
    printf("linker_guard_host: ok\n");
    return 0;
}
