#include "main.hpp"
#include "utils.hpp"

#include <err.h>
#include <poll.h>
#include <signal.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "daemon.hpp"  // For GetTmpPath
#include "logging.hpp"
#include "monitor.hpp"
#include "stage.hpp"

// Use string_view literals for efficient, allocation-free string comparisons.
using namespace std::string_view_literals;

#define _STRINGIFY(x) #x
#define STRINGIFY(x) _STRINGIFY(x)

#ifdef WORK_DIRECTORY
const char *const kWorkDirectory = STRINGIFY(WORK_DIRECTORY);
#else
const char *const kWorkDirectory = "/data/system_de/nyazygisk";
#endif

const char *rearm_result_name(RearmResult result) {
    switch (result) {
    case RearmResult::Injecting:
        return "Injecting";
    case RearmResult::AlreadyHooked:
        return "AlreadyHooked";
    case RearmResult::NoZygote:
        return "NoZygote";
    case RearmResult::Failed:
        return "Failed";
    }
    return "Unknown";
}

// Fills in the address of the monitor's control socket.
static void control_socket_addr(struct sockaddr_un &addr, socklen_t &socklen) {
    addr.sun_family = AF_UNIX;
    memset(addr.sun_path, 0, sizeof(addr.sun_path));
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", zygiskd::GetTmpPath().c_str(),
             AppMonitor::SOCKET_NAME);
    socklen = sizeof(sa_family_t) + strlen(addr.sun_path);
}

/**
 * @brief Reports whether a monitor is currently bound to the control socket.
 *
 * The socket file outlives whoever bound it, so its presence proves nothing. Connecting a
 * datagram socket to the path does: it succeeds only while a process holds the name, and
 * fails with ECONNREFUSED once that process is gone. This is what keeps the single-owner
 * invariant in the monitor rather than in each caller -- every entry point may simply try
 * to start one, and a redundant monitor steps aside instead of fighting over init.
 */
bool monitor_is_running() {
    int sockfd = socket(PF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sockfd == -1) return false;

    struct sockaddr_un addr{};
    socklen_t socklen;
    control_socket_addr(addr, socklen);

    bool alive = connect(sockfd, (sockaddr *) &addr, socklen) == 0;
    close(sockfd);
    return alive;
}

// The main entry point for the monitoring process.
void init_monitor() {
    LOGI("KriZygisk %s", ZKSU_VERSION);

    // Exactly one monitor may exist: two would both seize init and race over the same
    // control socket and status file. Checking here, before prepare_environment(), keeps
    // a redundant monitor from rewriting the status file on its way out. Every bootstrap
    // path can therefore just start one unconditionally.
    if (monitor_is_running()) {
        LOGI("another monitor already owns the control socket, exiting");
        return;
    }

    // All logic is now encapsulated in an AppMonitor instance.
    AppMonitor monitor;
    if (!monitor.prepare_environment()) {
        exit(1);
    }
    monitor.run();

    LOGI("exit");
}

// The entry point for the command-line control utility. Returns false if no monitor could
// be reached within the retry budget.
bool send_control_command(Command cmd, bool quiet) {
    // A caller may arrive while the monitor it depends on is still starting: on the
    // late-load path the bootstrap stage backgrounds the monitor and a later stage sends
    // `rearm`, with only the mount step in between. Retry rather than make every caller
    // implement its own wait, but keep the budget short so a genuinely absent monitor is
    // reported promptly.
    constexpr int kRetries = 10;
    constexpr useconds_t kRetryDelayUs = 200 * 1000;

    struct sockaddr_un addr{};
    socklen_t socklen;
    control_socket_addr(addr, socklen);

    for (int attempt = 0; attempt < kRetries; ++attempt) {
        if (attempt > 0) usleep(kRetryDelayUs);

        int sockfd = socket(PF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (sockfd == -1) {
            if (!quiet) warn("socket");
            continue;
        }

        auto nsend = sendto(sockfd, (void *) &cmd, sizeof(cmd), 0, (sockaddr *) &addr, socklen);
        int saved_errno = errno;
        close(sockfd);

        if (nsend == static_cast<ssize_t>(sizeof(cmd))) {
            if (!quiet) printf("command sent\n");
            return true;
        }
        if (nsend != -1) {
            if (!quiet) fprintf(stderr, "send %zd != %zu\n", nsend, sizeof(cmd));
            return false;
        }
        // ENOENT: the work directory has no socket yet. ECONNREFUSED: the file is there
        // but unbound, so the previous owner is gone. Both are worth waiting out.
        if (saved_errno != ENOENT && saved_errno != ECONNREFUSED) {
            errno = saved_errno;
            if (!quiet) warn("send");
            return false;
        }
    }

    if (!quiet) fprintf(stderr, "error: no monitor is listening on the control socket\n");
    return false;
}

bool send_rearm_command(RearmResult &result, bool quiet) {
    constexpr int kRetries = 10;
    constexpr useconds_t kRetryDelayUs = 200 * 1000;
    constexpr int kReplyTimeoutMs = 3000;

    struct sockaddr_un addr{};
    socklen_t socklen;
    control_socket_addr(addr, socklen);

    Command cmd = REARM;
    for (int attempt = 0; attempt < kRetries; ++attempt) {
        if (attempt > 0) usleep(kRetryDelayUs);

        int sockfd = socket(PF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (sockfd == -1) {
            if (!quiet) warn("socket");
            continue;
        }

        struct sockaddr_un local{};
        local.sun_family = AF_UNIX;
        int name_len = snprintf(local.sun_path + 1, sizeof(local.sun_path) - 1,
                                "kzctl_%d_%d", getpid(), attempt);
        if (name_len <= 0 || static_cast<size_t>(name_len) >= sizeof(local.sun_path) - 1) {
            close(sockfd);
            return false;
        }
        socklen_t local_len =
            static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + name_len);
        if (bind(sockfd, reinterpret_cast<struct sockaddr *>(&local), local_len) == -1) {
            if (!quiet) warn("bind");
            close(sockfd);
            continue;
        }

        auto nsend = sendto(sockfd, &cmd, sizeof(cmd), 0, reinterpret_cast<struct sockaddr *>(&addr),
                            socklen);
        int saved_errno = errno;
        if (nsend != static_cast<ssize_t>(sizeof(cmd))) {
            close(sockfd);
            if (nsend != -1) {
                if (!quiet) fprintf(stderr, "send %zd != %zu\n", nsend, sizeof(cmd));
                return false;
            }
            if (saved_errno != ENOENT && saved_errno != ECONNREFUSED) {
                errno = saved_errno;
                if (!quiet) warn("send");
                return false;
            }
            continue;
        }

        struct pollfd pfd{.fd = sockfd, .events = POLLIN, .revents = 0};
        int ready = -1;
        do {
            ready = poll(&pfd, 1, kReplyTimeoutMs);
        } while (ready == -1 && errno == EINTR);

        if (ready > 0 && (pfd.revents & POLLIN)) {
            uint8_t reply = static_cast<uint8_t>(RearmResult::Failed);
            ssize_t nread = recv(sockfd, &reply, sizeof(reply), 0);
            close(sockfd);
            if (nread == static_cast<ssize_t>(sizeof(reply)) &&
                reply <= static_cast<uint8_t>(RearmResult::Failed)) {
                result = static_cast<RearmResult>(reply);
                if (!quiet) printf("rearm: %s\n", rearm_result_name(result));
                return true;
            }
            if (!quiet) fprintf(stderr, "error: invalid rearm reply from monitor\n");
            return false;
        }

        close(sockfd);
        if (!quiet) fprintf(stderr, "error: timed out waiting for rearm reply\n");
        return false;
    }

    if (!quiet) fprintf(stderr, "error: no monitor is listening on the control socket\n");
    return false;
}

// --- Command Handler Declarations ---

static void print_usage(const char *tool_name);
static int handle_monitor();
static int handle_trace(int argc, char **argv);
static int handle_ctl(int argc, char **argv);
static int handle_version();

// Global variable so our signal handler knows which PID to rescue. sig_atomic_t because
// the handler runs asynchronously with the assignments below.
static volatile sig_atomic_t g_traced_pid = 0;

/**
 * @brief Signal handler to safely detach and resume Zygote if the user
 *        interrupts the standalone tracer (e.g., Ctrl+C).
 */
static void handle_interrupt(int /*sig*/) {
    request_ptrace_abort();
    // Never detach while a remote call has the tracee's registers, stack or signal mask changed
    // (upstream #91): the injection finishes, restores them and exits on its own.
    if (is_remote_mutation_active()) return;
    if (g_traced_pid > 0) {
        static constexpr char msg[] =
            "\n[!] interrupted, detaching from the tracee\n";
        (void) write(STDERR_FILENO, msg, sizeof(msg) - 1);

        // PTRACE_DETACH with SIGCONT ensures the process resumes execution
        ptrace(PTRACE_DETACH, (pid_t) g_traced_pid, 0, SIGCONT);
    }
    _exit(EXIT_FAILURE);
}

/**
 * @brief Main entry point for the NeoZygisk command-line interface.
 *
 * This function acts as a dispatcher, parsing the first command-line argume