// The processes around the monitor in ptracer_host, one static binary installed under several
// names in the test root; the role is the name it was started as (/proc/self/exe):
//
//   /init                       PID 1 of the test's PID namespace. Starts, signals and reaps
//                               processes on the driver's commands (one per line, from the FIFO
//                               /ctl) and reports to /results/init.log. Traced by the monitor
//                               like Android's init.
//   /system/bin/app_process64   "Zygote": records that it runs, then waits to be killed.
//   /system/bin/stub_zygote     An intermediate process (as on some ROMs): forks and execs
//                               /system/bin/app_process64 --zygote, stays its parent.
//   /mod/bin/kzd64          "Daemon": records that it runs, then waits.
//
// Commands for /init:
//   spawn NAME PATH [ARG...]    fork, exec PATH with ARGs (argv[0] = PATH), remember the pid
//   kill NAME SIG               send SIG (a number) to NAME
//   killpid PID SIG             send SIG to PID, for a process init did not spawn
//   tracer                      write "tracer <TracerPid of PID 1>"
//   exit                        end the test (the namespace and everything in it go)
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void note(const char *file, const char *fmt, ...) {
    char path[128], line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    snprintf(path, sizeof(path), "/results/%s", file);
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    dprintf(fd, "%s\n", line);
    close(fd);
}

static void wait_forever(void) {
    for (;;) pause();
}

// ---- Zygote, stub, daemon --------------------------------------------------------------------

static int zygote_main(int argc, char **argv) {
    // Runs only once the monitor (and the fake injector) let it go.
    int zygote = 0;
    for (int i = 1; i < argc; i++) zygote |= strcmp(argv[i], "--zygote") == 0;
    note("events.log", "alive %d %s", getpid(), zygote ? "zygote" : "other");
    wait_forever();
    return 0;
}

static int stub_main(void) {
    note("events.log", "stub %d", getpid());
    pid_t child = fork();
    if (child == 0) {
        execl("/system/bin/app_process64", "/system/bin/app_process64", "-Xzygote", "/system/bin",
              "--zygote", "--start-system-server", (char *) NULL);
        _exit(127);
    }
    note("events.log", "stub-child %d", child);
    // Stay the Zygote's parent; reap it when it goes.
    for (;;) {
        int status;
        if (waitpid(-1, &status, 0) < 0 && errno == ECHILD) pause();
    }
}

static int daemon_main(void) {
    note("events.log", "daemon %d", getpid());
    wait_forever();
    return 0;
}

// ---- init -----------------------------------------------------------------------------------

#define MAX_PROCS 64
static struct {
    char name[32];
    pid_t pid;
} procs[MAX_PROCS];

static pid_t lookup(const char *name) {
    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].pid > 0 && strcmp(procs[i].name, name) == 0) return procs[i].pid;
    return -1;
}

static const char *name_of(pid_t pid) {
    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].pid == pid) return procs[i].name;
    return "?";
}

static void remember(const char *name, pid_t pid) {
    for (int i = 0; i < MAX_PROCS; i++) {
        if (procs[i].pid <= 0 || strcmp(procs[i].name, name) == 0) {
            snprintf(procs[i].name, sizeof(procs[i].name), "%s", name);
            procs[i].pid = pid;
            return;
        }
    }
}

static int tracer_pid(void) {
    FILE *f = fopen("/proc/1/status", "re");
    if (!f) return -1;
    char line[256];
    int t = -1;
    while (fgets(line, sizeof(line), f))
        if (sscanf(line, "TracerPid: %d", &t) == 1) break;
    fclose(f);
    return t;
}

static void command(char *line) {
    char *argv[16];
    int argc = 0;
    for (char *tok = strtok(line, " \t\n"); tok && argc < 15; tok = strtok(NULL, " \t\n")) argv[argc++] = tok;
    argv[argc] = NULL;
    if (argc == 0) return;
    if (strcmp(argv[0], "spawn") == 0 && argc >= 3) {
        pid_t pid = fork();
        if (pid == 0) {
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, NULL);
            execv(argv[2], argv + 2);
            _exit(127);
        }
        remember(argv[1], pid);
        note("init.log", "spawned %s %d", argv[1], pid);
    } else if (strcmp(argv[0], "kill") == 0 && argc == 3) {
        pid_t pid = lookup(argv[1]);
        int r = pid > 0 ? kill(pid, atoi(argv[2])) : -1;
        note("init.log", "killed %s %d %s", argv[1], pid, r == 0 ? "ok" : "failed");
    } else if (strcmp(argv[0], "killpid") == 0 && argc == 3) {
        // By number, for a process init never spawned: the daemon is forked by the monitor.
        pid_t pid = (pid_t)atoi(argv[1]);
        int r = pid > 0 ? kill(pid, atoi(argv[2])) : -1;
        note("init.log", "killed pid %d %s", pid, r == 0 ? "ok" : "failed");
    } else if (strcmp(argv[0], "tracer") == 0) {
        note("init.log", "tracer %d", tracer_pid());
    } else if (strcmp(argv[0], "exit") == 0) {
        note("init.log", "bye");
        exit(0);
    } else {
        note("init.log", "unknown %s", argv[0]);
    }
}

static int init_main(void) {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    int sfd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    // O_RDWR keeps a writer open, so the FIFO never reports EOF between driver writes.
    int cfd = open("/ctl", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (sfd < 0 || cfd < 0) return 1;
    note("init.log", "ready %d", getpid());
    char buf[4096];
    size_t have = 0;
    for (;;) {
        struct pollfd p[2] = {{.fd = cfd, .events = POLLIN}, {.fd = sfd, .events = POLLIN}};
        if (poll(p, 2, -1) < 0 && errno != EINTR) return 1;
        if (p[1].revents & POLLIN) {
            struct signalfd_siginfo si;
            while (read(sfd, &si, sizeof(si)) == sizeof(si)) {}
            int status;
            pid_t pid;
            // Every orphan in the namespace ends up here (the injector is double-forked).
            while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
                const char *name = name_of(pid);
                if (strcmp(name, "?") != 0)
                    note("init.log", "exited %s %d %s %d", name, pid,
                         WIFSIGNALED(status) ? "signal" : "code",
                         WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
            }
        }
        if (p[0].revents & POLLIN) {
            ssize_t n = read(cfd, buf + have, sizeof(buf) - 1 - have);
            if (n > 0) have += (size_t) n;
            char *nl;
            while ((nl = memchr(buf, '\n', have)) != NULL) {
                *nl = '\0';
                command(buf);
                size_t used = (size_t) (nl - buf) + 1;
                memmove(buf, nl + 1, have - used);
                have -= used;
            }
        }
    }
}

int main(int argc, char **argv) {
    char exe[256];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    exe[n > 0 ? n : 0] = '\0';
    const char *name = strrchr(exe, '/');
    name = name ? name + 1 : exe;
    if (strcmp(name, "init") == 0) return init_main();
    if (strcmp(name, "app_process64") == 0) return zygote_main(argc, argv);
    if (strcmp(name, "stub_zygote") == 0) return stub_main();
    if (strcmp(name, "kzd64") == 0) return daemon_main();
    fprintf(stderr, "fakes: unknown role %s\n", name);
    return 1;
}
