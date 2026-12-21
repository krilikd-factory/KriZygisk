#include <android/dlext.h>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/system_properties.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "daemon.hpp"
#include "fwd_config.hpp"
#include "init_bridge_protocol.hpp"
#include "logging.hpp"
#include "main.hpp"
#include "misc.hpp"
#include "utils.hpp"
#include "zkd_socket.h"


// --- ZN modules in native services (TraceMode::ZN_OTHER), ported from NyaZygisk b0e1477,
// ca09bcd and 75d111d. The service is a fresh exec halted by the monitor; its own linker
// namespace cannot read the work directory, so the library and the module files travel as
// descriptors: libzygisk.so over SCM_RIGHTS into a socket the target opens itself, then
// android_dlopen_ext(USE_LIBRARY_FD), and the module plan over a bootstrap socketpair that
// entry() reads (zn::loadModulesFromBootstrapFd).
namespace {

bool read_local_config_value(const char *key, std::string &out) {
    out.clear();
    const std::string path = zygiskd::GetTmpPath() + "/config.prop";
    FILE *fp = fopen(path.c_str(), "re");
    if (!fp) return false;
    const size_t key_len = strlen(key);
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), fp) != nullptr) {
        char *end = line + strlen(line);
        while (end > line &&
               (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) {
            *--end = '\0';
        }
        if (strncmp(line, key, key_len) == 0 && line[key_len] == '=') {
            out = line + key_len + 1;
            found = true;
        }
    }
    fclose(fp);
    return found;
}

// Parses config.prop into the bitmask entry() takes as a forwarded config, so the injected
// zygote / system_server (and their forks) never open config.prop themselves -- the root ptracer
// is the only reader (NyaZygisk v2.7-460). Returns 0 when config.prop cannot be read, which
// leaves the injector to read the file itself, i.e. the previous behaviour.
// What the last injection was handed, in the root-only work directory: logcat on some ROMs
// drops INFO lines, so this is how a device check reads the forwarded switches back.
static void write_forwarded_status(uint32_t bits) {
    const std::string path = zygiskd::GetTmpPath() + "/fwd_config.status";
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char line[96];
    const int n = snprintf(line, sizeof(line), "word=0x%08x bisect=0x%x time=%ld\n",
                           static_cast<unsigned>(bits),
                           static_cast<unsigned>(bits & fwd_config::kBisectMask),
                           static_cast<long>(time(nullptr)));
    if (n > 0) (void) !write(fd, line, static_cast<size_t>(n));
    close(fd);
}

uint32_t encode_forwarded_config() {
    const std::string path = zygiskd::GetTmpPath() + "/config.prop";
    if (access(path.c_str(), R_OK) != 0) return 0;
    std::string v;
    uint32_t bits = fwd_config::kSentinel;
    if (read_local_config_value("anonymous_memory", v) && v == "1") bits |= fwd_config::kAnonMem;
    if (read_local_config_value("custom_linker", v) && v == "1") bits |= fwd_config::kCustomLinker;
    // The cover is on unless config.prop opts out; mirrors is_memfd_cover_enabled() in clean.cpp.
    if (!(read_local_config_value("memfd_cover", v) && v == "0")) bits |= fwd_config::kMemfdCover;
    uint32_t eng = fwd_config::kEngineYukiPlt;
    if (read_local_config_value("plt_engine", v)) {
        if (v == "lsplt") {
            eng = fwd_config::kEngineLsplt;
        } else if (v == "bytehook") {
            eng = fwd_config::kEngineByteHook;
        }
    }
    bits |= (eng << fwd_config::kEngineShift) & fwd_config::kEngineMask;
    // Read here, by the root monitor, so the key never sits in the injected library; what was
    // forwarded is in fwd_config.status (logcat drops INFO lines on some ROMs).
    if (read_local_config_value("debug_bisect", v)) {
        bits |= fwd_config::bisect_from_letters(v.c_str()) & fwd_config::kBisectMask;
    }
    write_forwarded_status(bits);
    return bits;
}

std::string read_proc_selinux_ctx(pid_t pid) {
    const std::string path = "/proc/" + int_to_string(pid) + "/attr/current";
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[256] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return {};
    while (n > 0 && (buf[n - 1] == '\0' || buf[n - 1] == '\n' || buf[n - 1] == '\r')) --n;
    return std::string(buf, static_cast<size_t>(n));
}

bool set_thread_sockcreate(const char *ctx) {
    const char *val = (ctx && ctx[0] != '\0') ? ctx : "\n";
    const size_t len = (ctx && ctx[0] != '\0') ? strlen(ctx) : 1;
    int fd = open("/proc/thread-self/attr/sockcreate", O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        const std::string fallback =
            "/proc/self/task/" + int_to_string(gettid()) + "/attr/sockcreate";
        fd = open(fallback.c_str(), O_WRONLY | O_CLOEXEC);
    }
    if (fd < 0) return false;
    ssize_t wrote = write(fd, val, len);
    close(fd);
    return wrote == static_cast<ssize_t>(len);
}

// A socketpair labelled as the target, so the service may use the end it is handed.
bool create_socketpair_in_ctx(int domain, int type, int sv[2], const std::string &ctx) {
    const bool selinux_on = !ctx.empty() && access("/sys/fs/selinux/enforce", F_OK) == 0;
    bool set_ctx = selinux_on && set_thread_sockcreate(ctx.c_str());
    int rc = socketpair(domain, type, 0, sv);
    int saved = errno;
    if (set_ctx) (void) set_thread_sockcreate(nullptr);
    errno = saved;
    if (rc == 0) return true;
    if (set_ctx) return socketpair(domain, type, 0, sv) == 0;
    return false;
}


// Holds every other thread of `leader` in a ptrace stop while a remote call runs in it, so none
// can hold the linker's or libc's locks the call needs (init has a property service thread on
// current Android). Threads that cannot be stopped are left running.
class ScopedThreadQuiesce {
public:
    explicit ScopedThreadQuiesce(pid_t leader) : leader_(leader) {
        const std::string task_dir = "/proc/" + int_to_string(leader) + "/task";
        DIR *dir = opendir(task_dir.c_str());
        if (!dir) return;
        struct dirent *de = nullptr;
        while ((de = readdir(dir)) != nullptr) {
            if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
            char *end = nullptr;
            long val = strtol(de->d_name, &end, 10);
            if (!end || *end != '\0' || val <= 0) continue;
            const auto tid = static_cast<pid_t>(val);
            if (tid == leader_) continue;
            if (ptrace(PTRACE_SEIZE, tid, 0, 0) != 0) continue;
            if (ptrace(PTRACE_INTERRUPT, tid, 0, 0) != 0) {
                ptrace(PTRACE_DETACH, tid, 0, 0);
                continue;
            }
            bool stopped = false;
            int st = 0;
            for (;;) {
                if (waitpid(tid, &st, __WALL) == -1) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (WIFEXITED(st) || WIFSIGNALED(st)) break;
                if (WIFSTOPPED(st)) {
                    if ((st >> 16) == PTRACE_EVENT_STOP || WSTOPSIG(st) == SIGSTOP) {
                        stopped = true;
                        break;
                    }
                    int sig = (st >> 16) == 0 ? WSTOPSIG(st) : 0;
                    if (sig == SIGSTOP || sig == SIGTRAP) sig = 0;
                    if (ptrace(PTRACE_CONT, tid, 0, sig) != 0) break;
                }
            }
            if (stopped) {
                paused_.push_back(tid);
            } else {
                ptrace(PTRACE_DETACH, tid, 0, 0);
            }
        }
        closedir(dir);
    }

    ~ScopedThreadQuiesce() {
        for (pid_t tid : paused_) ptrace(PTRACE_DETACH, tid, 0, 0);
    }

    ScopedThreadQuiesce(const ScopedThreadQuiesce &) = delete;
    ScopedThreadQuiesce &operator=(const ScopedThreadQuiesce &) = delete;

private:
    pid_t leader_;
    std::vector<pid_t> paused_;
};

}  // namespace

// Pushes arguments below the interrupted frame and wipes them again when the call is done.
struct RemoteStackCleaner {
    int pid;
    std::vector<std::pair<uintptr_t, size_t>> regions;

    uintptr_t push(struct user_regs_struct &target_regs, const char *str) {
        const size_t len = strlen(str) + 1;
        const uintptr_t addr = push_string(pid, target_regs, str);
        if (addr != 0) {
            regions.emplace_back(addr, len);
        }
        return addr;
    }

    uintptr_t push_raw(struct user_regs_struct &target_regs, const void *data, size_t len) {
        const uintptr_t addr = push_bytes(pid, target_regs, data, len);
        if (addr != 0) {
            regions.emplace_back(addr, len);
        }
        return addr;
    }

    ~RemoteStackCleaner() {
        if (regions.empty()) return;
        size_t max_len = 0;
        for (const auto &[addr, len] : regions) {
            (void) addr;
            if (len > max_len) max_len = len;
        }
        std::vector<uint8_t> zeros(max_len, 0);
        for (const auto &[addr, len] : regions) {
            write_proc(pid, addr, zeros.data(), len);
        }
    }
};

/**
 * @brief TraceMode::ZN_OTHER: loads the ZN modules planned for a native service.
 *
 * Called with the target halted at its entry point (inject_before_start). Returns true with
 * *loaded false when no module asks for this program, so the caller resumes it untouched.
 */
// One descriptor over the bootstrap stream with a 4-byte payload: the injector reads it with
// zkd_recv_fd, which waits for sizeof(int) bytes (MSG_WAITALL). zkd_send_fd's 1-byte payload
// is for the daemon's reader; on this stream it would make recv_fds swallow the next 3 bytes of
// the plan (upstream ca09bcd, the 1-vs-4 byte mismatch).
static bool send_plan_fd(int sock, int fd) {
    int payload = 0;
    struct iovec iov{.iov_base = &payload, .iov_len = sizeof(payload)};
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } ctrl{};
    struct msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = ctrl.buf;
    msg.msg_controllen = sizeof(ctrl.buf);
    auto *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &fd, sizeof(int));
    ssize_t n;
    do n = sendmsg(sock, &msg, MSG_NOSIGNAL); while (n < 0 && errno == EINTR);
    return n == (ssize_t) sizeof(payload);
}

static bool inject_zn_other(int pid, struct user_regs_struct &regs, const char *lib_path,
                            RemoteStackCleaner &stack_cleaner, const std::vector<MapInfo> &map,
                            const std::vector<MapInfo> &local_map, void *libc_return_addr) {
    std::string proc_path = get_program(pid);
    constexpr std::string_view kDeleted = " (deleted)";
    if (proc_path.size() > kDeleted.size() &&
        proc_path.compare(proc_path.size() - kDeleted.size(), kDeleted.size(), kDeleted) == 0) {
        proc_path.resize(proc_path.size() - kDeleted.size());
    }
    const auto slash = proc_path.rfind('/');
    const std::string proc_name =
        (slash == std::string::npos) ? proc_path : proc_path.substr(slash + 1);

    auto plan = zygiskd::GetZnFilePlan(proc_name, proc_path, 5);
    if (plan.empty()) {
        LOGI("ZN_OTHER: no ZN module for pid %d (%s), leaving it untouched", pid,
             proc_path.c_str());
        return true;
    }

    auto socket_fn = find_func_addr(pid, local_map, map, "libc.so", "socket");
    auto bind_fn = find_func_addr(pid, local_map, map, "libc.so", "bind");
    auto recvmsg_fn = find_func_addr(pid, local_map, map, "libc.so", "recvmsg");
    auto close_fn = find_func_addr(pid, local_map, map, "libc.so", "close");
    auto dlopen_ext_fn = find_func_addr(pid, local_map, map, "libdl.so", "android_dlopen_ext");
    auto dlsym_fn = find_func_addr(pid, local_map, map, "libdl.so", "dlsym");
    auto dlerror_fn = find_func_addr(pid, local_map, map, "libdl.so", "dlerror");
    if (!socket_fn || !bind_fn || !recvmsg_fn || !close_fn || !dlopen_ext_fn || !dlsym_fn) {
        LOGE("ZN_OTHER: pid %d lacks the libc/libdl symbols the bootstrap needs", pid);
        return false;
    }
    const auto ret_addr = reinterpret_cast<uintptr_t>(libc_return_addr);

    UniqueFd local_lib_fd(open(lib_path, O_RDONLY | O_CLOEXEC));
    if (local_lib_fd.get() < 0) {
        PLOGE("ZN_OTHER: open %s", lib_path);
        return false;
    }
    const std::string target_ctx = read_proc_selinux_ctx(pid);
    int boot_sv[2] = {-1, -1};
    if (!create_socketpair_in_ctx(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, boot_sv, target_ctx)) {
        PLOGE("ZN_OTHER: bootstrap socketpair");
        return false;
    }
    UniqueFd boot_host_fd(boot_sv[0]);
    UniqueFd boot_remote_fd(boot_sv[1]);

    // A module with a companion gets a broker socket the daemon answers on, as the zygote
    // path does: the service itself may not reach the daemon's socket.
    std::vector<int> broker_fds(plan.size(), -1);
    struct BrokerCloser {
        std::vector<int> &fds;
        ~BrokerCloser() {
            for (int fd : fds)
                if (fd >= 0) close(fd);
        }
    } broker_closer{broker_fds};
    for (size_t i = 0; i < plan.size(); ++i) {
        if (!plan[i].companion) continue;
        int bsv[2] = {-1, -1};
        if (!create_socketpair_in_ctx(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, bsv, target_ctx)) continue;
        struct timeval tv{.tv_sec = 3, .tv_usec = 0};
        setsockopt(bsv[0], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (zygiskd::RegisterZnCompanionBroker(plan[i].lib_path, bsv[1])) {
            broker_fds[i] = bsv[0];
        } else {
            close(bsv[0]);
        }
        close(bsv[1]);
    }

    // 1. The target opens and binds an abstract datagram socket.
    std::vector<long> args{AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0};
    bool call_ok = false;
    auto rsock_ret = remote_call(pid, regs, reinterpret_cast<uintptr_t>(socket_fn), ret_addr, args,
                                 &call_ok);
    if (!call_ok || static_cast<int>(rsock_ret) < 0) {
        LOGE("ZN_OTHER: remote socket() failed");
        return false;
    }
    const int rsock = static_cast<int>(rsock_ret);
    auto close_remote_fd = [&](int rfd) {
        if (rfd < 0) return;
        std::vector<long> cargs{rfd};
        (void) remote_call(pid, regs, reinterpret_cast<uintptr_t>(close_fn), ret_addr, cargs);
    };

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const int nlen =
        snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, "zn_boot_%d_%d", getpid(), pid);
    const auto addrlen = static_cast<socklen_t>(sizeof(sa_family_t) + 1 + nlen);
    auto remote_addr = stack_cleaner.push_raw(regs, &addr, sizeof(addr));
    if (!remote_addr) {
        close_remote_fd(rsock);
        return false;
    }
    args = {rsock, static_cast<long>(remote_addr), static_cast<long>(addrlen)};
    call_ok = false;
    auto bind_ret =
        remote_call(pid, regs, reinterpret_cast<uintptr_t>(bind_fn), ret_addr, args, &call_ok);
    if (!call_ok || static_cast<int>(bind_ret) != 0) {
        LOGE("ZN_OTHER: remote bind() failed");
        close_remote_fd(rsock);
        return false;
    }

    // 2. We send it the library and the bootstrap end.
    int lsock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (lsock < 0) {
        PLOGE("ZN_OTHER: local socket");
        close_remote_fd(rsock);
        return false;
    }
    uint8_t send_byte = 1;
    struct iovec siov{.iov_base = &send_byte, .iov_len = sizeof(send_byte)};
    union {
        char buf[CMSG_SPACE(sizeof(int) * 2)];
        struct cmsghdr align;
    } sctrl{};
    struct msghdr smsg{};
    smsg.msg_name = &addr;
    smsg.msg_namelen = addrlen;
    smsg.msg_iov = &siov;
    smsg.msg_iovlen = 1;
    smsg.msg_control = sctrl.buf;
    smsg.msg_controllen = sizeof(sctrl.buf);
    auto *scmsg = CMSG_FIRSTHDR(&smsg);
    scmsg->cmsg_level = SOL_SOCKET;
    scmsg->cmsg_type = SCM_RIGHTS;
    scmsg->cmsg_len = CMSG_LEN(sizeof(int) * 2);
    const int fds_to_send[2] = {local_lib_fd.get(), boot_remote_fd.get()};
    memcpy(CMSG_DATA(scmsg), fds_to_send, sizeof(fds_to_send));
    smsg.msg_controllen = scmsg->cmsg_len;
    ssize_t sent = sendmsg(lsock, &smsg, 0);
    int send_errno = errno;
    close(lsock);
    local_lib_fd = UniqueFd();
    boot_remote_fd = UniqueFd();
    if (sent != static_cast<ssize_t>(sizeof(send_byte))) {
        errno = send_errno;
        PLOGE("ZN_OTHER: sendmsg SCM_RIGHTS");
        close_remote_fd(rsock);
        return false;
    }

    // 3. The target receives them.
    uint32_t dummy_rx = 0;
    auto remote_dummy = stack_cleaner.push_raw(regs, &dummy_rx, sizeof(dummy_rx));
    struct iovec riov{.iov_base = reinterpret_cast<void *>(remote_dummy),
                      .iov_len = sizeof(dummy_rx)};
    auto remote_iov = stack_cleaner.push_raw(regs, &riov, sizeof(riov));
    std::array<char, CMSG_SPACE(sizeof(int) * 2)> rctrl{};
    auto remote_cmsg = stack_cleaner.push_raw(regs, rctrl.data(), rctrl.size());
    struct msghdr rmsg{};
    rmsg.msg_iov = reinterpret_cast<struct iovec *>(remote_iov);
    rmsg.msg_iovlen = 1;
    rmsg.msg_control = reinterpret_cast<void *>(remote_cmsg);
    rmsg.msg_controllen = rctrl.size();
    auto remote_rmsg = stack_cleaner.push_raw(regs, &rmsg, sizeof(rmsg));
    if (!remote_dummy || !remote_iov || !remote_cmsg || !remote_rmsg) {
        close_remote_fd(rsock);
        return false;
    }
    args = {rsock, static_cast<long>(remote_rmsg), MSG_CMSG_CLOEXEC};
    call_ok = false;
    auto recvd =
        remote_call(pid, regs, reinterpret_cast<uintptr_t>(recvmsg_fn), ret_addr, args, &call_ok);
    close_remote_fd(rsock);
    if (!call_ok || static_cast<ssize_t>(recvd) != 1) {
        LOGE("ZN_OTHER: remote recvmsg() failed (ret=%zd)", static_cast<ssize_t>(recvd));
        return false;
    }
    struct msghdr out_msg{};
    if (read_proc(pid, remote_rmsg, &out_msg, sizeof(out_msg)) !=
            static_cast<ssize_t>(sizeof(out_msg)) ||
        read_proc(pid, remote_cmsg, rctrl.data(), rctrl.size()) !=
            static_cast<ssize_t>(rctrl.size())) {
        return false;
    }
    out_msg.msg_control = rctrl.data();
    out_msg.msg_controllen = std::min(static_cast<size_t>(out_msg.msg_controllen), rctrl.size());
    auto *rcmsg = CMSG_FIRSTHDR(&out_msg);
    if (!rcmsg || rcmsg->cmsg_level != SOL_SOCKET || rcmsg->cmsg_type != SCM_RIGHTS ||
        rcmsg->cmsg_len < CMSG_LEN(sizeof(int) * 2)) {
        LOGE("ZN_OTHER: target did not receive the descriptors (flags=0x%x)", out_msg.msg_flags);
        return false;
    }
    int passed_fds[2] = {-1, -1};
    memcpy(passed_fds, CMSG_DATA(rcmsg), sizeof(passed_fds));
    const int remote_lib_fd = passed_fds[0];
    const int remote_boot_fd = passed_fds[1];
    if (remote_lib_fd < 0 || remote_boot_fd < 0) {
        close_remote_fd(remote_lib_fd);
        close_remote_fd(remote_boot_fd);
        return false;
    }

    // 4. android_dlopen_ext(USE_LIBRARY_FD). The return address sits inside the target's own
    // executable, so bionic resolves the caller to its default namespace instead of libc's.
    auto remote_lib_name = stack_cleaner.push(regs, "libzygisk.so");
    android_dlextinfo dlext{};
    dlext.flags = ANDROID_DLEXT_USE_LIBRARY_FD;
    dlext.library_fd = remote_lib_fd;
    auto remote_dlext = stack_cleaner.push_raw(regs, &dlext, sizeof(dlext));
    if (!remote_lib_name || !remote_dlext) {
        close_remote_fd(remote_lib_fd);
        close_remote_fd(remote_boot_fd);
        return false;
    }
    void *dlopen_ret = find_module_return_addr(map, proc_path);
    if (dlopen_ret == nullptr && !proc_name.empty()) dlopen_ret = find_module_return_addr(map, proc_name);
    if (dlopen_ret == nullptr) {
        LOGW("ZN_OTHER: no return address in %s, using libc's", proc_path.c_str());
        dlopen_ret = libc_return_addr;
    }
    args = {static_cast<long>(remote_lib_name), RTLD_NOW, static_cast<long>(remote_dlext)};
    call_ok = false;
    auto handle = remote_call(pid, regs, reinterpret_cast<uintptr_t>(dlopen_ext_fn),
                              reinterpret_cast<uintptr_t>(dlopen_ret), args, &call_ok);
    if (!call_ok) {
        LOGE("ZN_OTHER: android_dlopen_ext did not return cleanly in pid %d", pid);
        return false;
    }
    close_remote_fd(remote_lib_fd);
    if (handle == 0) {
        close_remote_fd(remote_boot_fd);
        if (dlerror_fn) {
            args.clear();
            call_ok = false;
            auto err_addr = remote_call(pid, regs, reinterpret_cast<uintptr_t>(dlerror_fn),
                                        ret_addr, args, &call_ok);
            if (call_ok && err_addr != 0) {
                LOGE("ZN_OTHER: dlopen error: %s",
                     read_remote_cstring(pid, static_cast<uintptr_t>(err_addr), 1024).c_str());
            }
        }
        return false;
    }

    // 5. dlsym(handle, "entry").
    auto remote_entry_str = stack_cleaner.push(regs, "entry");
    if (!remote_entry_str) {
        close_remote_fd(remote_boot_fd);
        return false;
    }
    args = {static_cast<long>(handle), static_cast<long>(remote_entry_str)};
    call_ok = false;
    auto entry_fn =
        remote_call(pid, regs, reinterpret_cast<uintptr_t>(dlsym_fn), ret_addr, args, &call_ok);
    if (!call_ok || entry_fn == 0) {
        LOGE("ZN_OTHER: no 'entry' symbol in the injected library");
        close_remote_fd(remote_boot_fd);
        return false;
    }

    // The mapping of the library, as in execute_remote_injection.
    auto new_map = MapInfo::Scan(int_to_string(pid));
    void *start_addr = nullptr;
    size_t block_size = 0;
    dev_t lib_dev = 0;
    ino_t lib_inode = 0;
    for (const auto &info : new_map) {
        if (info.inode != 0 && info.path.find("libzygisk.so") != std::string::npos) {
            lib_dev = info.dev;
            lib_inode = info.inode;
            break;
        }
    }
    if (lib_inode != 0) {
        uintptr_t min_start = UINTPTR_MAX, max_end = 0;
        for (const auto &info : new_map) {
            if (info.dev != lib_dev || info.inode != lib_inode) continue;
            if (info.start < min_start) min_start = info.start;
            if (info.end > max_end) max_end = info.end;
        }
        if (min_start < max_end) {
            start_addr = reinterpret_cast<void *>(min_start);
            block_size = max_end - min_start;
        }
    }

    // 6. The plan goes into the bootstrap socket before entry() runs: it is small, so the
    // socket buffer holds all of it and the single-threaded tracer needs no writer thread.
    std::string cfg_val;
    const uint8_t anon_mem =
        (read_local_config_value("anonymous_memory", cfg_val) && cfg_val == "1") ? 1 : 0;
    const uint8_t custom_linker =
        (read_local_config_value("custom_linker", cfg_val) && cfg_val == "1") ? 1 : 0;
    uint8_t plt_engine = 0;
    if (read_local_config_value("plt_engine", cfg_val)) {
        if (cfg_val == "lsplt") {
            plt_engine = 2;
        } else if (cfg_val == "bytehook") {
            plt_engine = 1;
        }
    }
    const int bfd = boot_host_fd.get();
    struct timeval btv{.tv_sec = 5, .tv_usec = 0};
    setsockopt(bfd, SOL_SOCKET, SO_SNDTIMEO, &btv, sizeof(btv));
    setsockopt(bfd, SOL_SOCKET, SO_RCVTIMEO, &btv, sizeof(btv));
    // On unless config.prop opts out; see is_memfd_cover_enabled() in clean.cpp.
    const uint8_t memfd_cover =
        (read_local_config_value("memfd_cover", cfg_val) && cfg_val == "0") ? 0 : 1;
    const uint8_t hdr[4] = {anon_mem, custom_linker, plt_engine, memfd_cover};
    bool boot_ok = zkd_xwrite(bfd, hdr, sizeof(hdr)) == sizeof(hdr) &&
                   zkd_write_usize(bfd, plan.size());
    for (size_t i = 0; boot_ok && i < plan.size(); ++i) {
        const auto &item = plan[i];
        boot_ok = zkd_write_string(bfd, item.lib_path.data(), item.lib_path.size()) &&
                  zkd_write_u8(bfd, item.companion ? 1 : 0) && send_plan_fd(bfd, item.lib_fd.get());
        if (boot_ok && item.companion) {
            const bool has_broker = broker_fds[i] >= 0;
            boot_ok = zkd_write_u8(bfd, has_broker ? 1 : 0) &&
                      (!has_broker || send_plan_fd(bfd, broker_fds[i]));
        }
    }
    if (!boot_ok) {
        LOGE("ZN_OTHER: failed to queue the module plan for pid %d", pid);
        close_remote_fd(remote_boot_fd);
        return false;
    }

    // 7. entry(start, size, boot fd, ZN_OTHER, 0). The config travels over the bootstrap socket
    // for ZN_OTHER, so the forwarded-config argument is left unset (no sentinel).
    args = {static_cast<long>(reinterpret_cast<uintptr_t>(start_addr)),
            static_cast<long>(block_size), static_cast<long>(remote_boot_fd),
            static_cast<long>(TraceMode::ZN_OTHER), 0L};
    bool entry_returned = false;
    remote_call(pid, regs, entry_fn, ret_addr, args, &entry_returned);
    if (!entry_returned) {
        LOGE("ZN_OTHER: the injector's entry did not return cleanly in pid %d", pid);
        return false;
    }

    // 8. entry() wrote one result per module and closed its end.
    size_t loaded_count = 0;
    for (size_t i = 0; i < plan.size(); ++i) {
        size_t len = 0;
        char *reported = zkd_read_string(bfd, &len);
        if (reported == nullptr || len == 0) {
            free(reported);
            break;
        }
        const bool loaded = zkd_read_u8(bfd) != 0;
        if (loaded) loaded_count++;
        zygiskd::ReportZnModule(std::string(reported, len), loaded);
        free(reported);
    }
    LOGI("ZN_OTHER: %zu of %zu ZN module(s) loaded into pid %d (%s)", loaded_count, plan.size(),
         pid, proc_path.c_str());
    return true;
}

/**
 * @brief Shared logic to remotely load and initialize the injector library.
 */
static bool execute_remote_injection(int pid, struct user_regs_struct &regs, const char *lib_path,
                                     TraceMode mode) {

#if defined(__aarch64__)
    // Clear the BTYPE field (bits 10 and 11) in PSTATE.
    // Whatever indirect branch the tracee last took may have left BTYPE at 0b11.
    // If we jump into BTI-protected bionic libraries (like libdl.so) with BTYPE=0b11,
    // the CPU will throw a Branch Target Exception (SIGILL). The caller keeps the
    // original PSTATE in its backup, so the tracee still validates its own BTI pad
    // upon final resume.
    regs.pstate &= ~(3ULL << 10);
#endif

    // Reserve red-zone/scratch slack below the interrupted frame before pushing arguments.
    regs.REG_SP = (regs.REG_SP - 256) & ~uintptr_t{0xf};
    RemoteStackCleaner stack_cleaner{pid, {}};

    auto map = MapInfo::Scan(int_to_string(pid));
    auto local_map = MapInfo::Scan();
    auto libc_return_addr = find_module_return_addr(map, "libc.so");
    if (libc_return_addr == nullptr) {
        libc_return_addr = reinterpret_cast<void *>(0xdead0000);
    }

    if (mode == TraceMode::ZN_OTHER) {
        return inject_zn_other(pid, regs, lib_path, stack_cleaner, map, local_map,
                               libc_return_addr);
    }

    // init_agent: a bridge already resident in init (a monitor restart) is reused through
    // dlopen(RTLD_NOLOAD) and only reconfigured; init has no other way to unload it.
    const bool init_agent = mode == TraceMode::INIT_AGENT;
    const int sym_pid = init_agent ? pid : -1;  // init's bootstrap bionic: resolve from its ELF
    std::string resident_bridge;
    if (init_agent) {
        if (find_module_base(map, "libc.so") == nullptr) {
            LOGW("init has no dynamic libc (static init?): no PLT bridge possible");
            return false;
        }
        const std::string suffix = std::string("/") + init_bridge::kBridgeLibName;
        for (const auto &info : map) {
            std::string_view p = info.path;
            if (p.ends_with(" (deleted)")) p.remove_suffix(10);
            if (p.ends_with(suffix)) {
                resident_bridge = std::string(p);
                break;
            }
        }
    }

    // Remotely call dlopen(lib_path, RTLD_NOW)
    LOGV("executing remote call to dlopen(\"%s\")", lib_path);
    auto dlopen_addr = find_func_addr(sym_pid, local_map, map, "libdl.so", "dlopen");
    if (init_agent && is_ptrace_abort_requested()) {
        LOGW("abort requested for PID %d before remote dlopen", pid);
        return false;
    }
    if (dlopen_addr == nullptr) {
        LOGE("could not find address of dlopen in the target process");
        return false;
    }
    std::vector<long> args;
    uintptr_t remote_handle = 0;
    if (!resident_bridge.empty()) {
        auto remote_resident = stack_cleaner.push(regs, resident_bridge.c_str());
        if (remote_resident != 0) {
            args = {(long) remote_resident, (long) (RTLD_NOLOAD | RTLD_NOW)};
            bool noload_ok = false;
            remote_handle = remote_call(pid, regs, (uintptr_t) dlopen_addr,
                                        (uintptr_t) libc_return_addr, args, &noload_ok);
            if (!noload_ok) {
                LOGE("dlopen(RTLD_NOLOAD) did not return cleanly in pid %d", pid);
                return false;
            }
            if (remote_handle != 0) LOGI("init bridge already resident, reconfiguring it");
        }
    }
    if (remote_handle == 0) {
        auto remote_lib_path = stack_cleaner.push(regs, lib_path);
        if (remote_lib_path == 0) return false;
        args = {(long) remote_lib_path, (long) RTLD_NOW};
        bool dlopen_ok = !init_agent;
        remote_handle = remote_call(pid, regs, (uintptr_t) dlopen_addr,
                                    (uintptr_t) libc_return_addr, args,
                                    init_agent ? &dlopen_ok : nullptr);
        if (!dlopen_ok) {
            LOGE("remote dlopen did not return cleanly in pid %d", pid);
            return false;
        }
    }

    if (remote_handle == 0) {
        LOGE("remote dlopen failed");

        auto dlerror_addr = find_func_addr(sym_pid, local_map, map, "libdl.so", "dlerror");
        if (dlerror_addr == nullptr) {
            LOGE("dlerror not found");
            return false;
        }

        // Remotely call dlerror() (takes no arguments)
        args.clear();
        auto dlerror_str_addr =
            remote_call(pid, regs, (uintptr_t) dlerror_addr, (uintptr_t) libc_return_addr, args);

        if (dlerror_str_addr == 0) {
            LOGE("remote call to dlerror returned null");
            return false;
        }

        auto strlen_addr = find_func_addr(local_map, map, "libc.so", "strlen");
        if (strlen_addr == nullptr) {
            LOGE("strlen not found");
            return false;
        }

        // Remotely call strlen(dlerror_str_addr)
        args.clear();
        args.push_back(dlerror_str_addr);
        auto dlerror_len =
            remote_call(pid, regs, (uintptr_t) strlen_addr, (uintptr_t) libc_return_addr, args);

        if (dlerror_len == 0 || dlerror_len > 4096) {
            LOGE("dlerror string length is invalid (%" PRIuPTR ")", dlerror_len);
            return false;
        }

        // Read the actual error string from the target process memory
        std::string err(dlerror_len, '\0');
        read_proc(pid, (uintptr_t) dlerror_str_addr, err.data(), dlerror_len);

        LOGE("dlopen error: %s", err.c_str());
        return false;
    }

    LOGI("successfully loaded library via remote dlopen, handle: 0x%" PRIxPTR, remote_handle);

    // Remotely call dlsym(handle, "entry")
    LOGV("executing remote call to dlsym to find the 'entry' symbol");
    auto dlsym_addr = find_func_addr(sym_pid, local_map, map, "libdl.so", "dlsym");
    if (dlsym_addr == nullptr) {
        LOGE("could not find address of dlsym in the target process");
        return false;
    }
    args.clear();
    auto remote_entry_str = stack_cleaner.push(regs, "entry");
    if (remote_entry_str == 0) return false;
    args.push_back(remote_handle);
    args.push_back((long) remote_entry_str);
    auto injector_entry =
        remote_call(pid, regs, (uintptr_t) dlsym_addr, (uintptr_t) libc_return_addr, args);

    if (injector_entry == 0) {
        LOGE("no 'entry' symbol in the injected library");
        return false;
    }
    LOGI("found injector entry point at address 0x%" PRIxPTR, injector_entry);

    // Find the address range of the injected library to pass to its entry function.
    map = MapInfo::Scan(int_to_string(pid));
    void *start_addr = nullptr;
    size_t block_size = 0;
    // Use the pathname only to identify the library once, then collect its mappings by
    // device and inode. A substring test is not a safe key for the collection pass: a
    // "(deleted)" suffix on a replaced file, or any second mapping whose path merely
    // contains the same basename, would be folded into the range we later unmap.
    // dev+inode names the file itself, and it also excludes anonymous mappings, whose
    // inode is zero.
    dev_t lib_dev = 0;
    ino_t lib_inode = 0;
    const char *lib_base = init_agent ? init_bridge::kBridgeLibName : "libzygisk.so";
    for (const auto &info : map) {
        if (info.inode != 0 && info.path.find(lib_base) != std::string::npos) {
            lib_dev = info.dev;
            lib_inode = info.inode;
            break;
        }
    }
    if (lib_inode != 0) {
        uintptr_t min_start = UINTPTR_MAX;
        uintptr_t max_end = 0;
        for (const auto &info : map) {
            if (info.dev != lib_dev || info.inode != lib_inode) continue;
            if (info.start < min_start) min_start = info.start;
            if (info.end > max_end) max_end = info.end;
        }
        if (min_start < max_end) {
            start_addr = reinterpret_cast<void *>(min_start);
            block_size = max_end - min_start;
        }
    }
    LOGV("found injected library mapped from %p with total size %zu [dev %u:%u inode %lu]",
         start_addr, block_size, major(lib_dev), minor(lib_dev), (unsigned long) lib_inode);

    // Remotely call our entry(start_addr, block_size, path) function
    LOGI("calling the injector's entry function to initialize KriZygisk");
    args.clear();
    args.push_back((uintptr_t) start_addr);
    args.push_back(block_size);
    auto remote_tmp_path = stack_cleaner.push(regs, zygiskd::GetTmpPath().c_str());
    if (remote_tmp_path == 0) return false;
    args.push_back((long) remote_tmp_path);
    args.push_back(mode);
    // The root ptracer is the only config.prop reader: forward the effective switches so the
    // injected zygote / system_server (and their forks) never open config.prop. The init bridge
    // has its own entry() and ignores this extra argument.
    args.push_back(static_cast<long>(init_agent ? 0u : encode_forwarded_config()));
    // entry() returns void, so only `ok` tells a clean return from a crash inside it. A
    // crash there has already damaged the target -- it ran our code on its own stack -- but
    // reporting success would hide that behind an injected process that misbehaves later.
    bool entry_returned = false;
    uintptr_t reported = 0;
    if (init_agent) {
        ScopedThreadQuiesce quiesce(pid);
        reported = remote_call(pid, regs, injector_entry, (uintptr_t) libc_return_addr, args,
                               &entry_returned);
    } else {
        remote_call(pid, regs, injector_entry, (uintptr_t) libc_return_addr, args, &entry_returned);
    }
    if (!entry_returned) {
        LOGE("the injector's entry function did not return cleanly in process %d", pid);
        return false;
    }

    // The bridge's entry() returns 1 once init's exec* slots are patched. Without hooks a
    // freshly loaded bridge is unloaded again, and the monitor traces init as before.
    if (init_agent && static_cast<uint32_t>(reported) == 0) {
        LOGW("init bridge installed no hooks");
        if (resident_bridge.empty()) {
            if (auto dlclose_addr = find_func_addr(pid, local_map, map, "libdl.so", "dlclose")) {
                args = {(long) remote_handle};
                (void) remote_call(pid, regs, (uintptr_t) dlclose_addr,
                                   (uintptr_t) libc_return_addr, args);
            }
        }
        return false;
    }

    return true;
}

/**
 * @brief Injects a shared library into a running process at its main entry point.
 *
 * This function orchestrates the core injection logic. It attaches to the target process,
 * intercepts its execution just before the first instruction, and uses this opportunity
 * to load a shared library (`libzygisk.so`) into the process's address space.
 *
 * The strategy is as follows:
 * 1.  **Parse Kernel Argument Block**: Read the process's stack to find the location of program
 *     arguments, environment variables, and the ELF Auxiliary Vector (auxv).
 * 2.  **Find Entry Point**: From the auxv, extract the `AT_ENTRY` value, which is the memory
 *     address of the program's first executable instruction. The dynamic linker has already
 *     run at this stage, making libraries like `libdl.so` available.
 * 3.  **Hijack Execution**: Overwrite the `AT_ENTRY` value in the process's memory with a
 *     deliberately invalid address. When the process is resumed, it will immediately trigger a
 *     segmentation fault (`SIGSEGV`), which we, as the tracer, can catch. This is a reliable
 *     way to pause the process at the perfect moment.
 * 4.  **execute_remote_injection**: Once the process is paused, we restore the original entry
 * point. We then use `ptrace` to execute functions within the target process's context.
 *     - Remotely call `dlopen()` to load our library.
 *     - Remotely call `dlsym()` to find the address of our library's `entry` function.
 *     - Remotely call our `entry` function to initialize NeoZygisk.
 * 5.  **Restore State**: After injection, restore all CPU registers, which allows the original
 *     entry point to be called when the process is fully resumed.
 *
 * @param pid The Process ID of the target (e.g., Zygote).
 * @param lib_path The absolute path to the shared library to be injected.
 * @return True on successful injection, false otherwise.
 */
bool inject_before_start(int pid, const char *lib_path, TraceMode mode) {
    LOGI("starting early library injection for PID: %d, library: %s", pid, lib_path);

    // Backup of the target's registers, to be restored before detaching.
    struct user_regs_struct regs{}, backup{};
    if (!get_regs(pid, regs)) {
        LOGE("failed to get registers for PID %d, injection aborted", pid);
        return false;
    }

    // --- Step 1 & 2: Parse Kernel Argument Block to Find Entry Point ---
    // The stack pointer (SP) at process startup points to the Kernel Argument Block.
    // We parse this structure to locate argc, argv, envp, and the auxiliary vector (auxv).
    // Ref:
    // https://cs.android.com/android/platform/superproject/main/+/main:bionic/libc/private/KernelArgumentBlock.h
    LOGV("reading kernel argument block from stack pointer: 0x%lx", (unsigned long) regs.REG_SP);
    auto sp = static_cast<uintptr_t>(regs.REG_SP);

    uintptr_t raw_argc = 0;
    if (read_proc(pid, sp, &raw_argc, sizeof(raw_argc)) != static_cast<ssize_t>(sizeof(raw_argc)) ||
        raw_argc > 4096) {
        LOGE("failed to read valid argc from PID %d stack", pid);
        return false;
    }
    int argc = static_cast<int>(raw_argc);

    auto argv = reinterpret_cast<char **>(sp + sizeof(uintptr_t));
    auto envp = argv + argc + 1;

    // Iterate past the environment variables to find the start of the auxiliary vector.
    // The end of envp is marked by a null pointer.
    auto p = envp;
    bool found_env_end = false;
    for (size_t i = 0; i < 4096; ++i) {
        uintptr_t val = 0;
        if (read_proc(pid, (uintptr_t) p, &val, sizeof(val)) != static_cast<ssize_t>(sizeof(val))) {
            LOGE("failed to read envp entry for PID %d", pid);
            return false;
        }
        if (val != 0) {
            p++;
        } else {
            found_env_end = true;
            break;
        }
    }
    if (!found_env_end) {
        LOGE("envp terminator not found within limit for PID %d", pid);
        return false;
    }
    p++;  // Skip the final null pointer to get to auxv.
    auto auxv = reinterpret_cast<ElfW(auxv_t) *>(p);
    LOGV("parsed process startup info: argc=%d, argv=%p, envp=%p, auxv=%p", argc, argv, envp, auxv);

    // Now, scan the auxiliary vector to find AT_ENTRY. This gives us the program's
    // entry address, which is where execution will begin.
    uintptr_t entry_addr = 0;
    uintptr_t addr_of_entry_addr = 0;
    auto v = auxv;
    for (size_t i = 0; i < 4096; ++i) {
        ElfW(auxv_t) buf{};
        if (read_proc(pid, (uintptr_t) v, &buf, sizeof(buf)) != static_cast<ssize_t>(sizeof(buf))) {
            LOGE("failed to read auxv entry for PID %d", pid);
            return false;
        }
        if (buf.a_type == AT_NULL) {
            break;  // End of auxiliary vector.
        }
        if (buf.a_type == AT_ENTRY) {
            entry_addr = (uintptr_t) buf.a_un.a_val;
            addr_of_entry_addr = (uintptr_t) v + offsetof(ElfW(auxv_t), a_un);
            break;
        }
        v++;
    }

    if (entry_addr == 0) {
        LOGE("no AT_ENTRY in the auxiliary vector of PID %d", pid);
        return false;
    }
    LOGI("found program entry point at 0x%" PRIxPTR, entry_addr);

    // --- Step 3: Intercept Entry Point ---
    // Temporarily replace AT_ENTRY with a sentinel address so the process traps at entry.
    LOGV("setting entry point breakpoint to intercept execution");
    // For arm32 compatibility, we set the last bit to the same as the entry address.
    uintptr_t break_addr = (-0x05ec1cff & ~1) | (entry_addr & 1);
    if (write_proc(pid, addr_of_entry_addr, &break_addr, sizeof(break_addr)) !=
        static_cast<ssize_t>(sizeof(break_addr))) {
        LOGE("failed to write entry breakpoint to PID %d, injection aborted", pid);
        return false;
    }

    struct EntryRestoreGuard {
        int pid;
        uintptr_t addr;
        uintptr_t orig;
        bool active = true;
        ~EntryRestoreGuard() {
            if (active) {
                write_proc(pid, addr, &orig, sizeof(orig));
            }
        }
    } entry_guard{pid, addr_of_entry_addr, entry_addr};

    int status = 0;
    int forward_sig = 0;
    while (true) {
        if (ptrace(PTRACE_CONT, pid, 0, forward_sig) == -1) {
            PLOGE("ptrace(PTRACE_CONT) failed");
            return false;
        }
        forward_sig = 0;

        if (!wait_for_trace(pid, &status, __WALL)) {
            return false;
        }

        if (WIFSTOPPED(status)) {
            int sig = WSTOPSIG(status);
            if (sig == SIGSEGV) {
                break;
            } else if (sig == SIGSTOP) {
                continue;
            } else {
                // Forward non-fatal async signals (e.g. SIGCHLD) instead of aborting early.
                LOGV("forwarding pre-entry signal %d to PID %d", sig, pid);
                forward_sig = sig;
                continue;
            }
        }
    }

    // Verify we are truly at the trap
    if (!get_regs(pid, regs)) {
        LOGE("failed to get registers after SIGSEGV for PID %d", pid);
        return false;
    }
    // Sanity check: ensure we stopped at our invalid address.
    if (static_cast<uintptr_t>(regs.REG_IP & ~1) != (break_addr & ~1)) {
        LOGE("process stopped at unexpected address 0x%lx, expected ~0x%" PRIxPTR,
             (unsigned long) regs.REG_IP, break_addr);
        return false;
    }

    LOGI("successfully intercepted process %d at its entry point", pid);

    // --- Step 4: Remote Code Execution ---
    // First, restore the original entry point in memory.
    entry_guard.active = false;
    if (write_proc(pid, addr_of_entry_addr, &entry_addr, sizeof(entry_addr)) !=
        static_cast<ssize_t>(sizeof(entry_addr))) {
        LOGE("FATAL: entry point of %d not restored", pid);
        return false;
    }

    // Backup the current registers before we start making remote calls.
    // It is vital we keep the original PSTATE intact in the backup, so
    // the original executable can securely validate its own BTI pad upon final resume.
    memcpy(&backup, &regs, sizeof(regs));

    bool ok = execute_remote_injection(pid, regs, lib_path, mode);

    // --- Step 5: Restore State ---
    // Always restore original registers (even on injection failure) so the process can resume cleanly.
    backup.REG_IP = (long) entry_addr;
    LOGI("restoring registers before resuming normal execution");
    if (!set_regs(pid, backup)) {
        LOGE("failed to restore original registers for PID %d", pid);
        return false;
    }

    return ok;
}

bool inject_after_start(int pid, const char *lib_path, TraceMode mode) {
    LOGI("starting late library injection for PID: %d, library: %s", pid, lib_path);

    // A rearm can race the spawn path's injection of the same zygote; this check runs under
    // our ptrace stop, so an injection that finished before it is seen for certain.
    if (mode == TraceMode::STANDALONE && has_library_mapped(pid, "libzygisk.so")) {
        LOGI("PID %d already injected", pid);
        return true;
    }

    struct user_regs_struct regs{}, backup{};
    if (!get_regs(pid, regs)) {
        LOGE("failed to get registers for PID %d, injection aborted", pid);
        return false;
    }

    // Backup current registers (this includes the current Instruction Pointer).
    memcpy(&backup, &regs, sizeof(regs));

    // The process was interrupted and is likely sleeping inside a syscall.
    // If we simply change REG_IP and continue, the kernel's syscall restart logic
    // will kick in and decrement the instruction pointer by 2 (x86) or 4 (ARM),
    // throwing execution into invalid padding bytes (SIGTRAP) before dlopen.
    // We must artificially clear the syscall state from our working registers.
#if defined(__x86_64__)
    regs.orig_rax = -1;
    regs.rax = 0;
#elif defined(__i386__)
    regs.orig_eax = -1;
    regs.eax = 0;
#elif defined(__arm__)
    regs.uregs[17] = -1;  // orig_r0
    regs.uregs[0] = 0;
#elif defined(__aarch64__)
    regs.regs[0] = 0;  // Clear x0 to prevent -ERESTARTSYS match in kernel
#elif defined(__riscv) && __riscv_xlen == 64
    regs.a0 = 0;
#endif

    // Before init's registers or signal mask change, honour a pending cooperative abort; from
    // here on the abort waits until everything is restored.
    if (mode == TraceMode::INIT_AGENT && is_ptrace_abort_requested()) {
        LOGW("abort requested before mutating PID %d", pid);
        return false;
    }
    struct RemoteMutationGuard {
        RemoteMutationGuard() { set_remote_mutation_active(true); }
        ~RemoteMutationGuard() { set_remote_mutation_active(false); }
    } mutation_guard;

    // The process was stopped wherever it happened to be, so its caller-saved FP/SIMD
    // registers may be live; dlopen and the entry clobber them. Put them back on every way
    // out (NyaZygisk a5b3a5e). The spawn path stops at the entry point and needs none of this.
#if defined(__arm__)
    constexpr uintptr_t kFpSet = 0x400;  // NT_ARM_VFP
#else
    constexpr uintptr_t kFpSet = NT_PRFPREG;
#endif
    struct FpRegsGuard {
        int pid;
        alignas(16) uint8_t buf[1024];
        struct iovec iov {buf, sizeof(buf)};
        bool active;
        explicit FpRegsGuard(int p)
            : pid(p), active(ptrace(PTRACE_GETREGSET, p, kFpSet, &iov) == 0 && iov.iov_len > 0) {}
        ~FpRegsGuard() {
            if (active) ptrace(PTRACE_SETREGSET, pid, kFpSet, &iov);
        }
    } fp_guard(pid);

    // Defer async signals while executing remote calls so SIGCHLD or ART RT signals
    // do not interrupt dlopen() while holding bionic's g_dl_mutex.
    struct AsyncSigMaskGuard {
        int pid;
        uint64_t old_mask = 0;
        bool active = false;
        explicit AsyncSigMaskGuard(int p) : pid(p) {
            if (ptrace(PTRACE_GETSIGMASK, pid, sizeof(old_mask), &old_mask) == 0) {
                uint64_t new_mask = ~uint64_t{0};
                constexpr int kSyncSigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE,
                                             SIGTRAP, SIGABRT, SIGSYS};
                for (int sig : kSyncSigs) {
                    if (sig > 0 && sig <= 64) {
                        new_mask &= ~(uint64_t{1} << (sig - 1));
                    }
                }
                if (ptrace(PTRACE_SETSIGMASK, pid, sizeof(new_mask), &new_mask) == 0) {
                    active = true;
                }
            }
        }
        ~AsyncSigMaskGuard() {
            if (active) {
                ptrace(PTRACE_SETSIGMASK, pid, sizeof(old_mask), &old_mask);
            }
        }
    } sig_guard(pid);

    // Execute the shared remote injection logic
    bool success = execute_remote_injection(pid, regs, lib_path, mode);

    // After remote_call() triggers a userspace SIGSEGV at libc_return_addr, the kernel
    // clears in_syscall state. If the tracee was originally paused inside an interruptible
    // syscall (e.g. ppoll/epoll_pwait), backup.REG_RET holds an internal -ERESTART* value
    // (-512..-516). Restoring it directly leaks errno 512..516 to userspace (crashing
    // ZygoteServer Os.poll). Rewrite those internal restart codes to -EINTR (-4).
    long ret_val = static_cast<long>(backup.REG_RET);
    if (ret_val == -512 || ret_val == -513 || ret_val == -514 || ret_val == -516) {
        LOGV("rewriting kernel restart code %ld to -EINTR for PID %d", ret_val, pid);
        backup.REG_RET = static_cast<std::remove_reference_t<decltype(backup.REG_RET)>>(-EINTR);
#if defined(__x86_64__)
        backup.orig_rax = -1;
#elif defined(__i386__)
        backup.orig_eax = -1;
#elif defined(__arm__)
        backup.uregs[17] = -1;
#endif
    }

    // Restore State directly, whether or not the injection worked: the target is running
    // with the registers we modified, and resuming it with those would send it to our fake
    // return address.
    // The instruction pointer (REG_IP) is already correct in the backup.
    LOGI("restoring registers before resuming normal execution");
    if (!set_regs(pid, backup)) {
        LOGE("failed to restore original registers for PID %d", pid);
        return false;
    }

    return success;
}

// Macro helper to check for specific ptrace stop events.
#define STOPPED_WITH(sig, event)                                                                   \
    (WIFSTOPPED(status) && WSTOPSIG(status) == (sig) && (status >> 16) == (event))

// Common wait routine to avoid repetition.
// Returns false if wait failed or process died unexpectedly.
static bool wait_for_process(int pid, int *status, bool honor_abort = false) {
    while (waitpid(pid, status, __WALL) < 0) {
        if (errno == EINTR) {
            if (honor_abort && is_ptrace_abort_requested()) {
                LOGW("abort requested while waiting for PID %d", pid);
                return false;
            }
            continue;
        }
        PLOGE("waitpid on PID %d", pid);
        return false;
    }
    return true;
}

/**
 * @brief Copies the library to a world-readable temporary file to bypass DAC restrictions.
 *
 * Kept for debugging: when the work directory is somewhere the target cannot read, point
 * perform_injection() at this instead of the packaged library to find out whether a failed
 * injection is a permission problem or something else. It is deliberately not wired into
 * the normal path -- it only relocates the library, while the control socket stays where it
 * is, so it cannot on its own make an unreachable work directory usable.
 *
 * @param src_path The original path (e.g., /data/system_de/kzd/lib64/libzygisk.so)
 * @return The path to the temporary file, or an empty string on failure.
 */
[[maybe_unused]] static std::string copy_to_temp(const std::string &src_path) {
    char tmp_path[] = "/data/local/tmp/zygisk_XXXXXX.so";

    // mkstemps securely creates the file with a random 6-character string replacing XXXXXX.
    // The '3' tells it to preserve the ".so" suffix.
    int fd_out = mkstemps(tmp_path, 3);
    if (fd_out < 0) {
        PLOGE("failed to create temporary file in /data/local/tmp");
        return "";
    }

    int fd_in = open(src_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_in < 0) {
        PLOGE("failed to open source library: %s", src_path.c_str());
        close(fd_out);
        unlink(tmp_path);
        return "";
    }

    // Copy contents
    char buf[4096];
    ssize_t bytes_read;
    while ((bytes_read = read(fd_in, buf, sizeof(buf))) > 0) {
        if (write(fd_out, buf, bytes_read) != bytes_read) {
            PLOGE("failed to write to temporary library");
            close(fd_in);
            close(fd_out);
            unlink(tmp_path);
            return "";
        }
    }

    close(fd_in);
    close(fd_out);

    // Make the file world-readable (and executable) so UID 1000 (system_server) can load it.
    if (chmod(tmp_path, 0755) != 0) {
        PLOGE("failed to chmod temporary library %s", tmp_path);
    }

    LOGV("created temporary library copy at: %s", tmp_path);
    return std::string(tmp_path);
}

/**
 * @brief Injects the Zygisk library into the main thread.
 *
 * Shared logic between Seize and Attach methods.
 */
static bool perform_injection(int pid, TraceMode mode) {
    std::string lib_path = zygiskd::GetTmpPath();
    lib_path += "/lib" LP_SELECT("", "64") "/";
    lib_path += mode == TraceMode::INIT_AGENT ? init_bridge::kBridgeLibName : "libzygisk.so";
    bool process_started = mode == TraceMode::STANDALONE || mode == TraceMode::SYSTEM_SERVER ||
                           mode == TraceMode::INIT_AGENT;

    // debug_bisect=P: the stop and the release stay exactly as they are, only the library is
    // not loaded. encode_forwarded_config() still runs, so fwd_config.status shows the switch.
    if ((mode == TraceMode::SPAWN || mode == TraceMode::STANDALONE) &&
        (encode_forwarded_config() & fwd_config::kBisectPtraceOnly) != 0) {
        return true;
    }

    if (process_started) {
        return inject_after_start(pid, lib_path.c_str(), mode);
    }
    return inject_before_start(pid, lib_path.c_str(), mode);
}

// The injector scrubs task->ptrace_message with a seccomp event, which the kernel raises only
// for a tracer that asked for it: without this flag it answers -ENOSYS and skips the event.
// Kept out of the attach itself, since a kernel that refuses the flag would refuse the attach
// with it, and losing the scrub beats losing the injection.
static void arm_seccomp_events(int pid, int options) {
    if (!kernel_keeps_ptrace_message()) return;
    if (ptrace(PTRACE_SETOPTIONS, pid, 0, options | PTRACE_O_TRACESECCOMP) == -1) {
        PLOGE("set PTRACE_O_TRACESECCOMP on pid %d", pid);
    }
}

/**
 * @brief Executes the GKI 2.0 Workaround and detaches.
 *
 * Advances the process by one syscall to clear internal kernel ptrace state
 * before finally detaching.
 */
static bool detach_with_gki_workaround(int pid, int detach_signal) {
    int status;
    LOGV("applying GKI 2.0 workaround (step syscall) before detach");

    // 1. Advance to next syscall entry/exit to clear signal-stop state
    if (ptrace(PTRACE_SYSCALL, pid, 0, 0) == -1) {
        PLOGE("ptrace(PTRACE_SYSCALL) on PID %d", pid);
        ptrace(PTRACE_DETACH, pid, 0, detach_signal);  // Try to detach anyway
        return false;
    }

    // 2. Wait for the syscall stop
    if (!wait_for_process(pid, &status)) {
        // If wait fails, force detach
        ptrace(PTRACE_DETACH, pid, 0, detach_signal);
        return false;
    }

    // 3. Clean detach
    if (ptrace(PTRACE_DETACH, pid, 0, detach_signal) == -1) {
        PLOGE("ptrace(PTRACE_DETACH) on PID %d", pid);
        return false;
    }
    return true;
}

// --- Strategy 1: PTRACE_SEIZE (Preferred) ---

static bool trace_with_seize(int pid, TraceMode mode, int *seize_errno) {
    LOGI("attempting trace_seize on PID %d", pid);
    if (seize_errno) *seize_errno = 0;

    bool process_started = mode == TraceMode::STANDALONE || mode == TraceMode::SYSTEM_SERVER ||
                           mode == TraceMode::INIT_AGENT;

    int options = process_started ? 0 : PTRACE_O_EXITKILL;
    // PTRACE_O_EXITKILL ensures target dies if we crash, preventing a zombie state.
    if (ptrace(PTRACE_SEIZE, pid, 0, options) == -1) {
        if (seize_errno) *seize_errno = errno;
        return false;
    }

    if (process_started) {
        // PTRACE_SEIZE does NOT stop the process. We must explicitly interrupt it.
        LOGV("late mode: sending PTRACE_INTERRUPT to pause the running process");
        if (ptrace(PTRACE_INTERRUPT, pid, 0, 0) == -1) {
            PLOGE("ptrace(PTRACE_INTERRUPT) on PID %d", pid);
            ptrace(PTRACE_DETACH, pid, 0, 0);
            return false;
        }
    }

    int status;
// Helper macro for local flow control
#define BAIL_AND_DETACH                                                                            \
    ptrace(PTRACE_DETACH, pid, 0, 0);                                                              \
    return false;

    // Wait for the initial Seize stop, forwarding any unrelated signals that race ahead of it.
    // Spawn flow (already SIGSTOPped): SIGSTOP, with PTRACE_EVENT_STOP or plain event 0
    // if the target was already in a stopped state from the monitor hand-off.
    // Late flow (PTRACE_INTERRUPT):    SIGTRAP + PTRACE_EVENT_STOP
    bool valid_stop = false;
    for (;;) {
        if (!wait_for_process(pid, &status, mode == TraceMode::INIT_AGENT)) {
            BAIL_AND_DETACH
        }
        valid_stop = process_started
                         ? STOPPED_WITH(SIGTRAP, PTRACE_EVENT_STOP)
                         : (WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP &&
                            ((status >> 16) == PTRACE_EVENT_STOP || (status >> 16) == 0));
        if (valid_stop) {
            break;
        }
        if (WIFSTOPPED(status)) {
            int sig = ((status >> 16) == 0) ? WSTOPSIG(status) : 0;
            if (sig == SIGSTOP || sig == SIGTRAP) sig = 0;
            LOGV("seize: forwarding intermediate stop %s on PID %d", parse_status(status).c_str(),
                 pid);
            if (ptrace(PTRACE_CONT, pid, 0, sig) == -1) {
                PLOGE("PTRACE_CONT before the first stop of %d", pid);
                BAIL_AND_DETACH
            }
            continue;
        }
        break;
    }

    if (valid_stop) {
        if (mode == TraceMode::INIT_AGENT && is_ptrace_abort_requested()) {
            LOGW("abort requested before injecting PID %d; detaching cleanly", pid);
            BAIL_AND_DETACH
        }
        // The seccomp event serves libzygisk's ptrace_message scrub; the init bridge has none.
        if (mode != TraceMode::INIT_AGENT) arm_seccomp_events(pid, options);

        // 1. Inject Payload
        if (!perform_injection(pid, mode)) {
            BAIL_AND_DETACH
        }

        if (process_started) {
            // We interrupted a thread of a live process instead of finding it parked in
            // SIGSTOP, so it needs no SIGCONT to wake up -- only a detach, which resumes it
            // exactly where it was. Detach here rather than leaving it to this process
            // exiting: the kernel would release the tracee either way, but only at a point
            // we no longer control, and a tracer that goes on to do anything else would
            // hold a live zygote or system_server stopped while it did.
            LOGV("late injection complete, detaching from PID %d", pid);
            if (ptrace(PTRACE_DETACH, pid, 0, 0) == -1) {
                // The injection itself succeeded, and the tracee is released anyway once
                // this process exits, so this is worth reporting but not failing over.
                PLOGE("ptrace(PTRACE_DETACH) on PID %d", pid);
            }
            return true;
        } else {
            LOGV("injection complete, starting signal continuation sequence");

            // 2. Send SIGCONT to the process
            if (kill(pid, SIGCONT) == -1) {
                PLOGE("kill(SIGCONT) on PID %d", pid);
                BAIL_AND_DETACH
            }

            // 3. Resume (PTRACE_CONT)
            if (ptrace(PTRACE_CONT, pid, 0, 0) == -1) {
                PLOGE("ptrace(PTRACE_CONT) failed");
                BAIL_AND_DETACH
            }
            if (!wait_for_process(pid, &status)) {
                BAIL_AND_DETACH
            }

            // 4. Expect SIGTRAP (caused by the signal interruption in Seize mode)
            if (STOPPED_WITH(SIGTRAP, PTRACE_EVENT_STOP)) {
                if (ptrace(PTRACE_CONT, pid, 0, 0) == -1) {
                    BAIL_AND_DETACH
                }
                if (!wait_for_process(pid, &status)) {
                    BAIL_AND_DETACH
                }

                // 5. Expect the actual SIGCONT delivery
                if (STOPPED_WITH(SIGCONT, 0)) {
                    LOGV("received expected SIGCONT");
                    // 6. Workaround + Detach
                    return detach_with_gki_workaround(pid, SIGCONT);
                } else {
                    LOGE("unexpected state after SIGTRAP: %s", parse_status(status).c_str());
                    BAIL_AND_DETACH
                }
            } else if (STOPPED_WITH(SIGCONT, 0)) {
                // Direct SIGCONT delivery without intermediate SIGTRAP
                LOGV("received direct SIGCONT");
                return detach_with_gki_workaround(pid, SIGCONT);
            } else {
                LOGE("expected SIGTRAP/SIGCONT after CONT, got: %s", parse_status(status).c_str());
                BAIL_AND_DETACH
            }
        }
    } else {
        LOGE("seize attached, but unexpected initial state: %s", parse_status(status).c_str());
        BAIL_AND_DETACH
    }

#undef BAIL_AND_DETACH
    return true;
}

// --- Strategy 2: PTRACE_ATTACH (Fallback) ---

static bool trace_with_attach(int pid, TraceMode mode) {
    LOGI("falling back to trace_attach on PID %d", pid);

    // Classic attach. This sends SIGSTOP to the process immediately.
    if (ptrace(PTRACE_ATTACH, pid, 0, 0) == -1) {
        PLOGE("ptrace(PTRACE_ATTACH) on PID %d", pid);
        return false;
    }

    int status;
    if (!wait_for_process(pid, &status)) {
        // If wait fails, we must try to detach or the process hangs forever
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return false;
    }

    // Classic ATTACH results in a STOPPED status with SIGSTOP.
    // It does NOT use PTRACE_EVENT_STOP in the status bits usually.
    if (WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP) {
        int options = mode == TraceMode::SPAWN ? PTRACE_O_EXITKILL : 0;
        if (options != 0) {
            // Set EXITKILL for parity with SEIZE
            ptrace(PTRACE_SETOPTIONS, pid, 0, options);
        }
        arm_seccomp_events(pid, options);

        // 1. Inject Payload
        if (!perform_injection(pid, mode)) {
            ptrace(PTRACE_DETACH, pid, 0, 0);
            return false;
        }

        // 2. Detach
        // For classic attach, we don't need the SIGTRAP/SIGCONT dance because
        // we haven't manually sent a SIGCONT via kill().
        // The process is simply stopped by the attach.
        // We use the GKI workaround to ensure the detach is clean.
        // We pass SIGCONT to detach to ensure the process resumes.
        return detach_with_gki_workaround(pid, SIGCONT);

    } else {
        LOGE("attach succeeded but process state unexpected: %s", parse_status(status).c_str());
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return false;
    }
}

/**
 * @brief Attaches to the target process and initiates the injection.
 *
 * Tries modern PTRACE_SEIZE first. If that fails with I/O error (EIO),
 * falls back to classic PTRACE_ATTACH.
 *
 * @return True on success, false on failure.
 */
bool trace_target(int pid, TraceMode mode) {
    LOGI("attaching to process [PID: %d, mode : %d]", pid, mode);

    // 1. Try SEIZE (Modern, robust handling of group stops)
    int seize_errno = 0;
    if (trace_with_seize(pid, mode, &seize_errno)) {
        LOGI("successfully detached from %d (via SEIZE), KriZygisk active", pid);
        return true;
    }

    // 2. Check for fallback condition
    // PTRACE_SEIZE returns EIO if the process state prohibits seizing,
    // or sometimes if security modules interfere.
    // EINVAL: a kernel before 3.8 does not know PTRACE_O_EXITKILL (NyaZygisk c624e58); the
    // classic attach sets it separately and goes on without it.
    // Never PTRACE_ATTACH init: it would SIGSTOP PID 1. The monitor traces init instead.
    if (mode != TraceMode::INIT_AGENT && (seize_errno == EIO || seize_errno == EINVAL)) {
        if (trace_with_attach(pid, mode)) {
            LOGI("successfully detached from %d (via ATTACH), KriZygisk active", pid);
            return true;
        }
    } else if (seize_errno != 0) {
        // If it wasn't EIO (e.g., EPERM, ESRCH), Attach will likely fail too,
        // or the error is fatal.
        errno = seize_errno;
        PLOGE("PTRACE_SEIZE failed (errno: %d)", seize_errno);
    }

    return false;
}
