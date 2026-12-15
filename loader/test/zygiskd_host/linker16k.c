// Stands in for the linker's __loader_android_set_16kb_appcompat_mode (Android 16+): the
// zd_16kb_appcompat case loads it RTLD_GLOBAL so dlsym(RTLD_DEFAULT) finds it, and reads back
// what it was called with (-1: not called).
#include <stdbool.h>

__attribute__((visibility("default"))) int linker16k_last = -1;

__attribute__((visibility("default"))) void __loader_android_set_16kb_appcompat_mode(bool on) {
    linker16k_last = on;
}
