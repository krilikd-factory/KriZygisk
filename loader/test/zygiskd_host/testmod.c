// A module for the e2e cases: a Zygisk companion entry and a Zygisk Next companion module.
#include <string.h>
#include <unistd.h>

#ifndef TAG
#define TAG "modA"
#endif

__attribute__((visibility("default"))) void zygisk_companion_entry(int fd) {
    char buf[4];
    if (read(fd, buf, 4) == 4 && memcmp(buf, "ping", 4) == 0) {
        char pid[32];
        int n = 0;
        for (long p = (long) getpid(); p; p /= 10) pid[n++] = (char) ('0' + p % 10);
        char out[64] = "pong:" TAG ":";
        size_t l = strlen(out);
        while (n) out[l++] = pid[--n];
        (void) !write(fd, out, l);
    }
}

static void loaded(void) {}

static void connected(int fd) {
    (void) !write(fd, "zn:" TAG, 3 + strlen(TAG));
    close(fd);
}

struct zn_companion_module {
    int target_api_version;
    void (*on_companion_loaded)(void);
    void (*on_module_connected)(int fd);
};

__attribute__((visibility("default"))) struct zn_companion_module zn_companion_module = {1, loaded, connected};
