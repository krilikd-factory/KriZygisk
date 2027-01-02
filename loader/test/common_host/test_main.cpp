// Differential host test for loader/src/common: the same scenarios run against the previous
// C++ implementation (-DOLD_IMPL, sources taken from git by run.sh) and the C one, and print a
// transcript: what each client call returned, every byte the fake daemon received, which
// descriptors arrived, and every log line. run.sh compares the two transcripts byte for byte.
//
// Each scenario runs in a forked child, so per-process state (work dir, shared-memory cache)
// starts fresh, as in a new app process.

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "daemon.hpp"
#include "files.hpp"
#include "misc.hpp"

#ifdef OLD_IMPL
#include "socket_utils.hpp"
static size_t S_xwrite(int fd, const void *b, size_t n) { return socket_utils::xwrite(fd, b, n); }
static ssize_t S_xread(int fd, void *b, size_t n) { return socket_utils::xread(fd, b, n); }
static uint8_t S_read_u8(int fd) { return socket_utils::read_u8(fd); }
static uint32_t S_read_u32(int fd) { return socket_utils::read_u32(fd); }
static size_t S_read_usize(int fd) { return socket_utils::read_usize(fd); }
static std::string S_read_string(int fd) { return socket_utils::read_string(fd); }
static bool S_write_string(int fd, const std::string &s) { return socket_utils::write_string(fd, s); }
static bool S_write_u32(int fd, uint32_t v) { return socket_utils::write_u32(fd, v); }
static int S_recv_fd(int fd) { return socket_utils::recv_fd(fd); }
static bool S_send_fd(int s, int fd) { return socket_utils::send_fd(s, fd); }
#else
#include "zkd_socket.h"
static size_t S_xwrite(int fd, const void *b, size_t n) { return zkd_xwrite(fd, b, n); }
static ssize_t S_xread(int fd, void *b, size_t n) { return zkd_xread(fd, b, n); }
static uint8_t S_read_u8(int fd) { return zkd_read_u8(fd); }
static uint32_t S_read_u32(int fd) { return zkd_read_u32(fd); }
static size_t S_read_usize(int fd) { return zkd_read_usize(fd); }
static std::string S_read_string(int fd) {
    size_t n = 0;
    char *s = zkd_read_string(fd, &n);
    std::string r = s ? std::string(s, n) : std::string();
    free(s);
    return r;
}
static bool S_write_string(int fd, const std::string &s) {
    return zkd_write_string(fd, s.data(), s.size());
}
static bool S_write_u32(int fd, uint32_t v) { return zkd_write_u32(fd, v); }
static int S_recv_fd(int fd) { return zkd_recv_fd(fd); }
static bool S_send_fd(int s, int fd) { return zkd_send_fd(s, fd); }
#endif

// ---------------------------------------------------------------------------------------------
// Transcript

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
}

extern "C" int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    (void) tag;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out("  log%d %s\n", prio, buf);
    return 0;
}

static std::string hex(const std::string &s) {
    static const char *d = "0123456789abcdef";
    std::string h;
    for (unsigned char c : s) {
        h += d[c >> 4];
        h += d[c & 15];
    }
    return h;
}

// What a received descriptor is: its content tag, "dir", or "-1"; plus CLOEXEC and timeouts.
static std::string describe_fd(int fd, bool close_it = true) {
    if (fd < 0) return "-1";
    std::string r;
    struct stat st{};
    fstat(fd, &st);
    if (S_ISDIR(st.st_mode)) {
        r = "dir";
    } else if (S_ISSOCK(st.st_mode)) {
        struct timeval tv{};
        socklen_t l = sizeof(tv);
        getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, &l);
        r = "sock(rcvtimeo=" + std::to_string(tv.tv_sec * 1000 + tv.tv_usec / 1000) + ")";
    } else {
        char buf[64] = {};
        ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
        r = "file(" + std::string(buf, n > 0 ? n : 0) + ")";
    }
    if (fcntl(fd, F_GETFD) & FD_CLOEXEC) r += "+cloexec";
    if (close_it) close(fd);
    return r;
}

static int tagged_memfd(const std::string &tag) {
    int fd = memfd_create("t", MFD_CLOEXEC);
    if (write(fd, tag.data(), tag.size()) != (ssize_t) tag.size()) abort();
    return fd;
}

static int open_fd_count() {
    int n = 0;
    DIR *d = opendir("/proc/self/fd");
    while (readdir(d)) n++;
    closedir(d);
    return n - 3;  // ".", "..", the DIR's own fd
}

// ---------------------------------------------------------------------------------------------
// Fake daemon: one thread, a script of steps over successive connections.

struct Step {
    enum Kind { ACCEPT, EXPECT, SEND, SENDFD, SENDFD2, SENDNOFD, RECVFD, END } kind;
    size_t n = 0;
    std::string bytes;
    int fd = -1;  // SENDFD: descriptor to pass (closed afterwards)
};

static Step accept_() { return {Step::ACCEPT}; }
static Step expect(size_t n) { return {Step::EXPECT, n}; }
static Step send_(const std::string &b) { return {Step::SEND, 0, b}; }
static Step sendfd(int fd) { return {Step::SENDFD, 0, {}, fd}; }
static Step sendfd2() { return {Step::SENDFD2}; }
static Step sendnofd() { return {Step::SENDNOFD}; }
static Step recvfd() { return {Step::RECVFD}; }
static Step end_() { return {Step::END}; }

template <typename T>
static std::string raw(T v) {
    return std::string(reinterpret_cast<const char *>(&v), sizeof(v));
}
static std::string u8(uint8_t v) { return raw(v); }
static std::string u32(uint32_t v) { return raw(v); }
static std::string usize(size_t v) { return raw(v); }
static std::string str(const std::string &s) { return usize(s.size()) + s; }

static void send_with_fds(int c, const int *fds, int nfds, bool payload4) {
    int payload = 0;
    struct iovec iov = {&payload, sizeof(payload)};
    char ctl[CMSG_SPACE(sizeof(int) * 2)] = {};
    struct msghdr m = {};
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    (void) payload4;
    if (nfds > 0) {
        m.msg_control = ctl;
        m.msg_controllen = CMSG_SPACE(sizeof(int) * nfds);
        struct cmsghdr *h = CMSG_FIRSTHDR(&m);
        h->cmsg_level = SOL_SOCKET;
        h->cmsg_type = SCM_RIGHTS;
        h->cmsg_len = CMSG_LEN(sizeof(int) * nfds);
        memcpy(CMSG_DATA(h), fds, sizeof(int) * nfds);
    }
    if (sendmsg(c, &m, MSG_NOSIGNAL) < 0) out("  srv sendmsg failed\n");
}

struct FakeDaemon {
    std::string dir;
    int lfd = -1;
    std::vector<Step> script;
    std::string record;
    std::thread th;

    explicit FakeDaemon(std::string d, std::vector<Step> s) : dir(std::move(d)), script(std::move(s)) {
        lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        struct sockaddr_un a = {};
        a.sun_family = AF_UNIX;
        std::string p = dir + "/cp64.sock";
        if (p.size() >= sizeof(a.sun_path)) {
            out("socket dir too long for sun_path: %s\n", p.c_str());
            abort();
        }
        memcpy(a.sun_path, p.c_str(), p.size() + 1);
        unlink(p.c_str());
        if (bind(lfd, (struct sockaddr *) &a, sizeof(a)) || listen(lfd, 8)) abort();
        th = std::thread([this] { run(); });
    }

    void run() {
        int c = -1;
        for (const Step &s : script) {
            switch (s.kind) {
            case Step::ACCEPT: {
                struct pollfd p = {lfd, POLLIN, 0};
                if (poll(&p, 1, 3000) != 1) {
                    record += "[no-connection]";
                    return;
                }
                c = accept4(lfd, nullptr, nullptr, SOCK_CLOEXEC);
                record += "[conn]";
                break;
            }
            case Step::EXPECT: {
                std::string b(s.n, '\0');
                size_t got = 0;
                while (got < s.n) {
                    struct pollfd p = {c, POLLIN, 0};
                    if (poll(&p, 1, 2000) != 1) break;
                    ssize_t r = read(c, &b[got], s.n - got);
                    if (r <= 0) break;
                    got += r;
                }
                record += hex(b.substr(0, got));
                if (got != s.n) record += "[short]";
                record += "|";
                break;
            }
            case Step::SEND:
                if (write(c, s.bytes.data(), s.bytes.size()) < 0) record += "[send-fail]";
                break;
            case Step::SENDFD:
                send_with_fds(c, &s.fd, 1, true);
                close(s.fd);
                break;
            case Step::SENDFD2: {
                int fds[2] = {tagged_memfd("x1"), tagged_memfd("x2")};
                send_with_fds(c, fds, 2, true);
                close(fds[0]);
                close(fds[1]);
                break;
            }
            case Step::SENDNOFD:
                send_with_fds(c, nullptr, 0, true);
                break;
            case Step::RECVFD: {
                char b = 0;
                struct iovec iov = {&b, 1};
                char ctl[CMSG_SPACE(sizeof(int))] = {};
                struct msghdr m = {};
                m.msg_iov = &iov;
                m.msg_iovlen = 1;
                m.msg_control = ctl;
                m.msg_controllen = sizeof(ctl);
                ssize_t r = recvmsg(c, &m, MSG_CMSG_CLOEXEC);
                struct cmsghdr *h = CMSG_FIRSTHDR(&m);
                record += "recvfd(" + std::to_string(r) + "," + hex(std::string(&b, r > 0 ? 1 : 0));
                if (h && h->cmsg_type == SCM_RIGHTS) {
                    int fd;
                    memcpy(&fd, CMSG_DATA(h), sizeof(int));
                    record += ",fd:" + describe_fd(fd);
                }
                record += ")|";
                break;
            }
            case Step::END: {
                std::string rest;
                char b[256];
                for (;;) {
                    struct pollfd p = {c, POLLIN, 0};
                    if (poll(&p, 1, 1500) != 1) {
                        rest += "[open]";
                        break;
                    }
                    ssize_t r = read(c, b, sizeof(b));
                    if (r <= 0) break;
                    rest.append(b, r);
                }
                record += "rest:" + hex(rest) + "|";
                close(c);
                c = -1;
                break;
            }
            }
        }
        struct pollfd p = {lfd, POLLIN, 0};
        if (poll(&p, 1, 200) == 1) record += "[EXTRA-CONNECTION]";
    }

    std::string finish() {
        th.join();
        close(lfd);
        return record;
    }
};

// ---------------------------------------------------------------------------------------------
// Scenarios

static std::string g_root;

static void scenario(const char *name, std::vector<Step> script, const std::function<std::string()> &client) {
    int passed = 0;
    for (const Step &s : script) passed += s.kind == Step::SENDFD;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        std::string dir = g_root + "/" + name;
        mkdir(dir.c_str(), 0700);
        out("== %s\n", name);
        zygiskd::Init(dir.c_str());
        // The daemon closes each descriptor it passes, so those count as gone.
        int before = open_fd_count() - passed;
        FakeDaemon d(dir, std::move(script));
        std::string result = client();
        std::string rec = d.finish();
        out("  result: %s\n  daemon: %s\n  leaked fds: %d\n", result.c_str(), rec.c_str(),
            open_fd_count() - before);
        _exit(0);
    }
    for (const Step &s : script)
        if (s.kind == Step::SENDFD) close(s.fd);
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) out("  CHILD FAILED status=%d\n", st);
}

static void client_only(const char *name, const std::function<std::string()> &client) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        out("== %s\n", name);
        int before = open_fd_count();
        std::string result = client();
        out("  result: %s\n  leaked fds: %d\n", result.c_str(), open_fd_count() - before);
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) out("  CHILD FAILED status=%d\n", st);
}

constexpr size_t kShmSize = sizeof(uint32_t) * (1 + 8192 * 2);

// A shared-memory cache image: version, then (uid, flags) pairs; free slots hold UINT32_MAX
// (or, with `full`, unrelated uids everywhere).
static int shm_with(uint32_t version, uint32_t slot, uint32_t uid, uint32_t flags, bool full = false) {
    std::vector<uint32_t> img(1 + 8192 * 2, 0);
    img[0] = version;
    for (size_t i = 0; i < 8192; i++) img[1 + 2 * i] = full ? 1000000 + (uint32_t) i : UINT32_MAX;
    if (slot < 8192) {
        img[1 + 2 * slot] = uid;
        img[2 + 2 * slot] = flags;
    }
    int fd = memfd_create("shm", MFD_CLOEXEC);
    if (write(fd, img.data(), kShmSize) != (ssize_t) kShmSize) abort();
    return fd;
}

static int shm_collision() {
    std::vector<uint32_t> img(1 + 8192 * 2, 0);
    img[0] = 6;
    for (size_t i = 0; i < 8192; i++) img[1 + 2 * i] = UINT32_MAX;
    size_t home = 10123 & 8191;
    img[1 + 2 * home] = 10123;
    img[2 + 2 * home] = 1;
    img[1 + 2 * (home + 1)] = 10123 + 8192;
    img[2 + 2 * (home + 1)] = 0x1000002;
    int fd = memfd_create("shm", MFD_CLOEXEC);
    if (write(fd, img.data(), kShmSize) != (ssize_t) kShmSize) abort();
    return fd;
}

static std::string flags_str(uint32_t f) { return "flags=" + std::to_string(f); }

static void daemon_scenarios() {
    const uint8_t A_PING = 0, A_FLAGS = 1, A_CACHE_NS = 2, A_UPDATE_NS = 3, A_READ_MODULES = 4,
                  A_COMPANION = 5, A_MODULE_DIR = 6, A_ZYGOTE_RESTART = 7, A_SS_STARTED = 8,
                  A_SHM = 9, A_ZN_COMPANION = 10, A_ZN_PLAN = 11, A_ZN_REPORT = 12, A_REFRESH = 13,
                  A_BROKER = 14;
    (void) A_PING;

    scenario("ping", {accept_(), end_()}, [] { return std::to_string(zygiskd::PingHeartbeat()); });

    // GetProcessFlags: shared-memory cache absent, hit, odd version, miss, full table, stale.
    scenario("flags_no_shm",
             {accept_(), expect(1), send_(u8(0)), end_(), accept_(), expect(1 + 4), send_(u32(0x2000003)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)) + " " + flags_str(zygiskd::GetProcessFlags(10124)); });
    (void) A_FLAGS;
    scenario("flags_shm_hit",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(2, 10123 & 8191, 10123, 0x22000001)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    // The home slot holds UINT32_MAX, so the probe stops there and the socket is asked.
    scenario("flags_shm_probe_stops_at_free",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(4, (10123 & 8191) + 1, 10123, 7)), end_(),
              accept_(), expect(5), send_(u32(21)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    // Linear probing past an occupied slot: uid 10123 + 8192 shares the home slot.
    scenario("flags_shm_probe_collision",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_collision()), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123 + 8192)); });
    scenario("flags_shm_odd_version",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(3, 10123 & 8191, 10123, 5)), end_(),
              accept_(), expect(5), send_(u32(9)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    scenario("flags_shm_miss",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(2, 5, 5, 5)), end_(),
              accept_(), expect(5), send_(u32(11)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    scenario("flags_shm_full_wraps",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(2, 99999, 0, 0, true)), end_(),
              accept_(), expect(5), send_(u32(12)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    scenario("flags_shm_fd_missing",
             {accept_(), expect(1), send_(u8(1)), sendnofd(), end_(), accept_(), expect(5), send_(u32(13)), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(10123)); });
    scenario("flags_shm_twice_one_mapping",
             {accept_(), expect(1), send_(u8(1)), sendfd(shm_with(2, 77, 77, 1)), end_()},
             [] {
                 std::string r = flags_str(zygiskd::GetProcessFlags(77)) + " " + flags_str(zygiskd::GetProcessFlags(77));
                 zygiskd::UnmapSharedMemory();
                 return r;
             });
    scenario("flags_short_reply",
             {accept_(), expect(1), send_(u8(0)), end_(), accept_(), expect(5), send_("\x01\x02"), end_()},
             [] { return flags_str(zygiskd::GetProcessFlags(1)); });

    // CacheMountNamespace now waits for an answer byte: checked in extra_scenarios().
    (void) A_CACHE_NS;

    scenario("update_ns_not_cached", {accept_(), expect(2), send_(u8(0)), end_()},
             [] { return describe_fd(zygiskd::UpdateMountNamespace(zygiskd::MountNamespace::Clean)); });
    scenario("update_ns_ok", {accept_(), expect(2), send_(u8(1)), sendfd(tagged_memfd("ns-root")), end_()},
             [] { return describe_fd(zygiskd::UpdateMountNamespace(zygiskd::MountNamespace::Root)); });
    scenario("update_ns_no_fd", {accept_(), expect(2), send_(u8(1)), sendnofd(), end_()},
             [] { return describe_fd(zygiskd::UpdateMountNamespace(zygiskd::MountNamespace::Root)); });
    scenario("update_ns_two_fds", {accept_(), expect(2), send_(u8(1)), sendfd2(), end_()},
             [] { return describe_fd(zygiskd::UpdateMountNamespace(zygiskd::MountNamespace::Root)); });
    (void) A_UPDATE_NS;

    // ReadModules now sends a uid and a per-entry allowed byte: checked in extra_scenarios().
    (void) A_READ_MODULES;

    scenario("companion_ok", {accept_(), expect(1 + 8), send_(u8(1)), end_()},
             [] { return describe_fd(zygiskd::ConnectCompanion(3)); });
    scenario("companion_refused", {accept_(), expect(1 + 8), send_(u8(0)), end_()},
             [] { return describe_fd(zygiskd::ConnectCompanion(3)); });
    (void) A_COMPANION;

    scenario("zn_companion_ok", {accept_(), expect(1 + 8 + 12), send_(u8(1)), end_()},
             [] { return describe_fd(zygiskd::ConnectZnCompanion("/data/x/a.so")); });
    scenario("zn_companion_refused", {accept_(), expect(1 + 8 + 12), send_(u8(2)), end_()},
             [] { return describe_fd(zygiskd::ConnectZnCompanion("/data/x/a.so")); });
    (void) A_ZN_COMPANION;

    scenario("broker_register_ok", {accept_(), expect(1 + 8 + 5), recvfd(), send_(u8(1)), end_()}, [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv);
        bool ok = zygiskd::RegisterZnCompanionBroker("lib.a", sv[0]);
        close(sv[0]);
        close(sv[1]);
        return std::to_string(ok);
    });
    scenario("broker_register_no", {accept_(), expect(1 + 8 + 5), recvfd(), send_(u8(0)), end_()}, [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv);
        bool ok = zygiskd::RegisterZnCompanionBroker("lib.a", sv[0]);
        close(sv[0]);
        close(sv[1]);
        return std::to_string(ok);
    });
    scenario("broker_register_bad_fd", {accept_(), expect(1 + 8 + 5), end_()},
             [] { return std::to_string(zygiskd::RegisterZnCompanionBroker("lib.a", -1)) + " errno=" + std::to_string(errno); });
    (void) A_BROKER;

    for (int ack : {1, 0}) {
        std::string name = ack ? "via_broker_ok" : "via_broker_refused";
        scenario(name.c_str(), {}, [ack] {
            int sv[2];
            socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv);
            std::thread companion([&] {
                char b;
                struct iovec iov = {&b, 1};
                char ctl[CMSG_SPACE(sizeof(int))] = {};
                struct msghdr m = {};
                m.msg_iov = &iov;
                m.msg_iovlen = 1;
                m.msg_control = ctl;
                m.msg_controllen = sizeof(ctl);
                if (recvmsg(sv[1], &m, 0) == 1) {
                    int fd;
                    memcpy(&fd, CMSG_DATA(CMSG_FIRSTHDR(&m)), sizeof(int));
                    uint8_t a = (uint8_t) ack;
                    if (write(fd, &a, 1) != 1) abort();
                    close(fd);
                }
            });
            int fd = zygiskd::ConnectZnCompanionViaBroker(sv[0]);
            companion.join();
            close(sv[0]);
            close(sv[1]);
            return describe_fd(fd);
        });
    }
    client_only("via_broker_negative", [] { return describe_fd(zygiskd::ConnectZnCompanionViaBroker(-1)); });

    auto plan = [](uint8_t retry) {
        return [retry] {
            auto p = zygiskd::GetZnPlan("com.example", "/system/bin/app_process64", retry);
            std::string r = std::to_string(p.size()) + ":";
            for (auto &e : p) r += " [" + e.lib_path + "," + std::to_string(e.companion) + "]=" + describe_fd(e.lib_fd, false);
            return r;
        };
    };
    scenario("zn_plan",
             {accept_(), expect(1 + 8 + 11 + 8 + 25),
              send_(usize(3) + str("/m/one.so") + u8(1)), sendfd(tagged_memfd("one")),
              send_(str("/m/two.so") + u8(0)), sendnofd(),
              send_(str("/m/three.so") + u8(7)), sendfd(tagged_memfd("three")), end_()},
             plan(1));
    scenario("zn_plan_empty", {accept_(), expect(1 + 8 + 11 + 8 + 25), send_(usize(0)), end_()}, plan(2));
    scenario("zn_plan_empty_path",
             {accept_(), expect(1 + 8 + 11 + 8 + 25), send_(usize(1) + usize(0) + u8(0)), sendfd(tagged_memfd("e")), end_()},
             plan(1));
    (void) A_ZN_PLAN;

    scenario("zn_report_injected", {accept_(), expect(1 + 8 + 4 + 1), send_(u8(1)), end_()}, [] {
        zygiskd::ReportZnModule("x.so", true);
        return std::string("void");
    });
    scenario("zn_report_not", {accept_(), expect(1 + 8 + 4 + 1), send_(u8(1)), end_()}, [] {
        zygiskd::ReportZnModule("x.so", false);
        return std::string("void");
    });
    (void) A_ZN_REPORT;

    scenario("module_dir_ok", {accept_(), expect(1 + 8), sendfd(open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)), end_()},
             [] { return describe_fd(zygiskd::GetModuleDir(7)); });
    scenario("module_dir_missing", {accept_(), expect(1 + 8), sendnofd(), end_()},
             [] { return describe_fd(zygiskd::GetModuleDir(7)); });
    (void) A_MODULE_DIR;

    // ZygoteRestart now waits for an answer byte: checked in extra_scenarios().
    scenario("system_server_started", {accept_(), end_()}, [] {
        zygiskd::SystemServerStarted();
        return std::string("void");
    });
    (void) A_ZYGOTE_RESTART;
    (void) A_SS_STARTED;

    scenario("shm_fd_none", {accept_(), expect(1), send_(u8(0)), end_()},
             [] { return describe_fd(zygiskd::GetSharedMemoryFd()); });
    scenario("shm_fd_ok", {accept_(), expect(1), send_(u8(1)), sendfd(tagged_memfd("shm")), end_()},
             [] { return describe_fd(zygiskd::GetSharedMemoryFd()); });
    (void) A_SHM;

    scenario("refresh_ok", {accept_(), expect(1), send_(u8(1)), end_()},
             [] { return std::to_string(zygiskd::RefreshModules()); });
    scenario("refresh_kept", {accept_(), expect(1), send_(u8(0)), end_()},
             [] { return std::to_string(zygiskd::RefreshModules()); });
    (void) A_REFRESH;

    // No daemon at all: every call fails the same way (ENOENT), with the same logs.
    client_only("no_daemon", [] {
        zygiskd::Init((g_root + "/nowhere").c_str());
        std::string r = std::to_string(zygiskd::Connect(1)) + " errno=" + std::to_string(errno);
        r += " flags=" + std::to_string(zygiskd::GetProcessFlags(1));
        r += " ns=" + std::to_string(zygiskd::UpdateMountNamespace(zygiskd::MountNamespace::Clean));
#ifdef OLD_IMPL
        r += " mods=" + std::to_string(zygiskd::ReadModules().size());
#else
        r += " mods=" + std::to_string(zygiskd::ReadModules(10123).size());
#endif
        r += " plan=" + std::to_string(zygiskd::GetZnPlan("a", "b").size());
        r += " comp=" + std::to_string(zygiskd::ConnectCompanion(0));
        r += " zn=" + std::to_string(zygiskd::ConnectZnCompanion("a"));
        r += " broker=" + std::to_string(zygiskd::RegisterZnCompanionBroker("a", 0));
        r += " dir=" + std::to_string(zygiskd::GetModuleDir(0));
        r += " shm=" + std::to_string(zygiskd::GetSharedMemoryFd());
        zygiskd::CacheMountNamespace(1);
        zygiskd::ReportZnModule("a", true);
        zygiskd::ZygoteRestart();
        zygiskd::SystemServerStarted();
        return r;
    });
    client_only("path_too_long", [] {
        std::string longp = "/" + std::string(120, 'p');
        zygiskd::Init(longp.c_str());
        int fd = zygiskd::Connect(1);
        return std::to_string(fd) + " errno=" + std::to_string(errno) + " tmp=" +
               std::to_string(zygiskd::GetTmpPath().size());
    });
    client_only("path_at_limit", [] {
        // 107 bytes with the socket name: the longest that still fits sun_path with its NUL.
        std::string p = "/" + std::string(107 - 1 - 10, 'q');
        zygiskd::Init(p.c_str());
        int fd = zygiskd::Connect(1);
        return std::to_string(fd) + " errno=" + std::to_string(errno);
    });
    client_only("tmp_path", [] {
        std::string before = zygiskd::GetTmpPath();
        zygiskd::Init("/data/adb/work");
        zygiskd::Init("/dev/zk");
        return "[" + before.substr(0, 0) + "]" + zygiskd::GetTmpPath();
    });
}

// ---------------------------------------------------------------------------------------------
// Socket primitives, line reader, misc

static void socket_scenarios() {
    client_only("ints_and_strings", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        std::string r;
        S_write_u32(sv[0], 0xdeadbeef);
        S_write_string(sv[0], "hello");
        S_write_string(sv[0], "");
        uint8_t b = 0x7f;
        S_xwrite(sv[0], &b, 1);
        r += std::to_string(S_read_u32(sv[1])) + " " + S_read_string(sv[1]) + " [" + S_read_string(sv[1]) + "] " +
             std::to_string(S_read_u8(sv[1]));
        close(sv[0]);
        r += " eof_u8=" + std::to_string(S_read_u8(sv[1])) + " eof_u32=" + std::to_string(S_read_u32(sv[1])) +
             " eof_usize=" + std::to_string(S_read_usize(sv[1])) + " eof_str=[" + S_read_string(sv[1]) + "]";
        close(sv[1]);
        return r;
    });
    client_only("string_limits", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        std::string r;
        std::thread w([&] {
            size_t big = 1024 * 1024;
            S_xwrite(sv[0], &big, sizeof(big));
            std::string body(big, 'z');
            S_xwrite(sv[0], body.data(), body.size());
            size_t over = big + 1;
            S_xwrite(sv[0], &over, sizeof(over));
            size_t trunc = 10;
            S_xwrite(sv[0], &trunc, sizeof(trunc));
            S_xwrite(sv[0], "abc", 3);
            shutdown(sv[0], SHUT_WR);
        });
        std::string a = S_read_string(sv[1]);
        std::string b = S_read_string(sv[1]);
        std::string c = S_read_string(sv[1]);
        w.join();
        r = std::to_string(a.size()) + " " + std::to_string(b.size()) + " " + std::to_string(c.size());
        close(sv[0]);
        close(sv[1]);
        return r;
    });
    client_only("xwrite_pipe_fallback", [] {
        int p[2];
        if (pipe2(p, O_CLOEXEC)) abort();
        size_t n = S_xwrite(p[1], "pipe!", 5);
        char b[8] = {};
        ssize_t got = S_xread(p[0], b, 5);
        close(p[1]);
        ssize_t eof = S_xread(p[0], b, 3);
        close(p[0]);
        return std::to_string(n) + " " + std::to_string(got) + " " + std::string(b) + " eof=" + std::to_string(eof);
    });
    client_only("xread_bad_fd", [] {
        char b[4];
        ssize_t r = S_xread(-1, b, 4);
        return std::to_string(r) + " errno=" + std::to_string(errno);
    });
    client_only("fd_passing", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        int m = tagged_memfd("passed");
        bool ok = S_send_fd(sv[0], m);
        close(m);
        // The sender's payload is 1 byte; recv_fd wants the daemon's 4, so feed 3 more.
        S_xwrite(sv[0], "\0\0\0", 3);
        int fd = S_recv_fd(sv[1]);
        bool bad = S_send_fd(sv[0], -5);
        int e = errno;
        close(sv[0]);
        close(sv[1]);
        return std::to_string(ok) + " " + describe_fd(fd) + " bad=" + std::to_string(bad) + " errno=" + std::to_string(e);
    });
    client_only("recv_fd_eof", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        close(sv[0]);
        int fd = S_recv_fd(sv[1]);
        close(sv[1]);
        return describe_fd(fd);
    });
}

static void file_scenarios() {
    const char *inputs[] = {
        "plain\nline two\n",
        "  lead\ttab  \r\n\r\n   \n",
        "no newline at end",
        "",
        "a\0hidden\nb\n",
        "trail   \n\n\nx",
        "x \0\n",  // a NUL right before the newline is not whitespace
    };
    for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        for (bool trim : {false, true}) {
            std::string name = "readline_" + std::to_string(i) + (trim ? "_trim" : "");
            const char *in = inputs[i];
            size_t len = i == 4 ? 11 : i == 6 ? 4 : strlen(in);
            client_only(name.c_str(), [in, len, trim] {
                FILE *fp = fmemopen((void *) in, len ? len : 1, "r");
                if (len == 0) fgetc(fp);
                std::string r;
                file_readline(trim, fp, [&](std::string_view l) {
                    r += "<" + hex(std::string(l)) + ">";
                    return true;
                });
                fclose(fp);
                return r;
            });
        }
    }
    client_only("readline_long_and_stop", [] {
        std::string body = std::string(5000, 'L') + "\nsecond\nthird\n";
        FILE *fp = fmemopen((void *) body.data(), body.size(), "r");
        std::string r;
        int n = 0;
        file_readline(false, fp, [&](std::string_view l) {
            r += std::to_string(l.size()) + ";";
            return ++n < 2;
        });
        fclose(fp);
        return r;
    });
    client_only("readline_path", [] {
        std::string p = g_root + "/lines.txt";
        FILE *f = fopen(p.c_str(), "w");
        fputs("k=v\n  spaced  \n", f);
        fclose(f);
        std::string r;
        file_readline(true, p.c_str(), [&](std::string_view l) {
            r += "[" + std::string(l) + "]";
            return true;
        });
        file_readline((g_root + "/missing").c_str(), [&](std::string_view) {
            r += "!";
            return true;
        });
        return r;
    });
    client_only("ptrace_message", [] {
        bool a = kernel_keeps_ptrace_message();
        bool b = kernel_keeps_ptrace_message();
        return std::to_string(a) + std::to_string(b);
    });
}

#ifndef OLD_IMPL
// syscr of the calling thread: what /proc/self/io of an app adds up, without the fake daemon's thread.
static long thread_syscr() {
    char b[512];
    int fd = open("/proc/thread-self/io", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof(b) - 1) : -1;
    if (fd >= 0) close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    const char *p = strstr(b, "syscr: ");
    return p ? atol(p + 7) : -1;
}

// Reads the kernel counts for `f` alone, less the read of one measurement.
static long counted_reads(const std::function<void()> &f) {
    long a = thread_syscr(), b = thread_syscr();
    f();
    long c = thread_syscr();
    return (c - b) - (b - a);
}

// Requests the C++ reference never had: checked here against fixed expectations.
static void extra_scenarios() {
    // A ReadModules reply for 4 modules is 13 xreads on the daemon socket; recv keeps them out of
    // the app's syscr.
    client_only("xread_not_counted", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        size_t n = 4;
        S_xwrite(sv[0], &n, sizeof(n));
        for (const char *m : {"m1", "m2", "m3", "m4"}) {
            S_write_string(sv[0], m);
            uint8_t on = 1;
            S_xwrite(sv[0], &on, 1);
        }
        std::string got;
        long reads = counted_reads([&] {
            size_t count = S_read_usize(sv[1]);
            for (size_t i = 0; i < count; i++) got += S_read_string(sv[1]) + std::to_string(S_read_u8(sv[1]));
        });
        close(sv[0]);
        close(sv[1]);
        return got + " syscr+" + std::to_string(reads);
    });
    // recv() with length 0 waits for data on an empty socket; read() returned 0 at once.
    client_only("xread_zero_len", [] {
        int sv[2];
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
        struct timeval tv = {1, 0};
        setsockopt(sv[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        char b[1];
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        ssize_t r = S_xread(sv[1], b, 0);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        close(sv[0]);
        close(sv[1]);
        return std::to_string(r) + (ms < 500 ? " at once" : " after the timeout");
    });

    const std::string name_a = "modA", name_b = "mod_b";
    for (int ack : {1, 0}) {
        scenario(ack ? "zygote_restart" : "zygote_restart_refused", {accept_(), expect(1), send_(u8(ack)), end_()}, [] {
            zygiskd::ZygoteRestart();
            return std::string("void");
        });
    }
    scenario("report_module_loads",
             {accept_(), expect(1 + 8 + 3 + 8 + (8 + 4 + 1) + (8 + 5 + 1)), send_(u8(1)), end_()}, [] {
                 const char *names[] = {"modA", "mod_b"};
                 const uint8_t codes[] = {ZKD_LOAD_LOADED, ZKD_LOAD_NO_ENTRY};
                 return std::to_string(zkd_report_module_loads("app", names, codes, nullptr, 2));
             });
    scenario("report_module_loads_refused", {accept_(), expect(1 + 8 + 13 + 8), send_(u8(0)), end_()}, [] {
        return std::to_string(zkd_report_module_loads("system_server", nullptr, nullptr, nullptr, 0));
    });
    // ReadModulesUid (17) with uid 10123: every entry listed, the fd only when allowed.
    auto list_modules = [] {
        auto ms = zygiskd::ReadModules(10123);
        std::string r = std::to_string(ms.size()) + ":";
        for (auto &m : ms) r += " [" + m.name + "]=" + describe_fd(m.memfd, false);
        return r;
    };
    scenario("modules_two",
             {accept_(), expect(1 + 4), send_(usize(2) + str("alpha") + u8(1)), sendfd(tagged_memfd("A")),
              send_(str("beta") + u8(1)), sendfd(tagged_memfd("B")), end_()},
             list_modules);
    scenario("modules_scoped",
             {accept_(), expect(1 + 4), send_(usize(3) + str("a") + u8(1)), sendfd(tagged_memfd("A")),
              send_(str("off") + u8(0) + str("c") + u8(1)), sendfd(tagged_memfd("C")), end_()},
             list_modules);
    scenario("modules_empty", {accept_(), expect(1 + 4), send_(usize(0)), end_()}, list_modules);
    scenario("modules_too_many", {accept_(), expect(1 + 4), send_(usize(4097)), end_()}, list_modules);
    scenario("modules_second_fd_missing",
             {accept_(), expect(1 + 4), send_(usize(3) + str("a") + u8(1)), sendfd(tagged_memfd("A")),
              send_(str("b") + u8(1)), sendnofd(), end_()},
             list_modules);
    scenario("report_module_loads2", {accept_(), expect(1 + 8 + 3 + 8 + (8 + 4 + 1 + 4)), send_(u8(1)), end_()}, [] {
        const char *names[] = {"modA"};
        const uint8_t codes[] = {ZKD_LOAD_LOADED};
        const uint32_t costs[] = {1234};
        return std::to_string(zkd_report_module_loads("app", names, codes, costs, 1));
    });
    // CacheMountNamespace waits for the daemon's answer (both snapshots cached, or not).
    auto cache_ns = [] { return std::to_string(zkd_cache_mount_namespace(4242)); };
    scenario("cache_ns_ack", {accept_(), expect(1 + 4), send_(u8(1)), end_()}, cache_ns);
    scenario("cache_ns_refused", {accept_(), expect(1 + 4), send_(u8(0)), end_()}, cache_ns);
    scenario("cache_ns_no_answer", {accept_(), expect(1 + 4), end_()}, cache_ns);
    auto plan = [] {
        auto p = zygiskd::GetZnPlan("com.example", "/system/bin/app_process64", 1);
        std::string r = std::to_string(p.size()) + ":";
        for (auto &e : p) r += " [" + e.lib_path + "]=" + describe_fd(e.lib_fd, false);
        return r;
    };
    // A count no daemon sends: rejected at once instead of one receive (and log line) per entry.
    scenario("zn_plan_implausible_count",
             {accept_(), expect(1 + 8 + 11 + 8 + 25), send_(usize(1000000)), end_()}, plan);
    // Entry 2's fd payload arrives short (1 of 4 bytes): the stream is out of sync, so parsing
    // stops there instead of reading 998 more "entries" out of the wrong bytes.
    scenario("zn_plan_desync",
             {accept_(), expect(1 + 8 + 11 + 8 + 25),
              send_(usize(1000) + str("/m/one.so") + u8(1)), sendfd(tagged_memfd("one")),
              send_(str("/m/two.so") + u8(0) + std::string(1, '\x01')), end_()},
             plan);
}
#endif

int main(int argc, char **argv) {
    char tmpl[] = "/tmp/kz-common-XXXXXX";
#ifndef OLD_IMPL
    // `t_new extra <dir>`: only the requests the reference does not have.
    if (argc > 2 && strcmp(argv[1], "extra") == 0) {
        g_root = argv[2];
        extra_scenarios();
        return 0;
    }
#endif
    g_root = argc > 1 ? argv[1] : mkdtemp(tmpl);
    socket_scenarios();
    file_scenarios();
    daemon_scenarios();
    return 0;
}
