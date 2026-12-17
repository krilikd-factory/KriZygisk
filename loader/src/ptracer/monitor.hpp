#pragma once

#include <cstdint>
#include <algorithm>
#include <string>
#include <vector>

#include "event_loop.hpp"
#include "main.hpp"
#include "types.hpp"
#include "zygote_abi.hpp"
#include "zn_targets.hpp"

// Helper to check ptrace status.
static inline bool stopped_with(int status, int sig, int event) {
    return WIFSTOPPED(status) && (status >> 8 == (sig | (event << 8)));
}

/**
 * @brief Defines the main application class for the NeoZygisk init monitor.
 *
 * This file contains the primary architectural components of the monitor daemon.
 * The core design is a single-threaded, event-driven application encapsulated
 * within the `AppMonitor` class.
 *
 * @section Architecture Overview
 *
 * The monitor's architecture is designed for stability and clarity. It revolves
 * around a central EventLoop that dispatches events to specialized, private
 * handler classes. These handlers translate low-level system events into high-level
 * commands for the main AppMonitor to process.
 *
 *
 *                       +-----------------------------------------+
 *                       |              KERNEL SPACE               |
 *                       +-----------------------------------------+
 *                            ^               ^                ^
 *                            | (ptrace)      | (signals)      | (socket I/O)
 *                            |               |                |
 *  +---------------------------------------------------------------------------------------+
 *  |                       USER SPACE (The Monitor Process)                                |
 *  |                                                                                       |
 *  |  +---------------------------------------------------------------------------------+  |
 *  |  | AppMonitor Class                                                                |  |
 *  |  |                                                                                 |  |
 *  |  |  +--------------------------+        +--------------------------------------+   |  |
 *  |  |  |        EventLoop         | <------|       Registers self with loop       |   |  |
 *  |  |  |--------------------------|        +--------------------------------------+   |  |
 *  |  |  |                          |                            |                      |  |
 *  |  |  | .Loop() method blocks,   |          (private members) |                      |  |
 *  |  |  |   waiting for events...  |       +--------------------+-------------------+  |  |
 *  |  |  |                          |       |                    |          (ptrace) |  |  |
 *  |  |  +-- dispatches events to --+       V                    V                   |  |  |
 *  |  |              |                +---------------+    +----------------+        |  |  |
 *  |  |              +--------->      | SocketHandler |    | SigChldHandler |<-------+  |  |
 *  |  |                               +---------------+    +----------------+           |  |
 *  |  |                                     ^                      ^                    |  |
 *  |  +-------------------------------------|----------------------|--------------------+  |
 *  |                                        | (calls public API)   | (calls public API)    |
 *  |                                        V                      V                       |
 *  |  +---------------------------------------------------------------------------------+  |
 *  |  |       AppMonitor Public Interface (request_stop(), update_status(), etc.)       |  |
 *  |  +---------------------------------------------------------------------------------+  |
 *  |                                        |                                              |
 *  |                                        | delegates ABI-specific logic to...           |
 *  |                                        V                                              |
 *  |                             +------------------------+                                |
 *  |                             |   ZygoteAbiManagers    |                                |
 *  |                             |   (zygote64_, etc.)    |                                |
 *  |                             +------------------------+                                |
 *  |                                                                                       |
 *  +---------------------------------------------------------------------------------------+
 *                ^                           ^                              ^
 *                |                           |                              |
 *          +-----------+               +-----------+                 +--------------+
 *          | User/CLI  |               |   Zygote  |                 | File System  |
 *          | (ctl cmd) |               |(fork/exec)|                 | (module.prop)|
 *          +-----------+               +-----------+                 +--------------+
 *
 * @section Component Roles
 *
 * 1.  **AppMonitor**: The central orchestrator and owner of all other components. It holds the
 *     application's high-level state (like `tracing_state_`) and exposes a clean public API for
 *     state transitions (e.g., `request_stop()`). It delegates ABI-specific tasks.
 *
 * 2.  **EventLoop**: A simple, generic, and passive engine. Its only job is to wait efficiently
 *     on multiple file descriptors (using `epoll`) and to wake up the correct handler when an
 *     event occurs. It is completely unaware of `ptrace`, Zygote, or sockets.
 *
 * 3.  **SocketHandler** (Private Nested Class): An internal implementation detail of AppMonitor. It
 *     owns the UNIX domain socket file descriptor. Its role is to listen for incoming user
 *     commands, parse the raw data, and translate them into clear, high-level calls to the
 *     AppMonitor's public interface (e.g., `monitor_.request_exit()`).
 *
 * 4.  **SigChldHandler** (Private Nested Class): The core of the monitoring logic. It owns the
 *     `signalfd` for `SIGCHLD` and is responsible for the entire `ptrace` lifecycle. It catches
 *     events like new process creation and `execve` calls. Like the SocketHandler, it translates
 *     these low-level system events into high-level calls and delegates ABI-specific logic to
 *     the appropriate manager.
 *
 * 5.  **ZygoteAbiManager**: A helper class that encapsulates all the state (`Status`, counters) and
 *     behavior (daemon creation, crash-loop detection) for a single architecture (64-bit or
 *     32-bit). This prevents code duplication and cleanly separates the logic for managing each
 *     Zygote type.
 */

class AppMonitor {
public:
    static constexpr char SOCKET_NAME[] = "init_monitor";

    AppMonitor();

    // Public Lifecycle Methods
    bool prepare_environment();
    void run();

    // Public Interface for state changes and notifications
    void update_status();
    void request_start();
    void request_stop(std::string reason);
    void request_exit();
    RearmResult request_rearm();
    void notify_init_detached();

    // Public Accessors for owned components
    ZygoteAbiManager &get_abi_manager();
    TracingState get_tracing_state() const;

private:
    class SocketHandler : public EventHandler {
    public:
        explicit SocketHandler(AppMonitor &monitor) : monitor_(monitor) {}
        bool Init();
        int GetFd() override;
        void HandleEvent(EventLoop &loop, uint32_t) override;
        ~SocketHandler() override;

    private:
        struct [[gnu::packed]] MsgHead {
            Command cmd;
            int length;
            char data[0];
        };
        AppMonitor &monitor_;
        std::vector<uint8_t> buf_;
        int sock_fd_ = -1;
    };

    class SigChldHandler : public EventHandler {
    public:
        explicit SigChldHandler(AppMonitor &monitor) : monitor_(monitor) {}
        // trace_init=false: the KRILIKD exec gate reports Zygote, init is left alone.
        bool Init(bool trace_init = true);
        // A task the exec gate holds right after execve(): seize it, let the gate go, and
        // run the same identification and hand-off as for a ptrace exec event.
        void adoptGated(int pid);
        // init_agent: a child of init about to exec a target. Seized with PTRACE_O_TRACEEXEC so
        // its exec is identified like any other; true if it is traced now.
        bool adoptBeforeExec(int pid);
        int GetFd() override;
        void HandleEvent(EventLoop &, uint32_t) override;
        // Stop request: interrupt init and every process still traced (stubs, candidates),
        // so each is let go at its next stop instead of staying traced.
        void InterruptAll();
        ~SigChldHandler() override;

    private:
        void handleChildEvent(int pid, int &status);
        void handleParentEvent(int pid, int &status);
        void handleNewProcess(int pid, int status);
        void handleTracedProcess(int pid, int &status);

        // returns true if process was promoted/injected, false if it should be detached
        bool handleExecEvent(int pid, int &status);

        AppMonitor &monitor_;
        int signal_fd_ = -1;
        int status_ = 0;
        bool trace_init_ = true;
        // A few pids at a time: a flat vector reuses vector<int> code already linked, std::set
        // pulled in ~1.3 KB of red-black tree code. Order does not matter to any caller.
        struct PidSet {
            std::vector<pid_t> v;
            size_t count(pid_t p) const { return std::find(v.begin(), v.end(), p) != v.end(); }
            void insert(pid_t p) { if (!count(p)) v.push_back(p); }
            void emplace(pid_t p) { insert(p); }
            void erase(pid_t p) {
                auto it = std::find(v.begin(), v.end(), p);
                if (it != v.end()) { *it = v.back(); v.pop_back(); }
            }
            auto begin() const { return v.begin(); }
            auto end() const { return v.end(); }
        };
        PidSet process_;
        PidSet stub_processes_;
    };

    // KRILIKD exec gate (/dev/krilikd_exec_gate, opt-in kernel feature): when present the
    // monitor learns of Zygote execs from the kernel instead of tracing init all boot.
    class ExecGateHandler : public EventHandler {
    public:
        explicit ExecGateHandler(AppMonitor &monitor) : monitor_(monitor) {}
        bool Init();
        int GetFd() override { return fd_; }
        void HandleEvent(EventLoop &loop, uint32_t) override;
        ~ExecGateHandler() override;
        bool command(const char *cmd);
        void release(int pid);
        void close_gate();
        bool open() const { return fd_ >= 0; }

    private:
        AppMonitor &monitor_;
        int fd_ = -1;
    };

    // init_agent=1 (off by default; upstream NyaZygisk): libsys_bridge.so lives in init and,
    // before init (or a child of it) execs a Zygote, hyos_spawner or ZN service, sends a datagram
    // here and waits up to a second. The child is seized right then, so its exec arrives as a
    // normal PTRACE_EVENT_EXEC, and init itself is never traced.
    class InitBridgeHandler : public EventHandler {
    public:
        explicit InitBridgeHandler(AppMonitor &monitor) : monitor_(monitor) {}
        bool Init();
        int GetFd() override { return fd_; }
        void HandleEvent(EventLoop &loop, uint32_t) override;
        void Close();
        ~InitBridgeHandler() override { Close(); }

    private:
        AppMonitor &monitor_;
        int fd_ = -1;
    };

    // One pidfd on the injected Zygote. detach_init_after_boot (ptrace mode): when that Zygote
    // exits, init is traced again before or right after it is restarted. Exec gate mode: the
    // gate, disarmed after injection, is armed again. Either way a Zygote restart is still
    // caught; without a pidfd init stays traced / the gate stays armed.
    class ZygoteWatchHandler : public EventHandler {
    public:
        explicit ZygoteWatchHandler(AppMonitor &monitor) : monitor_(monitor) {}
        bool Watch(pid_t pid);
        void Clear();
        bool active() const { return fd_ >= 0; }
        int GetFd() override { return fd_; }
        void HandleEvent(EventLoop &loop, uint32_t) override;
        ~ZygoteWatchHandler() override { Clear(); }

    private:
        AppMonitor &monitor_;
        int fd_ = -1;
        pid_t pid_ = -1;
    };

    // HyperOS: hyos_spawner is caught through init too, so the detach waits for it (30 s
    // at most). One-shot timerfd, no polling.
    class DetachTimerHandler : public EventHandler {
    public:
        explicit DetachTimerHandler(AppMonitor &monitor) : monitor_(monitor) {}
        bool Init();
        void Arm(int seconds);
        void Disarm();
        int GetFd() override { return fd_; }
        void HandleEvent(EventLoop &, uint32_t) override;
        ~DetachTimerHandler() override;

    private:
        AppMonitor &monitor_;
        int fd_ = -1;
        bool armed_ = false;
    };

    bool is_intentionally_detached() const;
    // init_agent: install the bridge into init (tracer --init-agent); false falls back to ptrace.
    bool start_init_agent();
    void write_init_targets();
    bool agent_mode_ = false;
    // zn_services=1: the native services zn_modules.txt names (zn_targets.hpp). Read again
    // when config.prop changes; force: also when it did not (start, rearm).
    void refresh_zn_targets(bool force = false);
    bool zn_services_active() const { return zn_services_ && !zn_targets_.empty(); }
    void try_auto_detach_init();
    // Exec gate mode: disarm the gate once Zygote is injected, arm it again when Zygote dies.
    void try_idle_gate();
    void mark_system_server_started() { system_server_started_ = true; }
    // The boot timeline: CLOCK_BOOTTIME of the first injection / system_server of this run.
    void mark_milestone(int64_t &ms);  // int64_t: 32-bit long overflows after ~24.8 days uptime
    int64_t zygote_injected_ms_ = -1;
    int64_t system_server_ms_ = -1;
    void mark_hyos_spawner_ready();
    void reset_boot_milestones();
    void on_zygote_exit(pid_t pid);

    void on_gate_safemode();
    void write_monitor_mode(const char *mode = nullptr);
    void set_tracing_state(TracingState state);
    void write_abi_status_section(std::string &status_text, const Status &daemon_status);

    // Owned Components (Declaration order must match initializer list)
    EventLoop event_loop_;
    SocketHandler socket_handler_;
    SigChldHandler ptrace_handler_;
    ExecGateHandler gate_handler_;
    InitBridgeHandler bridge_handler_;
    ZygoteWatchHandler zygote_watch_;
    DetachTimerHandler detach_timer_;
    ZygoteAbiManager zygote_;

    // Private State
    bool gate_mode_ = false;
    bool gate_idle_ = false;       // exec gate disarmed while the injected Zygote lives
    const char *gate_fallback_ = nullptr;  // why a present exec gate is not used (status file)
    bool system_server_started_ = false;
    bool hyos_spawner_present_ = false;
    bool hyos_spawner_ready_ = false;
    bool zygote32_seen_ = false;   // a 32-bit Zygote started next to this one (not injected)
    int init_detaches_ = 0;   // this boot, for the status file
    TracingState tracing_state_;
    std::string monitor_stop_reason_;
    std::string prop_path_;
    std::string pre_section_;
    std::string post_section_;
    std::string last_written_status_;
    long initial_version_code_ = -1;
    bool zn_services_ = false;
    zn_targets::Targets zn_targets_;
    struct timespec zn_cfg_mtime_ {};
    bool zn_keep_logged_ = false;  // "kept for native services" said once per decision kind
};

