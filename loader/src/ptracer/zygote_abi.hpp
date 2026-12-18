#pragma once

#include <sys/types.h>

#include <string>
#include <string_view>
#include <vector>

#include "main.hpp"
#include "types.hpp"

// Forward declaration to break circular dependency
class AppMonitor;

/**
 * @brief Manages all state and logic for a single target architecture (ABI).
 *
 * This class is responsible for tracking the status of Zygote and the helper
 * daemon for a specific ABI (e.g., 64-bit). It handles crash-loop detection,
 * daemon creation, and pre-injection safety checks.
 */
class ZygoteAbiManager {
public:
    static constexpr int CRASH_LOOP_RETRY_COUNT = 5;
    static constexpr int CRASH_LOOP_WINDOW_SECONDS = 60;

    ZygoteAbiManager(AppMonitor& monitor, bool is_64bit);

    // Public Interface for event handling
    bool handle_daemon_exit_if_match(int pid, int process_status);
    const char* check_and_prepare_injection();

    /// Starts the daemon at monitor startup, before any Zygote exists.
    ///
    /// Two reasons, both measured on a device. A daemon forked at the moment Zygote execs
    /// is given the pid right after Zygote's -- three boots in a row read 5189/5191,
    /// 5149/5150 and 5166/5168 -- and `kill(pid, 0)` answers EPERM for a live process and
    /// ESRCH for a dead one whatever its uid, so any app can find "a live process one or
    /// two pids after Zygote" without reading /proc at all. That is the number Zygisk
    /// Detector 1.3.7 prints as its candidate pid. Started here the daemon sits next to the
    /// monitor instead, among the init services of post-fs-data. The second reason is
    /// plain speed: a tracee that reaches the daemon before its socket is bound spends up
    /// to four seconds in Connect()'s retries, and that stall is per spawn.
    void start_daemon_early();

    // For non-Zygote targets such as hyos_spawner: makes sure the daemon exists (the
    // target may exec before Zygote does) without touching the Zygote crash-loop
    // counter or the zygote_injected flag. Returns nullptr if the daemon is unavailable.
    const char* prepare_aux_injection();

    /// Live-attach to this ABI's zygote and to system_server if they are already running
    /// and not yet injected. Returns the immediate outcome without blocking the event loop.
    RearmResult rearm();

    /// This ABI's running zygote processes (started by init, zygote argv) and whether a
    /// system_server runs: the facts detach_init_after_boot needs before it lets init go.
    std::vector<pid_t> running_zygotes(bool *system_server_running = nullptr) const;

    // Public methods for state modification
    const Status& get_status() const;
    void notify_injected();
    /// The injected Zygote exited (pidfd): it is not injected any more until a new one is.
    void notify_zygote_exited();
    void notify_system_server_started();
    void set_daemon_info(std::string_view info);
    void set_daemon_crashed(std::string_view error);

    const char* const abi_name_;
    const std::string program_path_;

private:
    bool is_in_crash_loop();

    /// Whether the running daemon's module snapshot is known to match the mounted modules.
    /// A daemon forked by start_daemon_early() may precede the module mount, so the first
    /// injection refreshes it; one forked later loads the current set itself.
    bool daemon_snapshot_refreshed_ = true;
    StartCounter daemon_restarts_;

    /// Makes sure the next pid the kernel hands out is not adjacent to a running Zygote's,
    /// by moving /proc/sys/kernel/ns_last_pid past the guard window. Best effort: on a
    /// kernel or policy that refuses the write the daemon is forked anyway.
    void move_pid_cursor_away_from_zygote();

    /// Brings the daemon's module snapshot up to date when it was started before the
    /// modules were mounted. \p just_started says the caller forked it in this call.
    void refresh_snapshot_if_stale(bool just_started);

    /// Starts this ABI's daemon if no live one is recorded. \p started, when given, reports
    /// whether this call forked one, which tells a caller that the daemon is still coming up
    /// and that its module snapshot is new.
    bool ensure_daemon_created(bool* started = nullptr);

    /// Fork off `tracer trace <pid> <mode_flag>` for one already-running process.
    bool attach_running(pid_t pid, const char* mode_flag, const char* what);

    Status status_;
    StartCounter counter;

    /// Absolute paths, resolved once from /proc/self/exe. Relative ones would be read
    /// against a working directory that does not survive a reinstall, which is routine under
    /// a temp root. A hot install renames the live module directory into ksud's trash rather
    /// than deleting it, so the failure is not ENOENT but worse: every exec would keep
    /// succeeding and keep running the previous build, until the next boot clears the trash.
    std::string tracer_path_;
    std::string daemon_path_;
    AppMonitor& monitor_;
};
