#include "interpose.hpp"

#include <dlfcn.h>
#include <link.h>

#include <cstring>

#include "linker.hpp"
#include "logging.hpp"

namespace linker {

namespace {

// ---- dl_iterate_phdr -------------------------------------------------------
// The real implementation first, so the main executable and system libraries come in bionic's
// solist order: a ZN module that takes the first entry whose dlpi_addr != AT_BASE as the host
// binary (artd) must not get its own base. Our images follow; exception unwinding finds a
// module's .eh_frame (PT_GNU_EH_FRAME) there once the system list returns 0.

struct IterateCtx {
    int (*cb)(dl_phdr_info *, size_t, void *);
    void *data;
    int result;
    bool stop;
};

void EmitImage(Image *img, void *arg) {
    auto *ctx = static_cast<IterateCtx *>(arg);
    if (ctx->stop) return;

    dl_phdr_info info{};
    info.dlpi_addr = img->base();
    info.dlpi_name = img->name().c_str();
    info.dlpi_phdr = img->phdr();
    info.dlpi_phnum = static_cast<ElfW(Half)>(img->phnum());
    // Remaining fields (TLS, adds/subs) are left zero: we refuse TLS modules,
    // and the unwinder does not consult the counters.

    int r = ctx->cb(&info, sizeof(info), ctx->data);
    if (r != 0) {
        ctx->result = r;
        ctx->stop = true;
    }
}

// libzygisk.so itself, which clean_linker_trace takes out of the system list: an exception a
// module throws is caught in libzygisk (injector/module_boundary.cpp), so the module's unwinder
// must find that frame. Unnamed and without PT_DYNAMIC (UnwindOnlyPhdrs).
extern "C" [[gnu::visibility("hidden")]] const ElfW(Ehdr) __ehdr_start;

struct Self {
    ElfW(Phdr) phdr[8];
    size_t phnum;
    uintptr_t bias;
};

const Self &GetSelf() {
    static const Self self = [] {
        Self s{};
        s.phnum = UnwindOnlyPhdrs(&__ehdr_start, s.phdr, 8, &s.bias);
        return s;
    }();
    return self;
}

int MyIteratePhdr(int (*cb)(dl_phdr_info *, size_t, void *), void *data) {
    if (cb == nullptr) return 0;
    if (int r = dl_iterate_phdr(cb, data)) return r;
    IterateCtx ctx{cb, data, 0, false};
    ForEachImage(EmitImage, &ctx);
    if (ctx.stop) return ctx.result;
    const Self &self = GetSelf();
    dl_phdr_info info{};
    info.dlpi_addr = self.bias;
    info.dlpi_name = "";
    info.dlpi_phdr = self.phdr;
    info.dlpi_phnum = static_cast<ElfW(Half)>(self.phnum);
    return cb(&info, sizeof(info), data);
}

// ---- dladdr ----------------------------------------------------------------

int MyDladdr(const void *addr, Dl_info *info) {
    if (info == nullptr) return 0;
    std::shared_ptr<Image> img = FindImageByAddress(addr);
    if (img == nullptr) return dladdr(addr, info);

    // Synthesize a Dl_info: fname/fbase name the image, and a reverse symbol
    // lookup fills sname/saddr when a defined symbol precedes the address —
    // what a module's own dladdr(self) call expects for logging/backtraces.
    memset(info, 0, sizeof(*info));
    info->dli_fname = img->name().c_str();
    info->dli_fbase = reinterpret_cast<void *>(img->base());
    void *saddr = nullptr;
    if (const char *sname = img->AddrToSym(addr, &saddr)) {
        info->dli_sname = sname;
        info->dli_saddr = saddr;
    }
    return 1;
}

// ---- dlsym / dlclose -------------------------------------------------------

void *MyDlsym(void *handle, const char *symbol) {
    if (IsOurHandle(handle)) return Dlsym(handle, symbol);
    return dlsym(handle, symbol);
}

int MyDlclose(void *handle) {
    if (IsOurHandle(handle)) return Dlclose(handle) ? 0 : -1;
    return dlclose(handle);
}

// ---- __cxa_thread_atexit_impl ----------------------------------------------
// A module built for API < 29 with a C++ thread_local that has a destructor. Bionic looks up the
// library behind dso_handle and aborts the process when it is not in its list, as ours are not.
// Without the handle it registers the destructor and counts nothing, so the image stays mapped.
extern "C" int __cxa_thread_atexit_impl(void (*)(void *), void *, void *);

int MyThreadAtexit(void (*dtor)(void *), void *obj, void *dso) {
    return __cxa_thread_atexit_impl(dtor, obj, PinImageAt(dso) ? nullptr : dso);
}

#if defined(__arm__)
// ---- dl_unwind_find_exidx (arm32 only) -------------------------------------
// The arm EABI unwinder calls this to find a module's .ARM.exidx table.
extern "C" _Unwind_Ptr __real_dl_unwind_find_exidx(_Unwind_Ptr pc, int *pcount);

_Unwind_Ptr MyUnwindFindExidx(_Unwind_Ptr pc, int *pcount) {
    std::shared_ptr<Image> img = FindImageByAddress(reinterpret_cast<const void *>(pc));
    if (img != nullptr) {
        const ElfW(Phdr) *ph = img->phdr();
        for (size_t i = 0; i < img->phnum(); i++) {
            if (ph[i].p_type == PT_ARM_EXIDX) {
                *pcount = ph[i].p_memsz / 8;
                return static_cast<_Unwind_Ptr>(img->base() + ph[i].p_vaddr);
            }
        }
        *pcount = 0;
        return 0;
    }
    const Self &self = GetSelf();
    for (size_t i = 0; i < self.phnum; i++) {
        const ElfW(Phdr) &ph = self.phdr[i];
        if (ph.p_type != PT_LOAD || pc < self.bias + ph.p_vaddr ||
            pc - (self.bias + ph.p_vaddr) >= ph.p_memsz)
            continue;
        for (size_t j = 0; j < self.phnum; j++) {
            if (self.phdr[j].p_type == PT_ARM_EXIDX) {
                *pcount = self.phdr[j].p_memsz / 8;
                return static_cast<_Unwind_Ptr>(self.bias + self.phdr[j].p_vaddr);
            }
        }
    }
    return dl_unwind_find_exidx(pc, pcount);
}
#endif

struct Entry {
    const char *name;
    void *fn;
};

const Entry kTable[] = {
    {"dl_iterate_phdr", reinterpret_cast<void *>(&MyIteratePhdr)},
    {"dladdr", reinterpret_cast<void *>(&MyDladdr)},
    {"dlsym", reinterpret_cast<void *>(&MyDlsym)},
    {"dlclose", reinterpret_cast<void *>(&MyDlclose)},
    {"__cxa_thread_atexit_impl", reinterpret_cast<void *>(&MyThreadAtexit)},
#if defined(__arm__)
    {"dl_unwind_find_exidx", reinterpret_cast<void *>(&MyUnwindFindExidx)},
#endif
};

}  // namespace

void *InterposeLookup(const char *name) {
    for (const auto &e : kTable) {
        if (strcmp(e.name, name) == 0) return e.fn;
    }
    return nullptr;
}

}  // namespace linker
