// Hygiene of what libzygisk leaves in an app process.
//
// 1. kz_log_quiet (see logging.hpp): set when an app process is specialized in a release build.
//
// 2. Freed heap is wiped. Strings libzygisk builds (module paths and names, config lines) stay
//    readable in freed heap blocks until the allocator reuses them; a heap scan can find them.
//    The zygisk target links with -Wl,--wrap=free -Wl,--wrap=realloc, so every free()/realloc()
//    made by libzygisk's own objects (and the static libraries linked into it) lands here and
//    clears the block first. Other code in the process calls the real functions. From
//    ReZygisk bfa54ef ("zero all heap allocation on realloc and free").
#include <android/log.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

extern "C" {

int kz_log_quiet = 0;

// The hook libraries' logcat calls (see external/CMakeLists.txt): dropped once quiet.
int kz_ext_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    if (kz_log_quiet) return 0;
    return __android_log_vprint(prio, tag, fmt, ap);
}

int kz_ext_log_print(int prio, const char *tag, const char *fmt, ...) {
    if (kz_log_quiet) return 0;
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}

int kz_ext_log_write(int prio, const char *tag, const char *text) {
    if (kz_log_quiet) return 0;
    return __android_log_write(prio, tag, text);
}

void __real_free(void *ptr);

static inline void wipe(void *ptr, size_t n) {
    memset(ptr, 0, n);
    __asm__ volatile("" : : "r"(ptr) : "memory");  // keep the memset
}

void __wrap_free(void *ptr) {
    if (ptr == nullptr) return;
    size_t usable = malloc_usable_size(ptr);
    if (usable > 0) wipe(ptr, usable);
    __real_free(ptr);
}

void *__wrap_realloc(void *ptr, size_t size) {
    if (ptr == nullptr) return malloc(size);
    if (size == 0) {
        __wrap_free(ptr);
        return nullptr;
    }
    size_t usable = malloc_usable_size(ptr);
    if (size <= usable) return ptr;
    void *next = malloc(size);
    if (next == nullptr) return nullptr;  // like realloc: the old block stays valid
    memcpy(next, ptr, usable);
    wipe(ptr, usable);
    __real_free(ptr);
    return next;
}

}  // extern "C"
