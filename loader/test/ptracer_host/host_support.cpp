// Host build of the KriZygisk ptrace monitor (loader/src/ptracer) for ptracer_host:
// what bionic provides and glibc does not, the injector stand-in, and a scripted
// /dev/krilikd_exec_gate.
//
// The monitor sources are compiled unchanged. main.cpp is built with -Dmain=kz_real_main and
// this file supplies main(): "trace <pid> ..." (what the monitor forks to hand a stopped Zygote
// over) is answered here by a fake injector that records the hand-off, lets the target run and
// reports back like libzygisk would; every other command goes to the real main.
//
// monitor_impl.cpp is built with -Dopen=kzt_open -Dwrite=kzt_write, so its open() and write()
// come here. KZT_GATE selects what /dev/krilikd_exec_gate is:
//   unset       no device (ENOENT): the monitor traces init
//   new         answers "version 1" with success          (KRILIKD kernel 294d46b+)
//   old         answers "version 1" with EINVAL             (gate from before "version")
//   future      answers "version 1" with EPROTONOSUPPORT    (another protocol)
//   eio         answers "version 1" with EIO                (an error nobody documented)
//   armfail     accepts the handshake, refuses "arm" (EPERM: kernel safe mode)
//   busy        open() fails with EACCES (SELinux, wrong label)
// Every command the monitor writes to the fake gate is appended to $KZT_RESULTS/gate.log.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "daemon.hpp"
#include "main.hpp"
#include "stage.hpp"
#include "trace.hpp"

extern "C" {

const char *const sys_signame[NSIG] = {
    "0",    "HUP",  "INT",  "QUIT", "ILL",    "TRAP", "ABRT",  "BUS",  "FPE",  "KILL", "USR1",
    "SEGV", "USR2", "PIPE", "ALRM", "TERM",   "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN",
    "TTOU", "URG",  "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "IO",   "PWR",  "SYS",
};

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    static const char kPrio[] = "??VDIWEF";
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    return fprintf(stderr, "[%d] %c %s: %s\n", getpid(), prio >= 0 && prio < 8 ? kPrio[prio] : '?',
                   tag, line);
}

// bionic dirname(): const argument, result in a buffer of its own.
char *kzt_dirname(const char *path) {
    static thread_local char buf[4096];
    char copy[sizeof(buf)];
    snprintf(copy, sizeof(copy), "%s", path);  // path may be buf itself (dirname(dirname(p)))
    memcpy(buf, copy, sizeof(buf));
    char *slash = strrchr(buf, '/');
    if (slash == nullptr) return strcpy(buf, ".");
    while (slash > buf && slash[-1] == '/') slash--;
    if (slash == buf) slash++;
    *slash = '\0';
    return buf;
}

static int g_gate_fd = -1;

static const char *gate_mode() {
    const char *m = getenv("KZT_GATE");
    return m != nullptr && m[0] != '\0' ? m : nullptr;
}

static void gate_log(const char *what, size_t len, const char *answer) {
    const char *dir = getenv("KZT_RESULTS");
    if (dir == nullptr) return;
    std::string path = std::string(dir) + "/gate.log";
    if (FILE *f = fopen(path.c_str(), "ae")) {
        fprintf(f, "%.*s -> %s\n", static_cast<int>(len), what, answer);
        fclose(f);
    }
}

int kzt_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, flags);
        mode = static_cast<mode_t>(va_arg(ap, int));
        va_end(ap);
    }
    if (strcmp(path, "/dev/krilikd_exec_gate") == 0) {
        const char *m = gate_mode();
        if (m == nullptr) {
            errno = ENOENT;
            return -1;
        }
        if (strcmp(m, "busy") == 0) {
            errno = EACCES;
            return -1;
        }
        // Pollable and never readable: no Zygote exec is ever reported through it.
        g_gate_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        return g_gate_fd;
    }
    return open(path, flags, mode);
}

ssize_t kzt_write(int fd, const void *buf, size_t len) {
    if (fd < 0 || fd != g_gate_fd) return write(fd, buf, len);
    const char *m = gate_mode();
    const char *cmd = static_cast<const char *>(buf);
    int err = 0;
    if (len >= 8 && strncmp(cmd, "version ", 8) == 0) {
        if (strcmp(m, "old") == 0) err = EINVAL;
        else if (strcmp(m, "future") == 0) err = EPROTONOSUPPORT;
        else if (strcmp(m, "eio") == 0) err = EIO;
    } else if (len == 3 && strncmp(cmd, "arm", 3) == 0 && strcmp(m, "armfail") == 0) {
        err = EPERM;
    }
    gate_log(cmd, len, err ? strerror(err) : "ok");
    if (err) {
        errno = err;
        return -1;
    }
    return static_cast<ssize_t>(len);
}

}  // extern "C"

// The real injection (ptracer.cpp, stage.cpp) needs bionic, a linker and libzygisk.so; the
// test never reaches them.
bool trace_target(int, TraceMode) { return false; }
int handle_stage(int, char **) { return 1; }
int handle_status() { return 1; }

int kz_real_main(int argc, char **argv);

static void record(const char *line) {
    const char *dir = getenv("KZT_RESULTS");
    if (dir == nullptr) return;
    std::string path = std::string(dir) + "/events.log";
    if (FILE *f = fopen(path.c_str(), "ae")) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}

int main(int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "trace") == 0) {
        // Fake injector: the monitor left the target parked in SIGSTOP and detached.
        zygiskd::Init("/data/system_de/nyazygisk");
        int pid = atoi(argv[2]);
        char line[128];
        snprintf(line, sizeof(line), "injected %d %s", pid, argc >= 4 ? argv[3] : "-");
        record(line);
        // KZT_HOLD: keep the target parked, as a slow injection would, until /results/release.
        if (getenv("KZT_HOLD") != nullptr && argc >= 4 && strcmp(argv[3], "--spawn") == 0) {
            for (int i = 0; i < 600 && access("/results/release", F_OK) != 0; i++) usleep(50000);
        }
        kill(pid, SIGCONT);
        // What libzygisk and the daemon report once Zygote and system_server are up.
        if (argc >= 4 && strcmp(argv[3], "--spawn") == 0) {
            send_control_command(ZYGOTE_INJECTED, true);
            // KZT_NO_SERVER: a Zygote that dies before system_server (crash loop scenario).
            if (getenv("KZT_NO_SERVER") == nullptr) send_control_command(SYSTEM_SERVER_STARTED, true);
        }
        return 0;
    }
    return kz_real_main(argc, argv);
}
