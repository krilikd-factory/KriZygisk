// Host implementations of the Android-only symbols zn_hook.cpp references.
#include <android/log.h>
#include <bytehook.h>
#include <dobby.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cstdint>
#include <mutex>
#include <vector>
#include "linker.hpp"

extern "C" int __android_log_vprint(int prio, const char* tag, const char* fmt, va_list ap) {
    static const bool on = getenv("ZN_HOST_LOG") != nullptr;
    if (!on) return 0;
    fprintf(stderr, "[%d %s] ", prio, tag);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    return 0;
}
extern "C" int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
// PLOGE (logging.hpp) goes through kz_ploge, which lives in common/misc.c on the phone. Weak:
// a harness that links misc.c keeps the real one.
extern "C" __attribute__((weak)) void kz_ploge(const char* fmt, ...) {
    int e = errno;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    __android_log_print(ANDROID_LOG_ERROR, "zygisk-core64", "%s failed with %d: %s", msg, e, strerror(e));
    errno = e;
}
// ByteHook is absent unless the harness brings a stand-in (zn_hook_host's test_main.cpp).
#define ZN_HOST_WEAK extern "C" __attribute__((weak))
ZN_HOST_WEAK int bytehook_init(int, bool) { return -1; }
ZN_HOST_WEAK bytehook_stub_t bytehook_hook_single(const char*, const char*, const char*, void*,
                                                  bytehook_hooked_t, void*) { return nullptr; }
ZN_HOST_WEAK int bytehook_unhook(bytehook_stub_t) { return -1; }
ZN_HOST_WEAK int bytehook_add_ignore(const char*) { return 0; }

// DobbyHook / DobbyDestroy: dobby_impl.cpp (this file is also built into elf_pages_host,
// which has no quiesce.cpp).

void register_cfi_unchecked(uintptr_t, size_t) {}

namespace {
std::mutex g_mu;
std::vector<std::shared_ptr<linker::Image>> g_images;
}
namespace linker {
std::shared_ptr<Image> FindImageByAddress(const void* addr) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto a = reinterpret_cast<uintptr_t>(addr);
    for (auto& img : g_images)
        if (a >= img->map_start() && a < img->map_start() + img->size()) return img;
    return nullptr;
}
}  // namespace linker
namespace zn_host {
void register_custom_image(uintptr_t start, size_t size) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_images.push_back(std::make_shared<linker::Image>(start, size));
}
void clear_custom_images() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_images.clear();
}
}  // namespace zn_host
