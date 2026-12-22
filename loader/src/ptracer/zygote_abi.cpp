#include "zygote_abi.hpp"

#include <fcntl.h>
#include <libgen.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <csignal>
#include <cstring>
#include <vector>

#include "daemon.hpp"
#include "logging.hpp"
#include "monitor.hpp"
#include "utils.hpp"
#include "zkd_misc.h"

namespace {

// How far from a running Zygote's pid the daemon's own pid has to land. The detector only
// needs the two or three pids after Zygote to make its guess; a window this wide also
// covers a scan that walks a page of pids either side.
constexpr pid_t kPidGuardWindow = 2048;

// A daemon that dies is replaced at once rather than at the next Zygote exec, because every
// spawn in between pays Connect()'s retry budget -- up to four seconds per app. A daemon
// that cannot stay up, though, must not be forked in a tight loop.
constexpr int kDaemonRestartLimit = 5;
constexpr int kDaemonRestartWindowSeconds = 60;

/// Reads a single number out of a /proc file. Returns -1 when it cannot be read.
long read_proc_number(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char buf[32]{};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    char *end = nullptr;
    long value = strtol(buf, &end, 10);
    return end == buf ? -1 : value;
}

// The daemon frames its status strings with a length that counts the terminator, so the
// payload carries a trailing NUL. Strip it here, where both senders converge, to keep the
// status file plain text.
std::string_view without_trailing_nuls(std::string_view text) {
    while (!text.empty() && text.back() == '\0') text.remove_suffix(1);
    return text;
}

}  // namespace

ZygoteAbiManager::ZygoteAbiManager(AppMonitor& monitor, bool is_64bit)
    : abi_name_(is_64bit ? "64" : "32"),
      program_path_(is_64bit ? "/system/bin/app_process64" : "/system/bin/app_process32"),
      monitor_(monitor) {
    const auto& module_dir = get_module_dir();
    tracer_path_ = module_dir + "/bin/" ZKD_MONITOR_BIN_BASE + std::string(abi_name_);
    daemon_path_ = module_dir + "/bin/" ZKD_DAEMON_BIN_BASE + std::string(abi_name_);
}

const Status& ZygoteAbiManager::get_status() const { return status_; }

void ZygoteAbiManager::notify_injected() {
    status_.zygote_injected = true;
}

void ZygoteAbiManager::notify_zygote_exited() {
    status_.zygote_injected = false;
}

void ZygoteAbiManager::notify_system_server_started() {
    counter.count = 0;
}

void ZygoteAbiManager::set_daemon_info(std::string_view info) {
    status_.daemon_info = without_trailing_nuls(info);
}

void ZygoteAbiManager::set_daemon_crashed(std::string_view error) {
    status_.daemon_running = false;
    status_.daemon_error_info = without_trailing_nuls(error);
}

bool ZygoteAbiManager::is_in_crash_loop() {
    struct timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec - counter.last_start_time.tv_sec < ZygoteAbiManager::CRASH_LOOP_WINDOW_SECONDS) {
        counter.count++;
    } else {
        counter.count = 1;
    }
    counter.last_start_time = now;
    return counter.count >= ZygoteAbiManager::CRASH_LOOP_RETRY_COUNT;
}

void ZygoteAbiManager::move_pid_cursor_away_from_zygote() {
    auto zygotes = running_zygotes();
    if (zygotes.empty()) return;  // the early path: nothing to be adjacent to

    long last = read_proc_number("/proc/sys/kernel/ns_last_pid");
    long pid_max = read_proc_number("/proc/sys/kernel/pid_max");
    if (last < 0 || pid_max <= 0) return;

    pid_t next = static_cast<pid_t>(last) + 1;
    pid_t worst = -1;
    for (auto z : zygotes) {
        if (next >= z - kPidGuardWindow && next <= z + kPidGuardWindow) {
            if (z > worst) worst = z;
        }
    }
    if (worst < 0) return;

    // Past the window, plus a tail taken from the clock so the distance is not itself a
    // constant to look for. The kernel skips pids that are in use and wraps at pid_max, so
    // a value it cannot take costs nothing.
    struct timespec jitter{};
    clock_gettime(CLOCK_MONOTONIC, &jitter);
    const long tail = (jitter.tv_nsec / 1000) % 1024;
    long target = worst + kPidGuardWindow + tail;
    if (target >= pid_max) target = 300 + tail;

    int fd = open("/proc/sys/kernel/ns_last_pid", O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        LOGW("daemon%s: cannot open the pid cursor (errno %d); zygote %d stays adjacent",
             abi_name_, errno, worst);
        return;
    }
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "%ld", target);
    if (write(fd, buf, len) != len) {
        LOGW("daemon%s: pid cursor write refused (errno %d)", abi_name_, errno);
    } else {
        LOGI("daemon%s: pid cursor moved from %ld to %ld, clear of zygote %d", abi_name_,
             last, target, worst);
    }
    close(fd);
}

void ZygoteAbiManager::refresh_snapshot_if_stale(bool just_started) {
    if (just_started) {
        // Forked here and now: it reads the mounted modules at startup. Whether that set is
        // final depends on when this ran, which start_daemon_early() decides for itself.
        return;
    }
    if (daemon_snapshot_refreshed_) return;
    // The daemon has been up since post-fs-data, so its socket is long bound and this is one
    // round trip, not the one-second retries a just-forked daemon would cost.
    if (zygiskd::RefreshModules()) {
        LOGI("daemon%s: module snapshot refreshed before the first injection", abi_name_);
        daemon_snapshot_refreshed_ = true;
    } else {
        LOGW("daemon%s: module snapshot could not be refreshed", abi_name_);
    }
}

void ZygoteAbiManager::start_daemon_early() {
    bool started = false;
    if (!ensure_daemon_created(&started)) {
        LOGW("daemon%s could not be started early; the next zygote will start it", abi_name_);
        return;
    }
    if (started) {
        // Modules are mounted by the root manager around this stage, and the order is not
        // ours to fix, so the snapshot this daemon loaded is treated as provisional: the
        // first injection refreshes it.
        daemon_snapshot_refreshed_ = false;
        LOGI("daemon%s started early (pid %d), ahead of any zygote", abi_name_,
             status_.daemon_pid);
    }
}

bool ZygoteAbiManager::ensure_daemon_created(bool* started) {
    if (started) *started = false;
    // Our child: until it is reaped kill(pid, 0) succeeds on a dead one, so ask wait() instead.
    if (status_.daemon_pid != -1 && waitpid(status_.daemon_pid, nullptr, WNOHANG) != 0) {
        status_.daemon_pid = -1;
        status_.daemon_running = false;
    }
    if (status_.daemon_pid == -1) {
        move_pid_cursor_away_from_zygote();
        auto pid = fork();
        if (pid < 0) {
            PLOGE("create daemon (abi=%s)", abi_name_);
            return false;
        }
        if (pid == 0) {
            // Bind the daemon's lifetime to this monitor. Once its monitor is gone a
            // daemon is unreachable -- a replacement cannot adopt it, and the next one
            // unlinks and rebinds the socket name from under it -- so it would hold a
            // retired session's module memfds and companion sockets indefinitely.
            //
            // The signal survives execve, being cleared only for a set-user-ID binary.
            // Re-checking the parent closes the race where the monitor exits inside this
            // window, before the signal was armed.
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (getppid() == 1) _exit(1);

            execl(daemon_path_.c_str(), daemon_path_.c_str(), "--workdir",
                  zygiskd::GetTmpPath().c_str(), nullptr);
            PLOGE("exec daemon %s", daemon_path_.c_str());
            _exit(1);
        }
        status_.supported = true;
        status_.daemon_pid = pid;
        status_.daemon_running = true;
        daemon_snapshot_refreshed_ = true;
        if (started) *started = true;
    }
    return status_.daemon_running;
}

const char* ZygoteAbiManager::check_and_prepare_injection() {
    if (is_in_crash_loop()) {
        monitor_.request_stop("zygote crashed");
        return nullptr;
    }
    status_.zygote_injected = false;
    bool started = false;
    if (!ensure_daemon_created(&started)) {
        monitor_.request_stop("daemon not running");
        return nullptr;
    }
    refresh_snapshot_if_stale(started);
    return tracer_path_.c_str();
}

const char* ZygoteAbiManager::prepare_aux_injection() {
    bool started = false;
    if (!ensure_daemon_created(&started)) return nullptr;
    refresh_snapshot_if_stale(started);
    return tracer_path_.c_str();
}

bool ZygoteAbiManager::handle_daemon_exit_if_match(int pid, int process_status) {
    if (status_.supported && pid == status_.daemon_pid) {
        auto status_str = parse_status(process_status);
        LOGW("ZygoteAbiManager: daemon%s (pid %d) exited: %s", abi_name_, pid, status_str.c_str());
        status_.daemon_running = false;
        // Clear the pid so ensure_daemon_created() can start a replacement. Losing the
        // daemon is routine under a temp root: `ksud unload` SIGKILLs every holder of a
        // [ksu_driver] fd, and zygiskd holds one for its whole life.
        status_.daemon_pid = -1;
        if (status_.daemon_error_info.empty()) {
            status_.daemon_error_info = status_str;
        }
        // Replace it now. Waiting for the next zygote exec, as every version before this
        // one did, leaves the socket unbound for as long as the system keeps running, and
        // every app started in that time pays Connect()'s four one-second retries inside
        // its own ptrace stop -- which is what "all apps open slowly" looks like from the
        // outside. The budget keeps a daemon that cannot stay up from being forked in a
        // loop; past it the old behaviour stands and the next zygote tries again.
        if (monitor_.get_tracing_state() != EXITING) {
            struct timespec now{};
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - daemon_restarts_.last_start_time.tv_sec <
                kDaemonRestartWindowSeconds) {
                daemon_restarts_.count++;
            } else {
                daemon_restarts_.count = 1;
            }
            daemon_restarts_.last_start_time = now;
            if (daemon_restarts_.count <= kDaemonRestartLimit) {
                bool started = false;
                if (ensure_daemon_created(&started) && started) {
                    LOGI("daemon%s replaced at once (pid %d)", abi_name_, status_.daemon_pid);
                }
            } else {
                LOGW("daemon%s died %d times in %d s; leaving it to the next zygote",
                     abi_name_, daemon_restarts_.count, kDaemonRestartWindowSeconds);
            }
        }
        monitor_.update_status();
        return true;
    }
    return false;
}

bool ZygoteAbiManager::attach_running(pid_t pid, const char* mode_flag, const char* what) {
    LOGI("rearm: attaching to running %s (pid %d)", what, pid);
    auto child = fork_dont_care();
    if (child == 0) {
        execl(tracer_path_.c_str(), basename(tracer_path_.c_str()), "trace",
              int_to_string(pid).c_str(), mode_flag, nullptr);
        PLOGE("exec injector for %s", what);
        // Never signal the target from this path: it is live and carrying the running
        // system, so losing injection for it is recoverable where killing it is not.
        _exit(1);
    } else if (child == -1) {
        PLOGE("fork injector for %s", what);
        return false;
    }
    return true;
}

std::vector<pid_t> ZygoteAbiManager::running_zygotes(bool *system_server_running) const {
    std::vector<pid_t> zygotes;
    bool server = false;
    for (auto pid : find_processes_by_exe(program_path_)) {
        if (get_ppid(pid) == 1) {
            if (is_zygote_cmdline(pid)) zygotes.push_back(pid);
        } else if (get_comm(pid) == "system_server") {
            server = true;
        }
    }
    if (system_server_running) *system_server_running = server;
    return zygotes;
}

RearmResult ZygoteAbiManager::rearm() {
    bool daemon_started = false;
    if (!ensure_daemon_created(&daemon_started)) {
        LOGE("rearm: daemon%s is not running", abi_name_);
        return RearmResult::Failed;
    }

    // A daemon that outlived a module refresh still holds the previous snapshot, so have it
    // rescan before anything is injected against it. One just forked above needs none: it
    // loads the current set at startup. Asking it anyway would also cost the whole monitor,
    // since this runs on its only thread and RefreshModules waits inside Connect()'s
    // one-second retries until the daemon has bound its socket -- and while that thread is
    // blocked, every process init forks sits in a ptrace stop nobody is reaping.
    if (!daemon_started && !zygiskd::RefreshModules()) {
        LOGW("rearm: daemon%s could not refresh its module snapshot", abi_name_);
    }

    // Match on the executable, as the spawn path does, then narrow: every app process is a
    // forked zygote that never execs, so the whole running system reports this same
    // executable. A zygote is one that init started and that argv identifies as a zygote --
    // parentage alone also admits an unrelated daemon that backgrounded itself out of a
    // boot script, and injecting one of those installs the zygote hooks into a process that
    // never forks an app. system_server is the only forked child that is a target in its
    // own right, and the only one that renames itself; an app or an app zygote like
    // webview_zygote inherits the hooks of the zygote it came from.
    //
    // comm cannot identify the zygote: it rewrites its cmdline, which is what pidof
    // matches, but never calls prctl(PR_SET_NAME), so it still reports "main".
    pid_t system_server_pid = -1;
    std::vector<pid_t> zygote_pids;
    for (auto pid : find_processes_by_exe(program_path_)) {
        if (get_ppid(pid) == 1) {
            if (is_zygote_cmdline(pid)) {
                zygote_pids.push_back(pid);
            } else {
                LOGI("rearm: %s (pid %d) is not a zygote, skipping", program_path_.c_str(), pid);
            }
        } else if (get_comm(pid) == "system_server") {
            system_server_pid = pid;
        }
    }

    if (zygote_pids.empty()) {
        // A normal boot reaches this on every post-mount, long before zygote exists. The
        // monitor is already seized on init and will catch it the usual way.
        LOGI("rearm: no running zygote for %s, nothing to attach", program_path_.c_str());
        return RearmResult::NoZygote;
    }

    status_.supported = true;

    // libzygisk.so stays mapped in a zygote for its whole life -- the self-unmap only
    // happens in a specialized child -- so its presence is a reliable injected marker here
    // and makes a repeated rearm a no-op.
    //
    // A zygote that is stopped or traced is one the spawn path is injecting right now (parked
    // in SIGSTOP for the injector, or held by it): service.sh rearms while that is under way.
    // Attaching as well would load a second libzygisk.so, or break the first injection's
    // remote call, so it counts as injecting.
    bool any_zygote_was_bare = false;
    bool any_attach_launched = false;
    bool any_in_flight = false;
    for (auto pid : zygote_pids) {
        bool injected = has_library_mapped(pid, "libzygisk.so");
        if (injected || is_stopped_or_traced(pid)) {
            LOGI("rearm: zygote (pid %d) is %s injected, skipping", pid,
                 injected ? "already" : "being");
            if (injected) status_.zygote_injected = true;
            else any_in_flight = true;
        } else {
            any_zygote_was_bare = true;
            if (attach_running(pid, "--standalone", "zygote")) {
                any_attach_launched = true;
            }
        }
    }

    // system_server is only reachable this way: it is forked without an exec, so the
    // monitor never sees it, and a normal boot instead specializes it inside an
    // already-hooked zygote.
    //
    // Gate it on having found a zygote without our hooks. An injected zygote means the
    // system either booted normally or was already rearmed, and in both cases
    // system_server has run server_specialize once already -- firing it a second time
    // would re-enter every module's lifecycle. The library is not a usable marker for
    // this: a normally specialized system_server unmaps it on the way out, so its absence
    // cannot distinguish "never injected" from "injected and cleaned up".
    if (system_server_pid == -1) {
        LOGI("rearm: no running system_server");
    } else if (!any_zygote_was_bare) {
        LOGI("rearm: zygote already injected, system_server %d left alone",
             system_server_pid);
    } else {
        attach_running(system_server_pid, "--system_server", "system_server");
    }

    monitor_.update_status();
    if (!any_zygote_was_bare) {
        return any_in_flight ? RearmResult::Injecting : RearmResult::AlreadyHooked;
    }
    return any_attach_launched ? RearmResult::Injecting : RearmResult::Failed;
}
