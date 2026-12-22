// A module for the e2e cases: a Zygisk companion entry and a Zygisk Next companion module.
#include <fcntl.h>
#include <stdlib.h>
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
    } else if (memcmp(buf, "exec", 4) == 0) {
        // What a helper started here would inherit besides stdio.
        int open_ones = 0;
        for (int i = 3; i < 256; i++) {
            int fl = fcntl(i, F_GETFD);
            if (fl >= 0 && !(fl & FD_CLOEXEC)) open_ones++;
        }
        char c = (char) ('0' + (open_ones > 9 ? 9 : open_ones));
        (void) !write(fd, &c, 1);
    }
}

// A library whose constructor never returns, or takes 4 s.
__attribute__((constructor)) static void hang(void) {
    if (getenv("ZD_TEST_HANG")) for (;;) pause();
    if (getenv("ZD_TEST_SLOW")) usleep(4000000);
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
