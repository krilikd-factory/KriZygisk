#include <android/dlext.h>
#include <dlfcn.h>
#include <string.h>

#include "logging.hpp"
#include "zkd_misc.h"

void *DlopenMem(int fd, int flags, const char *name) {
    const char *display_name = (name && name[0] != '\0') ? name : ZKD_ZYGISK_MODULE_MAPS_PREFIX;

    android_dlextinfo info = {
        .flags = ANDROID_DLEXT_USE_LIBRARY_FD,
        .reserved_addr = NULL,
        .reserved_size = 0,
        .relro_fd = 0,
        .library_fd = fd,
        .library_fd_offset = 0,
        .library_namespace = NULL,
    };

    void *handle = android_dlopen_ext(display_name, flags, &info);
    if (handle) {
        LOGV("dlopen_ext %s from fd %d succeeded: handle %p", display_name, fd, handle);
    } else {
        LOGE("dlopen_ext %s from fd %d failed: %s", display_name, fd, dlerror());
    }
    return handle;
}
