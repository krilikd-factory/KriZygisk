// Host test for the two in-tree ELF symbol resolvers of libzygisk:
//   ElfParser::ElfImage (common/elf_parser.cpp: linker and libc private symbols, solist/atexit)
//   znn::ElfImage      (common/elf_util.cpp: the ZN symbol resolver, with .gnu_debugdata)
// It prints one transcript line per query; run.sh builds it against the current sources and
// against a reference revision and requires the same transcript (see run.sh for the one
// documented exception, lines tagged AMBIG).
//
//   t <fixture-dir> <lib>...    each <lib> is a file name in <fixture-dir>, or an absolute path
//                               of a system library already loaded in this process ("sys:")
#include <android/log.h>
#include <dlfcn.h>
#include <link.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <string_view>

#include "elf_parser.hpp"
#include "elf_util.h"

extern "C" int __android_log_vprint(int, const char*, const char*, va_list) { return 0; }
extern "C" int __android_log_print(int, const char*, const char*, ...) { return 0; }

static int g_bad = 0;
#define CHECK(c, ...)                                                    \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("FAIL %s:%d ", __FILE__, __LINE__);                   \
            printf(__VA_ARGS__);                                         \
            printf("\n");                                                \
            ++g_bad;                                                     \
        }                                                                \
    } while (0)

struct Found {
    const char* want;
    uintptr_t base = 0;
    std::string path;
};

static uintptr_t loadBias(const char* name, std::string* path) {
    Found f{name, 0, {}};
    dl_iterate_phdr(
        [](dl_phdr_info* info, size_t, void* data) -> int {
            auto* f = static_cast<Found*>(data);
            if (info->dlpi_name == nullptr) return 0;
            const char* slash = strrchr(info->dlpi_name, '/');
            const char* base = slash ? slash + 1 : info->dlpi_name;
            if (strcmp(base, f->want) != 0) return 0;
            f->base = info->dlpi_addr;
            f->path = info->dlpi_name;
            return 1;
        },
        &f);
    if (path) *path = f.path;
    return f.base;
}

static const char* const kNames[] = {
    "fx_export_func", "fx_export_data", "fx_local_func", "fx_local_counter", "fx_dup",
    "fx_alias",       "fx_alias_target", "fx_nosize",    "fx_local_b",       "puts",
    "_ZL9fx_unique.llvm.1", "fx_local_nosize", "fx_local_notype", "fx_missing", "",
};
// Prefixes with one match in .symtab, and with several (fx_alias: fx_alias, fx_alias_target;
// fx_dup: fx_dup twice, fx_dup_a, fx_dup_b; _ZL8fx_ambig: .a and .b).
static const char* const kPrefixes[] = {"_ZL9fx_unique", "fx_local_f", "fx_keep_unique", "fx_local_no", "zz_none"};
static const char* const kAmbiguous[] = {"_ZL8fx_ambig", "fx_dup", "fx_alias"};

// FNV-1a over a symbol list, so a large system library fits on one line.
struct Digest {
    uint64_t h = 1469598103934665603ULL;
    size_t n = 0;
    void add(const void* p, size_t len) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < len; ++i) h = (h ^ b[i]) * 1099511628211ULL;
    }
};

static void testElfParser(const char* label, const char* soname, uintptr_t bias, void* handle,
                         bool fixture) {
    ElfParser::ElfImage img(soname);
    printf("%s ElfParser valid=%d\n", label, img.isValid());
    if (!img.isValid()) return;
    if (fixture) {
        for (const char* n : kNames) {
            const uintptr_t a = img.findSymbolAddress(n);
            printf("%s ElfParser find %s -> %s%lx\n", label, n, a ? "+" : "", a ? (unsigned long)(a - bias) : 0UL);
            void* d = *n ? dlsym(handle, n) : nullptr;
            if (a != 0 && d != nullptr && strncmp(n, "fx_", 3) == 0 && strcmp(n, "fx_nosize") != 0)
                CHECK(a == (uintptr_t)d, "%s %s: ElfParser %#lx, dlsym %p", label, n, (unsigned long)a, d);
        }
        for (const char* p : kPrefixes) {
            const std::string_view s = img.findSymbolNameByPrefix(p);
            printf("%s ElfParser prefix %s -> '%.*s'\n", label, p, (int)s.size(), s.data());
        }
        for (const char* p : kAmbiguous) {
            const std::string_view s = img.findSymbolNameByPrefix(p);
            printf("AMBIG %s ElfParser prefix %s -> '%.*s'\n", label, p, (int)s.size(), s.data());
        }
    } else {
        // A system library: exported functions through the hash tables, against dlsym.
        for (const char* n : {"malloc", "free", "memcpy", "strlen", "dl_iterate_phdr", "fopen"}) {
            const uintptr_t a = img.findSymbolAddress(n);
            void* d = dlsym(RTLD_DEFAULT, n);
            printf("%s ElfParser find %s -> %s\n", label, n, a == 0 ? "0" : a == (uintptr_t)d ? "dlsym" : "other");
        }
    }
}

static void dumpZnn(const char* label, const znn::ElfImage& img, uintptr_t bias, bool fixture) {
    printf("%s znn valid=%d\n", label, img.valid());
    if (!img.valid()) return;
    if (fixture) {
        for (const char* n : kNames) {
            const znn::SymbolInfo* s = img.lookup(n, false);
            size_t sz = 0;
            const uintptr_t r = img.runtimeLookup(n, &sz);
            printf("%s znn lookup %s -> %s%lx/%zu runtime %s%lx/%zu\n", label, n, s ? "+" : "",
                   s ? (unsigned long)(s->addr - bias) : 0UL, s ? s->size : 0, r ? "+" : "",
                   r ? (unsigned long)(r - bias) : 0UL, sz);
        }
        for (const char* p : kPrefixes) {
            const znn::SymbolInfo* s = img.lookup(p, true);
            printf("%s znn prefix %s -> '%s'\n", label, p, s ? s->name.c_str() : "");
        }
        for (const char* p : kAmbiguous) {
            const znn::SymbolInfo* s = img.lookup(p, true);
            printf("%s znn prefix %s -> '%s'\n", label, p, s ? s->name.c_str() : "");
        }
        size_t i = 0;
        img.forEach([&](const char* name, uintptr_t addr, size_t size) {
            printf("%s znn sym[%zu] %s +%lx/%zu\n", label, i++, name, (unsigned long)(addr - bias), size);
            return true;
        });
        // Stopping early stops the walk.
        size_t seen = 0;
        img.forEach([&](const char*, uintptr_t, size_t) { return ++seen < 2; });
        printf("%s znn forEach-stop %zu\n", label, seen);
    } else {
        Digest d;
        img.forEach([&](const char* name, uintptr_t addr, size_t size) {
            d.add(name, strlen(name) + 1);
            const uintptr_t off = addr - bias;
            d.add(&off, sizeof(off));
            d.add(&size, sizeof(size));
            ++d.n;
            return true;
        });
        printf("%s znn symbols %zu digest %016llx\n", label, d.n, (unsigned long long)d.h);
        CHECK(d.n > 0, "%s: no symbols", label);
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <fixture-dir> <lib>...\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        const bool sys = arg.rfind("sys:", 0) == 0;
        // name[@copy]: resolve against the loaded image of `name`, but parse the file `copy`
        // (a damaged copy of it).
        std::string copy;
        if (size_t at = arg.find('@'); at != std::string::npos) {
            copy = arg.substr(at + 1);
            arg.resize(at);
        }
        const std::string name = sys ? arg.substr(4) : arg;
        const char* label = argv[i];
        void* handle = sys ? RTLD_DEFAULT : dlopen((dir + "/" + name).c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!sys && handle == nullptr) {
            printf("%s dlopen failed: %s\n", label, dlerror());
            ++g_bad;
            continue;
        }
        std::string path;
        const uintptr_t bias = loadBias(name.c_str(), &path);
        CHECK(bias != 0, "%s: not loaded", label);
        if (!copy.empty()) {
            znn::ElfImage img(dir + "/" + copy, bias);
            dumpZnn(label, img, bias, !sys);
            continue;
        }
        testElfParser(label, name.c_str(), bias, handle, !sys);
        {
            znn::ElfImage img(path, bias);  // the path and bias the caller knows (ZN API)
            dumpZnn(label, img, bias, !sys);
        }
        {
            znn::ElfImage img(name, 0);  // a bare file name: path and base from /proc/self/maps
            printf("%s znn by-name base-ok=%d path-ok=%d\n", label, img.base() == bias, img.path() == path);
            if (!sys) {
                const znn::SymbolInfo* s = img.lookup("fx_local_func", false);
                printf("%s znn by-name fx_local_func -> %s%lx\n", label, s ? "+" : "",
                       s ? (unsigned long)(s->addr - bias) : 0UL);
            }
        }
    }
    printf("RESULT bad=%d\n", g_bad);
    return g_bad != 0;
}
