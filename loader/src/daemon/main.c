// main.rs: one binary, several roles chosen by argv[1].
//   (none)                     the daemon, work directory from $TMP_PATH
//   --workdir <path>           the daemon with an explicit work directory (what the monitor runs)
//   companion <fd>             a Zygisk module's companion (arg0 "kzc-<module>")
//   zn-companion <lib> <fd>    a Zygisk Next module's companion (arg0 "kzc-zn")
//   version                    prints the daemon version
//   root                       detects and prints the root implementation
// The log tag is the basename of argv[0], as before.
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "zd.h"
#include "../include/zkd_misc.h" // ZKD_DAEMON_BIN_BASE

const char *zd_log_tag = ZKD_DAEMON_BIN_BASE;

// What the Rust runtime did before main: SIGPIPE ignored (writes to a closed socket fail with
// EPIPE instead of killing the process; children get it back at exec), and closed standard
// descriptors reopened on /dev/null so no socket can land on 0-2.
static void runtime_init(void) {
    signal(SIGPIPE, SIG_IGN);
    struct pollfd p[3] = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    while (poll(p, 3, 0) < 0 && errno == EINTR) {
    }
    for (int i = 0; i < 3; i++) {
        if (p[i].revents & POLLNVAL) {
            int fd = open("/dev/null", O_RDWR | O_CLOEXEC);
            if (fd < 0 || fd != i) abort();
            fcntl(fd, F_SETFD, 0);
        }
    }
}

static bool parse_fd(const char *s, int *fd) {
    int64_t v;
    if (!parse_int(s, strlen(s), INT32_MIN, INT32_MAX, &v)) return false;
    *fd = (int) v;
    // It had to survive the exec into the companion only. A helper the module starts would keep
    // the socket open, and a dead companion would look alive to the daemon.
    fcntl(*fd, F_SETFD, FD_CLOEXEC);
    return true;
}

static void main_daemon_entry(const char *tmp_path, const char *argv0) {
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    const char *self = argv0;
    if (n > 0) {
        exe[n] = '\0';
        self = exe;
    }
    // Do not hold the module directory as the working directory: a reinstall deletes or retires
    // it, and nothing here needs it (every module path is absolute).
    if (chdir("/") != 0) {
        LOGE("Zygiskd daemon failed: chdir(/): %s", strerror(errno));
        return;
    }
    // The daemon works in the root mount namespace.
    if (!zd_switch_mount_namespace(1)) {
        LOGE("Zygiskd daemon failed: setns(pid 1): %s", strerror(errno));
#ifndef ZD_HOST_TEST // a host test may run without CAP_SYS_ADMIN
        return;
#endif
    }
    zd_root_setup();
    LOGI("Current root implementation: %s", zd_root_name(zd_root_get()));
    // Who unmounts module traces for apps: on KernelSU with SUSFS the kernel does, KriZygisk
    // keeps kernel_umount on and skips its own Zygote unmount; otherwise KriZygisk owns it.
    const struct zd_kh *hiding = zd_kh_init(ZD_CONFIG_PATH, zd_root_get() == ROOT_KERNELSU);
    zd_kh_write_status(ZD_CONFIG_DIR, hiding);
    if (hiding->kernel_owns) {
        struct sb b = {0};
        zd_kh_susfs_debug(&b, hiding);
        LOGI("Kernel-level hiding owns per-app unmounting (%s); KriZygisk skips its own", sb_str(&b));
        sb_free(&b);
        zd_root_hand_umount_to_kernel();
    } else {
        zd_root_take_over_umount();
    }
    zd_daemon_main(tmp_path, self); // returns only on failure, which it logs
}

int main(int argc, char **argv) {
    runtime_init();
    const char *arg0 = argc > 0 ? argv[0] : "";
    const char *slash = strrchr(arg0, '/');
    zd_log_tag = slash ? slash + 1 : arg0;

    if (argc < 2) {
        main_daemon_entry(NULL, arg0);
        return 0;
    }
    const char *cmd = argv[1];
    int fd;
    if (strcmp(cmd, "companion") == 0) {
        if (argc < 3) LOGE("Companion: Missing file descriptor argument.");
        else if (!parse_fd(argv[2], &fd)) LOGE("Companion: Invalid file descriptor provided.");
        else zd_companion_entry(fd);
    } else if (strcmp(cmd, "zn-companion") == 0) {
        if (argc < 4) LOGE("ZN companion: Missing lib_path or fd argument.");
        else if (!parse_fd(argv[3], &fd)) LOGE("ZN companion: Invalid file descriptor provided.");
        else zd_zn_companion_entry(argv[2], fd);
    } else if (strcmp(cmd, "version") == 0) {
        printf("KriZygisk daemon %s\n", ZKSU_VERSION);
    } else if (strcmp(cmd, "root") == 0) {
        zd_root_setup();
        printf("Detected root implementation: %s\n", zd_root_name(zd_root_get()));
    } else if (strcmp(cmd, "--workdir") == 0) {
        if (argc != 3) {
            LOGE("Usage: %s [--workdir <path> | companion <fd> | zn-companion <lib> <fd> | version | root]",
                 zd_log_tag);
            return 1;
        }
        main_daemon_entry(argv[2], arg0);
    } else {
        LOGE("Unknown argument '%s'", cmd);
        fprintf(stderr, "error: unknown argument '%s'\n", cmd);
        return 1;
    }
    return 0;
}
