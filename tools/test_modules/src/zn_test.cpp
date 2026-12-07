// KriZygisk test module (Zygisk Next API): inline and PLT hooks inside Zygote.
// Not shipped; see zygisk_test.cpp. Loaded into Zygote through zn_modules.txt; logs (tag
// KZTest, process zygote64):
//   zn-inline ok|FAIL   inlineHook() on a function of this library: the call reaches the hook
//   zn-plt ok|FAIL      pltHook() on libandroid_runtime.so's import of getgrnam: its GOT slot
//                       then holds the hook and the original comes back; the slot is read
//                       from the library's own relocations. (Not this library's imports: it
//                       was loaded by KriZygisk's custom linker, whose images PLT hooks do not
//                       support, by design.)
// Both hooks are undone right after the check, so nothing in Zygote stays changed.
#include <android/log.h>
#include <grp.h>
#include <link.h>
#include <string.h>

#include "zygisk_next_api.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "KZTest", __VA_ARGS__)

// Long enough for any inline hook's entry patch (the engine overwrites the first bytes).
extern "C" __attribute__((noinline, visibility("default"))) int kz_zn_target(int x) {
    volatile int a = x;
    for (int i = 0; i < 5; i++) a = a * 3 + i;
    return a;
}

namespace {

int (*orig_target)(int) = nullptr;
void *orig_getgrnam = nullptr;

int hooked_target(int x) { return orig_target ? orig_target(x) + 1000 : -1; }
group *hooked_getgrnam(const char *) { return nullptr; }

struct Lib {
    const char *suffix;
    ElfW(Addr) bias;
    const ElfW(Phdr) *phdr;
    ElfW(Half) phnum;
    // An address inside the image, for pltHook: the first PT_LOAD. The load bias itself
    // need not be mapped (Android 9 leaves it outside every mapping).
    void *image() const {
        for (ElfW(Half) i = 0; i < phnum; i++)
            if (phdr[i].p_type == PT_LOAD) return reinterpret_cast<void *>(bias + phdr[i].p_vaddr);
        return nullptr;
    }
};

int find_lib(dl_phdr_info *info, size_t, void *data) {
    auto *lib = static_cast<Lib *>(data);
    size_t n = info->dlpi_name ? strlen(info->dlpi_name) : 0, m = strlen(lib->suffix);
    if (n < m || strcmp(info->dlpi_name + n - m, lib->suffix) != 0) return 0;
    lib->bias = info->dlpi_addr;
    lib->phdr = info->dlpi_phdr;
    lib->phnum = info->dlpi_phnum;
    return 1;
}

// The GOT slot of an imported function, from DT_JMPREL (bionic keeps .dynamic unrelocated).
void **plt_slot(const Lib &lib, const char *name) {
    const ElfW(Dyn) *dyn = nullptr;
    for (ElfW(Half) i = 0; i < lib.phnum; i++)
        if (lib.phdr[i].p_type == PT_DYNAMIC) dyn = reinterpret_cast<const ElfW(Dyn) *>(lib.bias + lib.phdr[i].p_vaddr);
    if (!dyn) return nullptr;
    const ElfW(Sym) *symtab = nullptr;
    const char *strtab = nullptr;
    const ElfW(Rela) *rel = nullptr;
    size_t relsz = 0;
    for (; dyn->d_tag != DT_NULL; dyn++) {
        if (dyn->d_tag == DT_SYMTAB) symtab = reinterpret_cast<const ElfW(Sym) *>(lib.bias + dyn->d_un.d_ptr);
        if (dyn->d_tag == DT_STRTAB) strtab = reinterpret_cast<const char *>(lib.bias + dyn->d_un.d_ptr);
        if (dyn->d_tag == DT_JMPREL) rel = reinterpret_cast<const ElfW(Rela) *>(lib.bias + dyn->d_un.d_ptr);
        if (dyn->d_tag == DT_PLTRELSZ) relsz = dyn->d_un.d_val;
    }
    if (!symtab || !strtab || !rel) return nullptr;
    for (size_t i = 0; i < relsz / sizeof(ElfW(Rela)); i++)
        if (strcmp(strtab + symtab[ELF64_R_SYM(rel[i].r_info)].st_name, name) == 0)
            return reinterpret_cast<void **>(lib.bias + rel[i].r_offset);
    return nullptr;
}

void on_loaded(void *, const ZygiskNextAPI *api) {
    int (*volatile call)(int) = kz_zn_target;
    const int plain = call(1);
    int r1 = api->inlineHook((void *) kz_zn_target, (void *) hooked_target, (void **) &orig_target);
    int v = call(1);
    if (r1 == ZN_SUCCESS) api->inlineUnhook((void *) kz_zn_target);
    const int after = call(1);
    LOG("zn-inline %s hooked=%d plain=%d after=%d",
        r1 == ZN_SUCCESS && v == plain + 1000 && after == plain ? "ok" : "FAIL", v, plain, after);

    Lib lib{"/libandroid_runtime.so", 0, nullptr, 0};
    dl_iterate_phdr(find_lib, &lib);
    void **slot = lib.phdr ? plt_slot(lib, "getgrnam") : nullptr;
    void *before = slot ? *slot : nullptr, *during = nullptr, *restored = nullptr;
    int r2 = ZN_FAILED;
    if (slot) {
        r2 = api->pltHook(lib.image(), "getgrnam", (void *) hooked_getgrnam, &orig_getgrnam);
        during = *slot;
        if (r2 == ZN_SUCCESS) api->pltHook(lib.image(), "getgrnam", orig_getgrnam, nullptr);
        restored = *slot;
    }
    const bool plt_ok = r2 == ZN_SUCCESS && during == (void *) hooked_getgrnam && orig_getgrnam == before && restored == before;
    LOG("zn-plt %s slot=%d result=%d hooked=%d original=%d restored=%d bias=%p image=%p", plt_ok ? "ok" : "FAIL",
        slot != nullptr, r2, during == (void *) hooked_getgrnam, orig_getgrnam == before, restored == before,
        (void *) lib.bias, lib.phdr ? lib.image() : nullptr);
}

}  // namespace

extern "C" {
__attribute__((visibility("default"))) ZygiskNextModule zn_module = {ZYGISK_NEXT_API_VERSION, on_loaded};
}
