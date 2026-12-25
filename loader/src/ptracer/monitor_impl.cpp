#include <fcntl.h>
#include <linux/eventpoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cctype>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "daemon.hpp"
#include "files.hpp"
#include "gate_idle.hpp"
#include "gate_proto.hpp"
#include "krilikd_caps.hpp"
#include "logging.hpp"
#include "init_bridge_protocol.hpp"
#include "monitor.hpp"
#include "utils.hpp"

namespace {

constexpr const char *kDetachedAfterBootReason = "detached after boot";
constexpr int kHyosSpawnerWaitSeconds = 30;
constexpr int kRestartCheckSeconds = 3;

// detach_init_after_boot=1 in config.prop (off by default). Read at each decision, like the
// other monitor switches, so a WebUI change applies without a restart.
bool is_detach_init_enabled() {
    std::string config = zygiskd::GetTmpPath() + "/config.prop";
    bool on = false;
    if (auto fp = xopen_file(config.c_str(), "re")) {
        file_readline(true, fp.get(), [&](std::string_view line) {
            if (line == "detach_init_after_boot=1") on = true;
            return !on;
        });
    }
    return on;
}

// init_agent=1 in config.prop (off by default): the resident init bridge replaces tracing init.
bool is_init_agent_enabled() {
    std::string config = zygiskd::GetTmpPath() + "/config.prop";
    bool on = false;
    if (auto fp = xopen_file(config.c_str(), "re")) {
        file_readline(true, fp.get(), [&](std::string_view line) {
            if (line == "init_agent=1") on = true;
            return !on;
        });
    }
    return on;
}

}  // namespace

// --- AppMonitor Method Implementations ---

AppMonitor::AppMonitor()
    : event_loop_(),
      socket_handler_(*this),
      ptrace_handler_(*this),
      gate_handler_(*this),
      bridge_handler_(*this),
      zygote_watch_(*this),
      detach_timer_(*this),
#if defined(__LP64__)
      zygote_(*this, true),
#else
      zygote_(*this, false),
#endif
      tracing_state_(TRACING) {
#if defined(__LP64__)
    hyos_spawner_present_ = access("/system_ext/bin/hyos_spawner", X_OK) == 0;
    if (hyos_spawner_present_ && !find_processes_by_exe("/system_ext/bin/hyos_spawner").empty()) {
        hyos_spawner_ready_ = true;
    }
#endif
}

bool AppMonitor::is_intentionally_detached() const {
    return !gate_mode_ && !agent_mode_ && (tracing_state_ == STOPPING || tracing_state_ == STOPPED) &&
           monitor_stop_reason_ == kDetachedAfterBootReason;
}

void AppMonitor::mark_hyos_spawner_ready() {
    hyos_spawner_ready_ = true;
    detach_timer_.Disarm();
}

// Not std::to_string: it links libc++'s number formatting, about 45 KB more for one line.
static void append_decimal(std::string &s, int64_t v) {
    char b[24];
    int n = 0;
    do b[n++] = static_cast<char>('0' + v % 10); while ((v /= 10) > 0);
    while (n > 0) s += b[--n];
}

// Kept once: a Zygote restart later in the boot does not move the boot timeline.
void AppMonitor::mark_milestone(int64_t &ms) {
    if (ms >= 0) return;
    struct timespec ts {};
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) ms = (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// A new Zygote (boot or restart): wait for its system_server before letting init go again.
void AppMonitor::reset_boot_milestones() {
    system_server_started_ = false;
    detach_timer_.Disarm();
}

void AppMonitor::refresh_zn_targets(bool force) {
    const std::string config = zygiskd::GetTmpPath() + "/config.prop";
    struct stat st {};
    const bool have = stat(config.c_str(), &st) == 0;
    if (!force && have && st.st_mtim.tv_sec == zn_cfg_mtime_.tv_sec &&
        st.st_mtim.tv_nsec == zn_cfg_mtime_.tv_nsec) {
        return;
    }
    zn_cfg_mtime_ = have ? st.st_mtim : timespec{};
    bool on = false;
    if (auto fp = xopen_file(config.c_str(), "re")) {
        file_readline(true, fp.get(), [&](std::string_view line) {
            if (line == "zn_services=1") on = true;
            return !on;
        });
    }
    const bool was_active = zn_services_active();
    const zn_targets::Targets old_targets = zn_targets_;
    zn_services_ = on;
    zn_targets_ = {};
    if (on) {
        std::string root = get_module_dir();
        auto slash = root.rfind('/');
        root = slash == std::string::npos || slash == 0 ? std::string("/data/adb/modules") : root.substr(0, slash);
        zn_targets_ = zn_targets::load(root);
        LOGI("zn_services: %zu name and %zu path target(s)", zn_targets_.names.size(),
             zn_targets_.paths.size());
        if (gate_mode_ && gate_handler_.open()) {
            for (const auto &p : zn_targets::watch_paths(zn_targets_)) {
                std::string cmd = "watch " + p;
                if (!gate_handler_.command(cmd.c_str())) LOGW("exec gate: cannot watch %s", p.c_str());
            }
        }
    }
    if (was_active != zn_services_active()) zn_keep_logged_ = false;
    const bool changed = was_active != zn_services_active() ||
                         old_targets.names != zn_targets_.names || old_targets.paths != zn_targets_.paths;
    if (agent_mode_ && changed) {
        write_init_targets();
        // The resident bridge reads init_targets when it is configured: configure it again.
        const char *tracer = zygote_.prepare_aux_injection();
        auto child = tracer ? fork_dont_care() : -1;
        if (child == 0) {
            execl(tracer, basename(tracer), "trace", "1", "--init-agent", nullptr);
            _exit(1);
        }
    }
    // Native services can be started at any time: init stays traced, the gate armed.
    if (zn_services_active()) {
        if (gate_mode_ && gate_idle_ && gate_handler_.command("arm")) {
            gate_idle_ = false;
            zygote_watch_.Clear();
            LOGI("exec gate armed again for native services");
        } else if (!gate_mode_ && is_intentionally_detached()) {
            request_start();
        }
    }
}

// Release PID 1 once boot is done: Zygote injected, system_server up (and hyos_spawner on
// HyperOS). Only in ptrace mode - with the exec gate init is never traced - and only when the
// injected Zygote can be watched through a pidfd, so that its restart is still caught.
void AppMonitor::try_auto_detach_init() {
    if (gate_mode_) {
        try_idle_gate();  // the gate's counterpart: disarm it instead of releasing init
        return;
    }
    if (agent_mode_) return;  // init is not traced: nothing to release
    if (tracing_state_ != TRACING) return;
    if (!zygote_.get_status().zygote_injected || !system_server_started_) return;
    // Last: this one opens and reads config.prop, and the function runs at every exec of a
    // process init forked, with that process held in its ptrace stop.
    if (!is_detach_init_enabled()) return;
    if (zn_services_active()) {
        if (!zn_keep_logged_) LOGI("detach_init_after_boot: init stays traced for ZN native services");
        zn_keep_logged_ = true;
        return;
    }
#if defined(__LP64__)
    if (hyos_spawner_present_ && !hyos_spawner_ready_) {
        LOGI("detach_init_after_boot: waiting for hyos_spawner before releasing init");
        detach_timer_.Arm(kHyosSpawnerWaitSeconds);
        return;
    }
#endif
    detach_timer_.Disarm();
    auto zygotes = zygote_.running_zygotes();
    if (zygotes.size() != 1) {
        LOGW("detach_init_after_boot: %zu zygotes, keeping init traced",
             zygotes.size());
        return;
    }
    if (!zygote_watch_.Watch(zygotes[0]) || !event_loop_.RegisterHandler(zygote_watch_, EPOLLIN)) {
        zygote_watch_.Clear();
        LOGW("detach_init_after_boot: no pidfd for zygote %d, init stays traced", zygotes[0]);
        return;
    }
    LOGI("detach_init_after_boot: releasing init, watching zygote %d for a restart", zygotes[0]);
    request_stop(kDetachedAfterBootReason);
}

// Exec gate mode, once Zygote is injected (and hyos_spawner caught on HyperOS): nothing needs
// gating until that Zygote dies, so the gate is disarmed and a pidfd watches the Zygote. While
// disarmed, the kernel holds nothing and counts nothing: other processes that run app_process
// again (shell tools, other Zygisk helpers) can no longer push the gate into its safe mode,
// which on the Ace 6 tripped a minute into every boot. Without a pidfd, or with more than one
// Zygote of this ABI, the gate stays armed as before. monitor_mode stays "exec_gate".
void AppMonitor::try_idle_gate() {
    gate_idle::State s;
    s.gate_mode = gate_mode_;
    s.tracing = tracing_state_ == TRACING;
    s.idle = gate_idle_;
    s.zygote_injected = zygote_.get_status().zygote_injected;
#if defined(__LP64__)
    s.hyos_spawner_present = hyos_spawner_present_;
    s.hyos_spawner_ready = hyos_spawner_ready_;
#endif
    auto decision = gate_idle::decide(s);
    if (decision == gate_idle::Idle::NotApplicable) return;
    if (zn_services_active()) {
        if (!zn_keep_logged_) LOGI("exec gate: kept armed for ZN native services");
        zn_keep_logged_ = true;
        return;
    }
    if (decision == gate_idle::Idle::WaitHyos) {
        LOGI("exec gate: waiting for hyos_spawner before disarming");
        detach_timer_.Arm(kHyosSpawnerWaitSeconds);
        return;
    }
    detach_timer_.Disarm();
    auto zygotes = zygote_.running_zygotes();
    s.zygotes = zygotes.size();
    if (gate_idle::decide(s) != gate_idle::Idle::Disarm) {
        LOGW("exec gate: %zu zygotes, keeping the gate armed", zygotes.size());
        return;
    }
    if (!zygote_watch_.Watch(zygotes[0]) || !event_loop_.RegisterHandler(zygote_watch_, EPOLLIN)) {
        zygote_watch_.Clear();
        LOGW("exec gate: cannot watch zygote %d (no pidfd), keeping the gate armed", zygotes[0]);
        return;
    }
    if (!gate_handler_.command("disarm")) {
        zygote_watch_.Clear();
        return;
    }
    gate_idle_ = true;
    LOGI("exec gate disarmed: zygote %d injected, armed again when it exits", zygotes[0]);
}

// The watched Zygote is gone. Exec gate mode: arm the gate again at once, so the Zygote init
// restarts is caught as at boot. Ptrace mode: trace init again at once. A Zygote that slipped
// through before that is picked up by a live attach (rearm) a few seconds later, and in ptrace
// mode also right away.
void AppMonitor::on_zygote_exit(pid_t pid) {
    zygote_watch_.Clear();
    switch (gate_idle::on_zygote_exit(gate_mode_, gate_idle_, tracing_state_ == TRACING)) {
    case gate_idle::OnZygoteExit::PtracePath:
        break;
    case gate_idle::OnZygoteExit::Ignore:
        return;
    case gate_idle::OnZygoteExit::ClearOnly:
        gate_idle_ = false;
        zygote_.notify_zygote_exited();
        update_status();
        return;
    case gate_idle::OnZygoteExit::Rearm:
        gate_idle_ = false;
        zygote_.notify_zygote_exited();
        reset_boot_milestones();
        if (!gate_handler_.command("arm")) {
            LOGW("zygote %d exited and the exec gate cannot be armed again", pid);
            on_gate_safemode();  // the kernel switched it off: trace init from here
            return;
        }
        LOGW("zygote %d exited, exec gate armed again", pid);
        detach_timer_.Arm(kRestartCheckSeconds);
        update_status();
        return;
    }
    if (!is_intentionally_detached()) return;
    LOGW("zygote %d exited, tracing init again", pid);
    reset_boot_milestones();
    request_start();
    zygote_.rearm();
    detach_timer_.Arm(kRestartCheckSeconds);
    update_status();
}

bool AppMonitor::ZygoteWatchHandler::Watch(pid_t pid) {
    Clear();
#ifdef __NR_pidfd_open
    fd_ = static_cast<int>(syscall(__NR_pidfd_open, pid, 0));
#endif
    if (fd_ < 0) {
        fd_ = -1;
        return false;
    }
    fcntl(fd_, F_SETFD, FD_CLOEXEC);
    pid_ = pid;
    return true;
}

void AppMonitor::ZygoteWatchHandler::Clear() {
    if (fd_ >= 0) close(fd_);  // closing also removes it from the epoll set
    fd_ = -1;
    pid_ = -1;
}

void AppMonitor::ZygoteWatchHandler::HandleEvent(EventLoop &, uint32_t) {
    monitor_.on_zygote_exit(pid_);
}

bool AppMonitor::DetachTimerHandler::Init() {
    fd_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd_ < 0) {
        PLOGE("create detach timerfd");
        return false;
    }
    return true;
}

void AppMonitor::DetachTimerHandler::Arm(int seconds) {
    if (fd_ < 0 || armed_) return;
    struct itimerspec its{};
    its.it_value.tv_sec = seconds;
    if (timerfd_settime(fd_, 0, &its, nullptr) == 0) armed_ = true;
    else PLOGE("arm detach timerfd");
}

void AppMonitor::DetachTimerHandler::Disarm() {
    if (fd_ < 0 || !armed_) return;
    struct itimerspec its{};
    timerfd_settime(fd_, 0, &its, nullptr);
    armed_ = false;
}

AppMonitor::DetachTimerHandler::~DetachTimerHandler() {
    if (fd_ >= 0) close(fd_);
}

void AppMonitor::DetachTimerHandler::HandleEvent(EventLoop &, uint32_t) {
    uint64_t expirations = 0;
    while (read(fd_, &expirations, sizeof(expirations)) == sizeof(expirations)) {}
    if (!armed_) return;
    armed_ = false;
    // After a Zygote restart: a Zygote that is up but still bare gets a live attach.
    if (monitor_.tracing_state_ == TRACING && !monitor_.zygote_.get_status().zygote_injected) {
        LOGI("detach_init_after_boot: zygote not injected after restart, live attach");
        monitor_.zygote_.rearm();
    }
#if defined(__LP64__)
    if (monitor_.hyos_spawner_present_ && !monitor_.hyos_spawner_ready_) {
        LOGW("detach_init_after_boot: no hyos_spawner after %ds, releasing init",
             kHyosSpawnerWaitSeconds);
        monitor_.hyos_spawner_ready_ = true;
    }
#endif
    monitor_.try_auto_detach_init();
}

ZygoteAbiManager &AppMonitor::get_abi_manager() { return zygote_; }

TracingState AppMonitor::get_tracing_state() const { return tracing_state_; }

void AppMonitor::set_tracing_state(TracingState state) { tracing_state_ = state; }

void AppMonitor::write_abi_status_section(std::string &status_text, const Status &daemon_status) {
    auto abi_name = this->zygote_.abi_name_;
    if (daemon_status.supported) {
        status_text += "zygote_";
        status_text += abi_name;
        status_text += "_status=";
        if (tracing_state_ != TRACING && !is_intentionally_detached())
            status_text += "unknown";
        else if (daemon_status.zygote_injected)
            status_text += "injected";
        else
            status_text += "not_injected";
        status_text += "\ndaemon_";
        status_text += abi_name;
        status_text += "_status=";
        if (tracing_state_ == EXITING) {
            status_text += "exited";
        } else if (daemon_status.daemon_running) {
            status_text += "running";
            if (!daemon_status.daemon_info.empty()) {
                status_text += "\n";
                status_text += daemon_status.daemon_info;
            }
        } else {
            status_text += "crashed";
            if (!daemon_status.daemon_error_info.empty()) {
                status_text += "\ndaemon_";
                status_text += abi_name;
                status_text += "_error=";
                status_text += daemon_status.daemon_error_info;
            }
        }
        if (zygote32_seen_) status_text += "\nzygote_32_status=unsupported";
    }
}

void AppMonitor::update_status() {
    const auto &d_status = zygote_.get_status();

    const bool monitor_ok = tracing_state_ == TRACING || is_intentionally_detached();
    bool abi_ok = d_status.supported && d_status.daemon_running && d_status.zygote_injected;
    // KriZygisk: the module card reads at a glance - one tone dot, then each part with its mark.
    const char *tone = (monitor_ok && abi_ok) ? "\U0001F7E2" : (monitor_ok ? "\U0001F7E1" : "\U0001F534");
    const char *monitor_icon = monitor_ok ? "\u2705" : "\u274C";
    const char *abi_icon = abi_ok ? "\u2705" : "\u274C";

    const char *abi_pretty;
    if (strcmp(zygote_.abi_name_, "64") == 0) {
        abi_pretty = "64-bit";
    } else if (strcmp(zygote_.abi_name_, "32") == 0) {
        abi_pretty = "32-bit";
    } else {
        abi_pretty = zygote_.abi_name_;
    }

    std::string runtime_status;
    runtime_status.reserve(256);
    runtime_status += pre_section_;
    if (!pre_section_.empty() && pre_section_.back() != '\n') {
        runtime_status += '\n';
    }
    // "[🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote 64-bit ✅] <description>". The bracketed block
    // carries "Monitor" so the next start strips it again (see the description parser below).
    runtime_status += "description=[";
    runtime_status += tone;
    runtime_status += " KriZygisk \u00B7 \U0001F6F0\uFE0F Monitor ";
    runtime_status += monitor_icon;
    runtime_status += " \u00B7 \U0001F9EC Zygote ";
    runtime_status += abi_pretty;
    runtime_status += " ";
    runtime_status += abi_icon;
    runtime_status += "] ";
    runtime_status += post_section_;
    if (!post_section_.empty() && post_section_.back() != '\n') {
        runtime_status += '\n';
    } else if (post_section_.empty()) {
        runtime_status += '\n';
    }

    // The status file is a read-only interface for other tools (AutoSystemBoost and others):
    // its name stays the plain ASCII "KriZygisk" whatever styling the manager card's name uses
    // (module.prop shows "-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸", Unicode bold letters, like ASB's card).
    std::string installed_status;
    installed_status.reserve(512);
    {
        size_t pos = 0;
        while (pos < runtime_status.size()) {
            size_t eol = runtime_status.find('\n', pos);
            const size_t end = eol == std::string::npos ? runtime_status.size() : eol + 1;
            std::string_view line(runtime_status.data() + pos, end - pos);
            if (line.starts_with("name=")) {
                installed_status += "name=KriZygisk\n";
            } else {
                installed_status.append(line);
            }
            pos = end;
        }
    }
    installed_status += "monitor_status=";
    switch (tracing_state_) {
    case TRACING:
        installed_status += "tracing";
        break;
    case STOPPING:
        [[fallthrough]];
    case STOPPED:
        installed_status += is_intentionally_detached() ? "detached" : "stopped";
        break;
    case EXITING:
        installed_status += "exited";
        break;
    }
    if (tracing_state_ != TRACING && !monitor_stop_reason_.empty()) {
        installed_status += "\nmonitor_stop_reason=";
        installed_status += monitor_stop_reason_;
    }
    // The KRILIKD exec gate is there but was not used this boot (open / protocol / refused).
    if (gate_fallback_) {
        installed_status += "\nmonitor_gate_fallback=";
        installed_status += gate_fallback_;
    }
    if (zygote_injected_ms_ >= 0) {
        installed_status += "\nmonitor_zygote_injected_ms=";
        append_decimal(installed_status, zygote_injected_ms_);
    }
    if (system_server_ms_ >= 0) {
        installed_status += "\nmonitor_system_server_ms=";
        append_decimal(installed_status, system_server_ms_);
    }
    installed_status += '\n';
    write_abi_status_section(installed_status, d_status);
    installed_status += '\n';

    if (installed_status == last_written_status_) {
        return;
    }
    last_written_status_ = installed_status;

    if (!atomic_write_file(prop_path_, installed_status)) {
        LOGE("Failed to write runtime module.prop: %s", prop_path_.c_str());
    }

    const auto module_prop = get_module_dir() + "/module.prop";
    bool should_write_installed_prop = true;
    if (initial_version_code_ >= 0) {
        auto cur_file = xopen_file(module_prop.c_str(), "r");
        if (cur_file != nullptr) {
            file_readline(false, cur_file.get(), [&](std::string_view line_view) -> bool {
                if (line_view.starts_with("versionCode=")) {
                    std::string code_str(line_view.substr(12));
                    while (!code_str.empty() && (code_str.back() == '\r' || code_str.back() == '\n' ||
                                                 code_str.back() == ' ' || code_str.back() == '\t')) {
                        code_str.pop_back();
                    }
                    char *end_ptr = nullptr;
                    long disk_code = strtol(code_str.c_str(), &end_ptr, 10);
                    if (end_ptr != code_str.c_str() && disk_code > initial_version_code_) {
                        LOGI("module.prop is newer on disk (%ld > %ld), left alone",
                             disk_code, initial_version_code_);
                        should_write_installed_prop = false;
                        return false;
                    }
                }
                return true;
            });
        }
    }

    if (should_write_installed_prop) {
        // The card's text changes only when the monitor or Zygote mark flips, while this
        // function also runs for every change of the work-directory file (milestones, the
        // daemon's section). Writing the same bytes again was a temporary file, an fsync and
        // a rename on /data each time, on the monitor's only thread. Compared with the file,
        // not with a remembered text, so a card that something else rewrote is still restored.
        std::string on_disk;
        if (int fd = ::open(module_prop.c_str(), O_RDONLY | O_CLOEXEC); fd >= 0) {
            char buf[1024];
            ssize_t r;
            while (on_disk.size() <= runtime_status.size() &&
                   (r = TEMP_FAILURE_RETRY(::read(fd, buf, sizeof(buf)))) > 0) {
                on_disk.append(buf, static_cast<size_t>(r));
            }
            ::close(fd);
        }
        if (on_disk == runtime_status) return;
        if (!atomic_write_file(module_prop, runtime_status)) {
            LOGE("Failed to write installed module.prop: %s", module_prop.c_str());
        }
    }
}

bool AppMonitor::prepare_environment() {
    prop_path_ = zygiskd::GetTmpPath() + "/module.prop";
    int fd = open(prop_path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        close(fd);
    } else {
        PLOGE("create runtime module.prop");
    }
    // From the module directory, never the working directory: the late-load entry point is
    // a root shell, whose working directory is wherever the user happened to be, and a
    // monitor that cannot read this gives up before arming anything.
    const auto module_prop = get_module_dir() + "/module.prop";
    auto orig_prop = xopen_file(module_prop.c_str(), "r");
    if (orig_prop == nullptr) {
        PLOGE("open %s", module_prop.c_str());
        return false;
    }
    pre_section_ = "";
    post_section_ = "";
    initial_version_code_ = -1;
    bool post = false;
    auto is_generated_key = [](std::string_view line) {
        return line.starts_with("monitor_") || line.starts_with("zygote_") ||
               line.starts_with("daemon_");
    };
    file_readline(false, orig_prop.get(), [&](std::string_view line_view) -> bool {
        std::string line(line_view);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (line.find_first_not_of(" \t") == std::string::npos) return true;
        if (is_generated_key(line)) return true;
        if (line.starts_with("versionCode=")) {
            std::string code_str = line.substr(12);
            char *end_ptr = nullptr;
            long val = strtol(code_str.c_str(), &end_ptr, 10);
            if (end_ptr != code_str.c_str()) {
                initial_version_code_ = val;
            }
        }
        if (line.starts_with("description=")) {
            if (post) return true;
            post = true;
            std::string desc_val = line.substr(12);
            bool cleaning = true;
            while (cleaning) {
                cleaning = false;
                // A status block written by an earlier run: the old "[Monitor: ...]" form or the
                // KriZygisk "[🟢 KriZygisk · 🛰️ Monitor ✅ ...]" form - any leading [...] naming Monitor.
                if (desc_val.starts_with("[")) {
                    auto closing_bracket = desc_val.find(']');
                    if (closing_bracket != std::string::npos &&
                        desc_val.find("Monitor") < closing_bracket) {
                        desc_val = desc_val.substr(closing_bracket + 1);
                        cleaning = true;
                    }
                }
                if (!desc_val.empty()) {
                    size_t first_valid = desc_val.find_first_not_of("= \t");
                    if (first_valid == std::string::npos) {
                        desc_val = "";
                    } else if (first_valid > 0) {
                        desc_val = desc_val.substr(first_valid);
                        cleaning = true;
                    }
                }
            }
            // An earlier monitor joined the line after an empty description onto it
            // ("description=[...] managedFeatures=kernel_umount"), which hid managedFeatures
            // and, from v2.7, updateJson and banner from the manager. A description that is
            // only "key=value" is that line: give it its own line back.
            auto is_prop_line = [](std::string_view v) {
                size_t eq = v.find('=');
                if (eq == std::string_view::npos || eq == 0) return false;
                for (size_t i = 0; i < eq; ++i) {
                    char c = v[i];
                    if (!(isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.')) return false;
                }
                return v.find(' ') == std::string_view::npos;
            };
            if (is_prop_line(desc_val)) {
                post_section_ += "\n";
            }
            post_section_ += desc_val;
        } else {
            if (post) {
                // Every line after the description keeps its own line, also when the
                // description itself is empty.
                post_section_ += "\n";
                post_section_ += line;
            } else {
                if (!pre_section_.empty()) pre_section_ += "\n";
                pre_section_ += line;
            }
        }
        return true;
    });
    update_status();
    return true;
}

void AppMonitor::run() {
    event_loop_.Init();
    // A handler that failed to initialise has no usable fd, so registering it would leave
    // the monitor running blind: the control socket would accept nothing and `ctl` would
    // appear to succeed while the monitor never hears it. Refuse to start instead.
    // The ptrace handler goes first because it is the one that can lose: seizing init
    // fails for whoever comes second. Taking the control socket is unconditional and
    // unlinks whatever holds the name, so doing it before that is settled would leave a
    // monitor that then exits having unbound the socket of the one still tracing.
    // With the KRILIKD exec gate the kernel reports Zygote execs, so init is never traced;
    // without it (any other kernel, or exec_gate=off) the monitor traces init as before.
    refresh_zn_targets(true);  // before the gate: its watch list includes the service paths
    // Before anything is armed, so the daemon's pid is allocated here among the post-fs-data
    // services rather than one or two pids after Zygote's, and so its socket is bound long
    // before the first tracee asks for it.
    zygote_.start_daemon_early();
    gate_mode_ = gate_handler_.Init();
    // The exec gate wins: with it the kernel reports execs, and nothing is loaded into init.
    if (!gate_mode_ && is_init_agent_enabled()) agent_mode_ = start_init_agent();
    write_monitor_mode();
    update_status();  // monitor_gate_fallback, when a present gate was not taken
    if (!ptrace_handler_.Init(!gate_mode_ && !agent_mode_)) {
        LOGE("failed to initialise the ptrace handler, exiting...");
        return;
    }
    event_loop_.RegisterHandler(ptrace_handler_, EPOLLIN | EPOLLET);
    if (gate_mode_) {
        event_loop_.RegisterHandler(gate_handler_, EPOLLIN | EPOLLET);
        LOGI("exec gate armed, init not traced");
    }
    if (agent_mode_) {
        event_loop_.RegisterHandler(bridge_handler_, EPOLLIN | EPOLLET);
        LOGI("init bridge active, init not traced");
        // A Zygote init started while the bridge was being placed sent no event (upstream #91
        // recovers it in a bounded live-attach window): attach to it now, once, as rearm does.
        if (!zygote_.running_zygotes().empty()) {
            LOGW("init_agent: zygote started during the bridge bootstrap, attaching live");
            zygote_.rearm();
        }
    }
    // Both modes: the hyos_spawner wait and the check after a Zygote restart.
    if (detach_timer_.Init()) {
        event_loop_.RegisterHandler(detach_timer_, EPOLLIN | EPOLLET);
    }
    if (!socket_handler_.Init()) {
        LOGE("failed to initialise the control socket handler, exiting...");
        return;
    }
    event_loop_.RegisterHandler(socket_handler_, EPOLLIN | EPOLLET);
    event_loop_.Loop();
}

void AppMonitor::request_start() {
    if (agent_mode_) {
        // Stopped: the bridge's events were answered without adopting anything.
        tracing_state_ = TRACING;
        monitor_stop_reason_.clear();
        update_status();
        return;
    }
    if (gate_mode_) {
        if (tracing_state_ != TRACING && gate_handler_.command("arm")) {
            LOGI("exec gate re-armed");
            tracing_state_ = TRACING;
            try_idle_gate();  // a Zygote that is still injected needs no gate
        }
        update_status();
        return;
    }
    const bool was_detached = is_intentionally_detached();
    if (tracing_state_ == STOPPING) {
        tracing_state_ = TRACING;
        monitor_stop_reason_.clear();
    } else if (tracing_state_ == STOPPED) {
        ptrace(PTRACE_SEIZE, 1, 0, PTRACE_O_TRACEFORK);
        LOGI("start tracing init");
        tracing_state_ = TRACING;
        monitor_stop_reason_.clear();
    }
    if (was_detached) {
        zygote_watch_.Clear();
        write_monitor_mode();
    }
    update_status();
}

void AppMonitor::request_stop(std::string reason) {
    if (agent_mode_) {
        if (tracing_state_ == TRACING) {
            LOGI("stop requested: init bridge events are passed through");
            detach_timer_.Disarm();
            zygote_watch_.Clear();
            tracing_state_ = STOPPING;
            monitor_stop_reason_ = std::move(reason);
            ptrace_handler_.InterruptAll();  // candidates and stubs are let go at their next stop
            tracing_state_ = STOPPED;
            update_status();
        }
        return;
    }
    if (gate_mode_) {
        if (tracing_state_ == TRACING) {
            LOGI("stop requested: exec gate disarmed");
            zygote_watch_.Clear();
            gate_idle_ = false;
            detach_timer_.Disarm();
            gate_handler_.command("disarm");
            tracing_state_ = STOPPED;
            monitor_stop_reason_ = std::move(reason);
            update_status();
        }
        return;
    }
    detach_timer_.Disarm();
    if (reason != kDetachedAfterBootReason) zygote_watch_.Clear();
    if (tracing_state_ == TRACING) {
        LOGI("stop tracing requested");
        tracing_state_ = STOPPING;
        monitor_stop_reason_ = std::move(reason);
        ptrace_handler_.InterruptAll();
        update_status();
    }
}

void AppMonitor::request_exit() {
    LOGI("prepare for exit ...");
    detach_timer_.Disarm();
    zygote_watch_.Clear();
    std::string sock_path = zygiskd::GetTmpPath() + "/" + AppMonitor::SOCKET_NAME;
    unlink(sock_path.c_str());
    tracing_state_ = EXITING;
    monitor_stop_reason_ = "user requested";
    update_status();
    event_loop_.Stop();
}

RearmResult AppMonitor::request_rearm() {
    LOGI("rearm requested");
    refresh_zn_targets(true);

    // A rearm asks for injection, so lift a stop the monitor put itself into after a
    // crash loop or a daemon that died with the previous root session. A release of init
    // after boot (detach_init_after_boot) stays: the watched Zygote covers its restart.
    if (tracing_state_ != TRACING && !is_intentionally_detached()) {
        request_start();
    }

    auto result = zygote_.rearm();
    if (result == RearmResult::Failed) {
        request_stop("rearm failed");
        return result;
    }

    // A late start on a booted system (hot install, late-load): system_server is already up.
    // During boot service.sh rearms before system_server exists, so nothing is released then.
    if (result == RearmResult::AlreadyHooked && tracing_state_ == TRACING && !gate_mode_) {
        bool server = false;
        zygote_.running_zygotes(&server);
        if (server) {
            system_server_started_ = true;
            try_auto_detach_init();
        }
    } else if (result == RearmResult::AlreadyHooked && gate_mode_) {
        try_idle_gate();  // hot install with the exec gate: the running Zygote is already injected
    }

    update_status();
    return result;
}

// The kernel switched the gate off for this boot (too many gated execs in a minute). Fall
// back to tracing init so later Zygote restarts are still seen; the monitor's own crash-loop
// breaker keeps governing injection from here.
void AppMonitor::on_gate_safemode() {
    LOGW("exec gate safe mode; tracing init");
    gate_handler_.close_gate();
    gate_mode_ = false;
    if (gate_idle_) zygote_watch_.Clear();
    gate_idle_ = false;
    write_monitor_mode("ptrace_init_after_gate_safemode");
    if (tracing_state_ == TRACING) {
        if (ptrace(PTRACE_SEIZE, 1, 0, PTRACE_O_TRACEFORK) == -1) {
            PLOGE("seize init after gate safe mode");
            tracing_state_ = STOPPED;
            monitor_stop_reason_ = "exec gate safe mode";
        }
    }
    update_status();
}

// monitor_mode: how Zygote is caught this boot ("exec_gate", "ptrace_init",
// "ptrace_init_detached" or "ptrace_init_after_gate_safemode"), for the Action button, the
// report and other readers (status contract in README.md; module/test/diagnostics checks it).
void AppMonitor::write_monitor_mode(const char *mode) {
    if (mode == nullptr) mode = gate_mode_ ? "exec_gate" : agent_mode_ ? "init_agent" : "ptrace_init";
    std::string path = zygiskd::GetTmpPath() + "/monitor_mode";
    std::string tmp = path + ".tmp";
    // Not fopen: that creates 0666, and init leaves umask 0.
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    dprintf(fd, "%s\n", mode);
    close(fd);
    rename(tmp.c_str(), path.c_str());
}

// --- ExecGateHandler Method Implementations ---

AppMonitor::ExecGateHandler::~ExecGateHandler() { close_gate(); }

void AppMonitor::ExecGateHandler::close_gate() {
    if (fd_ >= 0) {
        close(fd_);  // the kernel disarms and releases anything still held
        fd_ = -1;
    }
}

bool AppMonitor::ExecGateHandler::command(const char *cmd) {
    if (fd_ < 0) return false;
    size_t len = strlen(cmd);
    ssize_t n;
    do {
        n = write(fd_, cmd, len);
    } while (n == -1 && errno == EINTR);
    if (n != static_cast<ssize_t>(len)) {
        PLOGE("exec gate: %s", cmd);
        return false;
    }
    return true;
}

void AppMonitor::ExecGateHandler::release(int pid) {
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "release %d", pid);
    command(cmd);  // ESRCH: already let go by the 3 s timeout; nothing else to do
}

bool AppMonitor::ExecGateHandler::Init() {
    std::string config = zygiskd::GetTmpPath() + "/config.prop";
    bool off = false;
    if (auto fp = xopen_file(config.c_str(), "re")) {
        file_readline(true, fp.get(), [&](std::string_view line) {
            if (line == "exec_gate=off" || line == "exec_gate=0") off = true;
            return !off;
        });
    }
    if (off) {
        LOGI("exec gate off in config.prop");
        return false;
    }
    for (int attempt = 0; attempt < 20; ++attempt) {
        fd_ = ::open("/dev/krilikd_exec_gate", O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd_ >= 0 || errno != EBUSY) break;
        usleep(25 * 1000);  // a previous monitor's descriptor is still being closed
    }
    if (fd_ < 0) {
        if (errno != ENOENT) {
            PLOGE("open exec gate");
            monitor_.gate_fallback_ = "open";
        } else if (krilikd_caps::load().execgate) {
            // The kernel says it was built with the gate, yet there is no node: say so.
            LOGW("exec gate: kernel caps list EXECGATE, /dev/krilikd_exec_gate is missing");
            monitor_.gate_fallback_ = "no_node";
        }
        return false;
    }
    // Protocol 1 (KRILIKD-kernel docs/krilikd-exec-gate.md): 0 = the gate speaks it, EINVAL = a
    // gate from before the "version" command (protocol 1 by definition). Anything else
    // (EPROTONOSUPPORT, an unknown error) means another protocol: trace init, say why.
    ssize_t n = write(fd_, gate_proto::kHello, sizeof(gate_proto::kHello) - 1);
    const char *fallback = gate_proto::accepts(n, errno) ? nullptr : "protocol";
    std::string watch = "watch " + monitor_.get_abi_manager().program_path_;
    bool ok = !fallback && command(watch.c_str());
#if defined(__LP64__)
    ok = ok && command("watch /system_ext/bin/hyos_spawner") && command("watch /system/bin/hyos_spawner");
#endif
    if (ok && monitor_.zn_services_active()) {
        // Best effort: a path the gate refuses is still caught when init is traced.
        for (const auto &p : zn_targets::watch_paths(monitor_.zn_targets_)) {
            std::string cmd = "watch " + p;
            if (!command(cmd.c_str())) LOGW("exec gate: cannot watch native service %s", p.c_str());
        }
    }
    ok = ok && command("arm");
    if (!ok) {
        LOGW("exec gate unusable; tracing init");
        monitor_.gate_fallback_ = fallback ? fallback : "refused";
        close_gate();
        return false;
    }
    return true;
}

void AppMonitor::ExecGateHandler::HandleEvent(EventLoop &, uint32_t) {
    char line[128];
    for (;;) {
        ssize_t n = read(fd_, line, sizeof(line) - 1);
        if (n == -1 && errno == EINTR) continue;
        if (n <= 0) break;  // EAGAIN: drained
        line[n] = '\0';
        int pid = 0;
        unsigned index = 0;
        if (sscanf(line, "exec %d %u", &pid, &index) == 2 && pid > 0) {
            monitor_.ptrace_handler_.adoptGated(pid);
        } else if (strncmp(line, "safemode", 8) == 0) {
            monitor_.on_gate_safemode();
            return;  // the descriptor is closed now
        }
    }
}

// --- init_agent (resident init lifecycle bridge) ---

// <work>/init_targets: the native services the bridge reports besides Zygote, hyos_spawner and
// stub_zygote, which it always reports. Empty unless zn_services is on.
void AppMonitor::write_init_targets() {
    std::string text;
    if (zn_services_active()) {
        for (const auto &n : zn_targets_.names) text += "name=" + n + "\n";
        for (const auto &p : zn_targets_.paths) text += "path=" + p + "\n";
    }
    const std::string path = zygiskd::GetTmpPath() + init_bridge::kTargetsFileName;
    const std::string tmp = path + ".tmp";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        PLOGE("write %s", tmp.c_str());
        return;
    }
    bool ok = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    fchmod(fd, 0644);
    close(fd);
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        PLOGE("publish %s", path.c_str());
        unlink(tmp.c_str());
    }
}

bool AppMonitor::start_init_agent() {
    const std::string bridge = zygiskd::GetTmpPath() + "/lib" LP_SELECT("", "64") "/" +
                               init_bridge::kBridgeLibName;
    if (access(bridge.c_str(), R_OK) != 0) {
        LOGW("init_agent: %s missing, tracing init", bridge.c_str());
        return false;
    }
    write_init_targets();
    // The receiver first: a bridge configured before it exists only meets ECONNREFUSED and
    // lets every exec pass, so nothing is held while it is not listening.
    if (!bridge_handler_.Init()) return false;
    const char *tracer = zygote_.prepare_aux_injection();
    if (tracer == nullptr) {
        LOGW("init_agent: no tracer/daemon, tracing init");
        bridge_handler_.Close();
        return false;
    }
    pid_t child = fork();
    if (child == 0) {
        execl(tracer, basename(tracer), "trace", "1", "--init-agent", nullptr);
        _exit(127);
    }
    if (child < 0) {
        PLOGE("fork init bridge injector");
        bridge_handler_.Close();
        return false;
    }
    // Bounded wait (SIGCHLD is not blocked yet, so a plain waitpid works). After the 4 s
    // bootstrap deadline (upstream #91) the injector gets one SIGTERM, never SIGKILL: before it
    // changed init it detaches cleanly and fails, so init is traced as before; already in a remote
    // call, it finishes and restores init first. Either way it is then waited for to the end.
    int status = 0;
    pid_t r = 0;
    for (int i = 0; i < 80 && (r = waitpid(child, &status, WNOHANG)) == 0; ++i) usleep(50 * 1000);
    if (r == 0) {
        LOGW("init_agent: injector busy for 4 s, asking it to abort");
        kill(child, SIGTERM);
        while ((r = waitpid(child, &status, 0)) == -1 && errno == EINTR) {}
    }
    const bool ok = r == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                    has_library_mapped(1, init_bridge::kBridgeLibName);
    if (!ok) {
        LOGW("init_agent: bridge not installed (%s), tracing init",
             r == child ? parse_status(status).c_str() : "lost");
        // A bridge left in init without a receiver passes every exec straight through.
        bridge_handler_.Close();
        return false;
    }
    LOGI("init_agent: lifecycle bridge installed in init");
    return true;
}

bool AppMonitor::InitBridgeHandler::Init() {
    char name[32];
    init_bridge::format_abstract_socket_name(zygiskd::GetTmpPath(), name);
    // Labelled as init, so init and its children (u:r:init:s0) may send to it.
    const bool selinux = access("/sys/fs/selinux/enforce", F_OK) == 0;
    auto set_sockcreate = [](const char *v, size_t n) {
        int fd = open("/proc/thread-self/attr/sockcreate", O_WRONLY | O_CLOEXEC);
        if (fd < 0) return false;
        bool ok = write(fd, v, n) == static_cast<ssize_t>(n);
        close(fd);
        return ok;
    };
    bool labelled = selinux && set_sockcreate("u:r:init:s0", 11);
    fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int e = errno;
    if (labelled) set_sockcreate("\n", 1);
    if (fd_ < 0) {
        errno = e;
        PLOGE("init bridge socket");
        return false;
    }
    int one = 1;
    setsockopt(fd_, SOL_SOCKET, SO_PASSCRED, &one, sizeof(one));
    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, name, init_bridge::kAbstractSocketNameLen);
    if (bind(fd_, reinterpret_cast<sockaddr *>(&addr),
             static_cast<socklen_t>(sizeof(sa_family_t) + init_bridge::kAbstractSocketNameLen)) != 0) {
        PLOGE("bind init bridge socket");
        Close();
        return false;
    }
    return true;
}

void AppMonitor::InitBridgeHandler::Close() {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
}

void AppMonitor::InitBridgeHandler::HandleEvent(EventLoop &, uint32_t) {
    for (;;) {
        init_bridge::Event ev {};
        struct sockaddr_un peer {};
        struct iovec iov {.iov_base = &ev, .iov_len = sizeof(ev)};
        union {
            char buf[CMSG_SPACE(sizeof(struct ucred))];
            struct cmsghdr align;
        } ctrl {};
        struct msghdr msg {};
        msg.msg_name = &peer;
        msg.msg_namelen = sizeof(peer);
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = ctrl.buf;
        msg.msg_controllen = sizeof(ctrl.buf);
        ssize_t n = recvmsg(fd_, &msg, MSG_DONTWAIT | MSG_TRUNC);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;  // EAGAIN: drained
        }
        auto ack = [&] {
            if (msg.msg_namelen > sizeof(sa_family_t)) {
                const uint8_t proceed = init_bridge::Proceed;
                sendto(fd_, &proceed, 1, MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&peer),
                       msg.msg_namelen);
            }
        };
        struct ucred *cred = nullptr;
        for (auto *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS) {
                cred = reinterpret_cast<struct ucred *>(CMSG_DATA(c));
            }
        }
        if (n != static_cast<ssize_t>(sizeof(ev)) || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
            cred == nullptr || ev.magic != init_bridge::kMagic || ev.version != init_bridge::kVersion) {
            LOGW("init bridge: ignored a malformed datagram (%zd bytes)", n);
            ack();
            continue;
        }
        if (ev.kind != init_bridge::BeforeExec) {
            ack();  // ChildReaped from an older resident bridge: Zygote exits come from a pidfd
            continue;
        }
        ev.path[sizeof(ev.path) - 1] = '\0';
        // Only a direct child of init counts; the kernel vouches for the pid, not the payload.
        const pid_t pid = cred->pid;
        if (pid > 1 && get_ppid(pid) == 1 && monitor_.tracing_state_ == TRACING) {
            if (monitor_.ptrace_handler_.adoptBeforeExec(pid)) {
                LOGV("init bridge: adopted %d before exec of %s", pid, ev.path);
            }
        } else {
            LOGV("init bridge: let %d (%s) go", pid, ev.path);
        }
        ack();
    }
}

void AppMonitor::notify_init_detached() {
    tracing_state_ = STOPPED;
    LOGI("stop tracing init");
    if (is_intentionally_detached()) {
        init_detaches_++;
        write_monitor_mode("ptrace_init_detached");
    }
    update_status();
}

// --- SocketHandler Method Implementations ---

int AppMonitor::SocketHandler::GetFd() { return sock_fd_; }
AppMonitor::SocketHandler::~SocketHandler() {
    if (sock_fd_ >= 0) close(sock_fd_);
}

bool AppMonitor::SocketHandler::Init() {
    sock_fd_ = socket(PF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (sock_fd_ == -1) {
        PLOGE("socket create");
        return false;
    }
    struct sockaddr_un addr{
        .sun_family = AF_UNIX,
        .sun_path = {0},
    };
    int path_len = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s",
                            zygiskd::GetTmpPath().c_str(), AppMonitor::SOCKET_NAME);
    if (path_len < 0 || static_cast<size_t>(path_len) >= sizeof(addr.sun_path)) {
        LOGE("control socket path too long");
        return false;
    }
    socklen_t socklen = sizeof(sa_family_t) + strlen(addr.sun_path);
    // A filesystem socket outlives the process that bound it, and the work directory
    // outlives a root session, so the name can still be held by a monitor that is gone.
    // Only one monitor may own it, and a live owner is kept out by the caller, which
    // starts a monitor only when none answers, so an unbound name here is ours to claim.
    if (unlink(addr.sun_path) == -1 && errno != ENOENT) {
        PLOGE("unlink stale control socket %s", addr.sun_path);
    }
    if (bind(sock_fd_, (struct sockaddr *) &addr, socklen) == -1) {
        PLOGE("bind socket");
        return false;
    }
    if (chmod(addr.sun_path, 0600) == -1) {
        PLOGE("chmod control socket %s", addr.sun_path);
    }
    return true;
}

void AppMonitor::SocketHandler::HandleEvent([[maybe_unused]] EventLoop &loop, uint32_t) {
    constexpr int kMaxPayloadLen = 65536;
    for (;;) {
        buf_.resize(sizeof(MsgHead));
        MsgHead &msg_header = *reinterpret_cast<MsgHead *>(buf_.data());
        ssize_t nread = recv(sock_fd_, &msg_header, sizeof(MsgHead), MSG_PEEK | MSG_TRUNC);
        if (nread == -1) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            PLOGE("SocketHandler: recv(peek)");
            break;
        }
        size_t real_size = 0;
        // Only these two carry a payload; every other command is the bare enum value.
        if (msg_header.cmd == Command::DAEMON_SET_INFO ||
            msg_header.cmd == Command::DAEMON_SET_ERROR_INFO) {
            if (static_cast<size_t>(nread) < sizeof(MsgHead) ||
                msg_header.length < 0 || msg_header.length > kMaxPayloadLen) {
                LOGE("SocketHandler: invalid header for cmd %d, size %zd, length %d",
                     msg_header.cmd, nread, msg_header.length);
                recv(sock_fd_, buf_.data(), buf_.size(), 0);
                continue;
            }
            real_size = sizeof(MsgHead) + static_cast<size_t>(msg_header.length);
        } else {
            if (static_cast<size_t>(nread) != sizeof(Command)) {
                LOGE("SocketHandler: received invalid size for cmd %d, size %zd", msg_header.cmd,
                     nread);
                recv(sock_fd_, buf_.data(), buf_.size(), 0);
                continue;
            }
            real_size = sizeof(Command);
        }
        buf_.resize(real_size);
        MsgHead &full_msg = *reinterpret_cast<MsgHead *>(buf_.data());
        struct sockaddr_un peer{};
        socklen_t peer_len = sizeof(peer);
        nread = recvfrom(sock_fd_, &full_msg, real_size, 0,
                         reinterpret_cast<struct sockaddr *>(&peer), &peer_len);
        if (nread == -1) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            PLOGE("recvfrom(read)");
            break;
        }
        if (static_cast<size_t>(nread) != real_size) {
            LOGE("SocketHandler: expected %zu bytes, but received %zd", real_size, nread);
            continue;
        }

        switch (full_msg.cmd) {
        case START:
            monitor_.request_start();
            break;
        case STOP:
            monitor_.request_stop("user requested");
            break;
        case DETACH:
            // On request (WebUI switch turned on): the same checks as the automatic release.
            if (monitor_.gate_mode_) LOGI("detach: exec gate, no init trace");
            else monitor_.try_auto_detach_init();
            break;
        case EXIT:
            monitor_.request_exit();
            break;
        case REARM: {
            auto res = monitor_.request_rearm();
            if (peer_len > sizeof(sa_family_t)) {
                auto reply = static_cast<uint8_t>(res);
                if (sendto(sock_fd_, &reply, sizeof(reply), MSG_DONTWAIT,
                           reinterpret_cast<const struct sockaddr *>(&peer), peer_len) == -1) {
                    LOGW("SocketHandler: sendto rearm reply failed: %s (%d)", strerror(errno),
                         errno);
                }
            }
            break;
        }
        case ZYGOTE_INJECTED:
            monitor_.get_abi_manager().notify_injected();
            monitor_.mark_milestone(monitor_.zygote_injected_ms_);
            monitor_.update_status();
            monitor_.try_auto_detach_init();
            break;
        case DAEMON_SET_INFO: {
            size_t info_len = static_cast<size_t>(full_msg.length);
            while (info_len > 0 && full_msg.data[info_len - 1] == '\0') info_len--;
            monitor_.get_abi_manager().set_daemon_info({full_msg.data, info_len});
            monitor_.update_status();
            break;
        }
        case DAEMON_SET_ERROR_INFO: {
            size_t error_len = static_cast<size_t>(full_msg.length);
            while (error_len > 0 && full_msg.data[error_len - 1] == '\0') error_len--;
            monitor_.get_abi_manager().set_daemon_crashed({full_msg.data, error_len});
            monitor_.update_status();
            break;
        }
        case SYSTEM_SERVER_STARTED:
            monitor_.get_abi_manager().notify_system_server_started();
            monitor_.mark_system_server_started();
            monitor_.mark_milestone(monitor_.system_server_ms_);
            monitor_.update_status();
            LOGV("system server started, crash-loop counter cleared");
            monitor_.try_auto_detach_init();
            break;
        }
    }
}

// --- SigChldHandler Method Implementations ---

int AppMonitor::SigChldHandler::GetFd() { return signal_fd_; }

void AppMonitor::SigChldHandler::InterruptAll() {
    if (trace_init_) ptrace(PTRACE_INTERRUPT, 1, 0, 0);
    for (pid_t pid : stub_processes_) ptrace(PTRACE_INTERRUPT, pid, 0, 0);
    for (pid_t pid : process_) ptrace(PTRACE_INTERRUPT, pid, 0, 0);
}
AppMonitor::SigChldHandler::~SigChldHandler() {
    if (signal_fd_ >= 0) close(signal_fd_);
}

bool AppMonitor::SigChldHandler::adoptBeforeExec(int pid) {
    if (process_.count(pid) || stub_processes_.count(pid)) return true;
    // No stop now: the child runs on to execve() and reports PTRACE_EVENT_EXEC, which
    // handleTracedProcess() routes to the same identification as the init-tracing path.
    if (ptrace(PTRACE_SEIZE, pid, 0, PTRACE_O_TRACEEXEC) != 0) {
        PLOGE("seize init child %d", pid);
        return false;
    }
    process_.insert(pid);
    return true;
}

void AppMonitor::SigChldHandler::adoptGated(int pid) {
    // Seize while the kernel holds the task, ask for a stop, then let the gate go: the
    // task reports PTRACE_EVENT_STOP before its first user-space instruction, the same
    // point the init-tracing path reaches at PTRACE_EVENT_EXEC.
    bool seized = ptrace(PTRACE_SEIZE, pid, 0, 0) == 0;
    if (!seized) PLOGE("seize gated process %d", pid);
    if (seized && ptrace(PTRACE_INTERRUPT, pid, 0, 0) == -1) PLOGE("interrupt gated process %d", pid);
    monitor_.gate_handler_.release(pid);
    if (!seized) return;

    int status = 0;
    for (;;) {
        while (waitpid(pid, &status, __WALL) == -1 && errno == EINTR) {}
        if (stopped_with(status, SIGTRAP, PTRACE_EVENT_STOP) || !WIFSTOPPED(status)) break;
        // A signal that raced the stop: forward it and keep waiting for the stop.
        int sig = WPTEVENT(status) == 0 ? WSTOPSIG(status) : 0;
        if (sig == SIGSTOP || sig == SIGTRAP) sig = 0;
        ptrace(PTRACE_CONT, pid, 0, sig);
    }
    if (!WIFSTOPPED(status)) {
        LOGW("gated process %d went away before the hand-off (%s)", pid, parse_status(status).c_str());
        return;
    }
    if (!handleExecEvent(pid, status) && WIFSTOPPED(status)) {
        LOGV("gated process %d is not a target, detaching", pid);
        ptrace(PTRACE_DETACH, pid, 0, 0);
    }
}

bool AppMonitor::SigChldHandler::Init(bool trace_init) {
    trace_init_ = trace_init;
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &mask, nullptr) == -1) {
        PLOGE("set sigprocmask");
        return false;
    }
    signal_fd_ = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (signal_fd_ == -1) {
        PLOGE("create signalfd");
        return false;
    }
    if (!trace_init) {
        return true;  // the exec gate stands in for tracing init
    }
    // Only one process may trace init, so this is also what settles a race between two
    // monitors starting at once: the one that loses cannot do its job and says so.
    // Retry briefly on EPERM in case the previous monitor just unlinked its socket on the
    // way out and the kernel is still finishing exit_ptrace() in do_exit().
    bool seized = false;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (ptrace(PTRACE_SEIZE, 1, 0, PTRACE_O_TRACEFORK) == 0) {
            seized = true;
            break;
        }
        if (errno != EPERM) {
            break;
        }
        usleep(25 * 1000);
    }
    if (!seized) {
        PLOGE("seize init");
        return false;
    }
    return true;
}

/**
 * @brief The central dispatcher for process state changes and signal handling.
 *
 * This method is the primary entry point for the monitoring logic.
 * It is invoked by the `EventLoop` when the underlying `signalfd` becomes readable,
 * indicating that the kernel has delivered one or more `SIGCHLD` signals.
 *
 * Its responsibility is to consume the signal notification, reap all pending process
 * events using `waitpid`, and dispatch them according to the new hierarchical architecture.
 *
 * @section Architecture: Hierarchical Monitoring
 *
 * To support complex boot chains (e.g., `init -> stub -> zygote`), this handler implements
 * a recursive monitoring strategy rather than a flat list. It categorizes processes into
 * four distinct roles and processes them in strict priority order:
 *
 * 1.  Process Factories (Init & Stubs)
 *     - Criteria: PID is `1` (init) OR present in `stub_processes_`.
 *     - Role: These are parent nodes in the process tree.
 *     - Action: Delegated to `handleParentEvent()`. We monitor these processes
 *       primarily for `PTRACE_EVENT_FORK` to discover new children (potential Zygotes)
 *       or, in the case of stubs, for their termination.
 *
 * 2.  Helper Daemons
 *     - Criteria: PID matches a known `zygiskd` instance.
 *     - Role: Self-monitoring mechanism.
 *     - Action: Checks if the daemon has crashed or exited unexpectedly and
 *       updates the global status accordingly.
 *
 * 3.  Transitioning Candidates
 *     - Criteria: PID is present in the `process_` set.
 *     - Role: These are newly forked children whose identity is not yet established.
 *       They are being traced while waiting for an `execve` syscall.
 *     - Action: Delegated to `handleTracedProcess()`. This determines if the
 *       process has become a Zygote (triggering injection), an intermediate Stub
 *       (triggering promotion to a Process Factory), or an irrelevant process
 *       (triggering detachment).
 *
 * 4.  New Discoveries
 *     - Criteria: PID is unknown.
 *     - Role: Unexpected or previously unobserved children of a monitored parent.
 *     - Action: Delegated to `handleNewProcess()`. The monitor attaches via
 *       `ptrace` with `PTRACE_O_TRACEEXEC` and adds the PID to the candidate set
 *       (`process_`) to await its biological identity.
 */
void AppMonitor::SigChldHandler::HandleEvent(EventLoop &, uint32_t) {
    for (;;) {
        struct signalfd_siginfo fdsi;
        ssize_t s = read(signal_fd_, &fdsi, sizeof(fdsi));
        if (s == -1) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            PLOGE("read signalfd");
            break;
        }
        if (s != sizeof(fdsi) || fdsi.ssi_signo != SIGCHLD) {
            continue;
        }

        int pid;
        while ((pid = waitpid(-1, &status_, __WALL | WNOHANG)) > 0) {
            handleChildEvent(pid, status_);
        }
        if (pid == -1 && errno != ECHILD && monitor_.get_tracing_state() != STOPPED) {
            PLOGE("waitpid");
        }
    }
}

/**
 * @brief The primary dispatcher for child process state changes.
 *
 * This function routes signals caught by waitpid() to the appropriate specialized
 * handler based on the process's current role in our monitoring hierarchy.
 */
void AppMonitor::SigChldHandler::handleChildEvent(int pid, int &status) {
    // Role 1: Process Factories (Init and Stub Zygotes)
    // These processes are monitored for PTRACE_EVENT_FORK to discover new children.
    if (pid == 1 || stub_processes_.count(pid)) {
        handleParentEvent(pid, status);
        return;
    }

    // Role 2: Helper Daemons
    // Check if this is one of our own zygiskd daemon instances exiting.
    if (monitor_.get_abi_manager().handle_daemon_exit_if_match(pid, status)) {
        return;
    }

    // Role 3 & 4: Transitioning Candidates and New Discoveries
    // If the process is known to be in the pre-exec stage, evaluate its state.
    // Otherwise, treat it as a newly discovered process.
    if (process_.count(pid)) {
        handleTracedProcess(pid, status);
    } else {
        handleNewProcess(pid, status);
    }
}

/**
 * @brief Handles events for parent processes (Init and Stub Zygotes).
 *
 * This handler manages the discovery of new processes via fork() and acts as a
 * shield to protect fragile parent processes (like stub_zygote) from kernel
 * signals generated by our ptrace manipulation of their children.
 */
void AppMonitor::SigChldHandler::handleParentEvent(int pid, int &status) {
    // Case 1: The parent successfully forked a new child.
    if (stopped_with(status, SIGTRAP, PTRACE_EVENT_FORK)) {
        long child_pid;
        if (ptrace(PTRACE_GETEVENTMSG, pid, 0, &child_pid) != -1) {
            LOGV("parent %d forked %ld", pid, child_pid);
        } else {
            PLOGE("geteventmsg on parent %d", pid);
        }
    }
    // Case 2: Init or a stub parent has paused in response to our PTRACE_INTERRUPT stop request.
    else if (stopped_with(status, SIGTRAP, PTRACE_EVENT_STOP) &&
             monitor_.get_tracing_state() != TRACING) {
        if (pid == 1) {
            LOGI("init process safely paused, detaching");
            if (ptrace(PTRACE_DETACH, 1, 0, 0) == -1) PLOGE("detach init failed");
            monitor_.notify_init_detached();
            // Tracing init is over: return the heap the boot's bookkeeping used.
            release_free_memory();
        } else {
            LOGI("detaching stub process %d on monitor stop", pid);
            if (ptrace(PTRACE_DETACH, pid, 0, 0) == -1) PLOGE("detach stub %d failed", pid);
            stub_processes_.erase(pid);
        }
        return;
    }
    // Case 3: An intermediate stub process died naturally or crashed.
    else if (pid != 1 && (WIFEXITED(status) || WIFSIGNALED(status))) {
        LOGI("stub process %d exited (status: %d)", pid, status);
        stub_processes_.erase(pid);
        return;
    }

    // Case 4: The parent was stopped by a standard POSIX signal.
    // We must act as a proxy: deciding whether to suppress the signal or inject it back.
    if (WIFSTOPPED(status)) {
        int forward_sig = 0;
        // WPTEVENT == 0 guarantees this is a standard signal, not a ptrace internal event.
        if (WPTEVENT(status) == 0) {
            int sig = WSTOPSIG(status);

            // Suppress job-control signals.
            // Injecting these back would physically freeze the parent process,
            // causing the entire boot chain to hang.
            if (sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU) {
                LOGW("suppressing stop signal %s (%d) sent to parent %d", sigabbrev_np(sig), sig,
                     pid);
            }
            // Protect stub_zygote from SIGCHLD.
            // When we freeze/resume its child for injection, the kernel sends SIGCHLD to the stub.
            // By remaining attached and dropping the signal here, the stub remains safely ignorant.
            else if (pid != 1 && sig == SIGCHLD) {
                LOGV("shielding stub process %d from SIGCHLD to prevent native crash", pid);
            }
            // Pass all other signals (like SIGTERM, SIGUSR1) back to the process unaltered.
            else {
                LOGW("passing signal %s (%d) through to parent %d", sigabbrev_np(sig), sig, pid);
                forward_sig = sig;
            }
        }

        // Stopping: let go of the parent at this stop, its pending signal delivered.
        if (monitor_.get_tracing_state() != TRACING) {
            if (pid == 1) {
                LOGI("detaching init on stop");
                if (ptrace(PTRACE_DETACH, 1, 0, forward_sig) == -1) PLOGE("detach init failed");
                monitor_.notify_init_detached();
            } else {
                LOGI("detaching stub process %d on stop", pid);
                if (ptrace(PTRACE_DETACH, pid, 0, forward_sig) == -1) PLOGE("detach stub %d failed", pid);
                stub_processes_.erase(pid);
            }
            return;
        }

        // Resume the process for suppressed signals or any other benign ptrace stops.
        ptrace(PTRACE_CONT, pid, 0, forward_sig);
    }
}

/**
 * @brief Registers and prepares a newly discovered process for execve tracking.
 */
void AppMonitor::SigChldHandler::handleNewProcess(int pid, int status) {
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
        LOGV("ignoring already-exited unknown process %d (%s)", pid, parse_status(status).c_str());
        return;
    }

    // Forward any non-stop signal that arrived right after fork.
    int resume_sig = 0;
    if (WIFSTOPPED(status) && WPTEVENT(status) == 0) {
        int sig = WSTOPSIG(status);
        if (sig != SIGSTOP && sig != SIGTRAP) {
            resume_sig = sig;
        }
    }

    // Stopping: a child init forked in the meantime is let go at once.
    if (monitor_.get_tracing_state() != TRACING) {
        if (WIFSTOPPED(status)) ptrace(PTRACE_DETACH, pid, 0, resume_sig);
        return;
    }

    LOGV("new process %d discovered and attached", pid);
    process_.emplace(pid);

    // Instruct the kernel to stop this process and notify us when it calls execve().
    if (ptrace(PTRACE_SETOPTIONS, pid, 0, PTRACE_O_TRACEEXEC) == -1) {
        PLOGE("set PTRACE_O_TRACEEXEC on new process %d", pid);
    }
    ptrace(PTRACE_CONT, pid, 0, resume_sig);
}

/**
 * @brief Evaluates the state of processes waiting to execute a program.
 *
 * This handler manages the critical race condition window between a process
 * being forked and it calling execve().
 */
void AppMonitor::SigChldHandler::handleTracedProcess(int pid, int &status) {
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
        process_.erase(pid);
        return;
    }
    // Stopping: a candidate still before execve() is let go at its next stop.
    if (monitor_.get_tracing_state() != TRACING) {
        process_.erase(pid);
        if (WIFSTOPPED(status)) {
            int resume_sig = 0;
            if (WPTEVENT(status) == 0) {
                int sig = WSTOPSIG(status);
                if (sig != SIGSTOP && sig != SIGTRAP) resume_sig = sig;
            }
            ptrace(PTRACE_DETACH, pid, 0, resume_sig);
        }
        return;
    }

    bool keep_attached = false;

    // The process has called execve(). We must now identify it.
    if (stopped_with(status, SIGTRAP, PTRACE_EVENT_EXEC)) {
        keep_attached = handleExecEvent(pid, status);
    }
    // The kernel auto-attaches the forked child and pauses it with PTRACE_EVENT_STOP.
    else if (stopped_with(status, SIGTRAP, PTRACE_EVENT_STOP)) {
        LOGV("process %d acknowledged auto-attach trap, configuring execve tracking", pid);

        // Safely apply the execve trap now that the process is guaranteed stopped and reaped.
        if (ptrace(PTRACE_SETOPTIONS, pid, 0, PTRACE_O_TRACEEXEC) == -1) {
            PLOGE("set PTRACE_O_TRACEEXEC on process %d", pid);
        }

        ptrace(PTRACE_CONT, pid, 0, 0);
        keep_attached = true;
    }
    // A regular signal arrived before execve() completed: forward it and keep waiting for execve().
    else if (WIFSTOPPED(status) && WPTEVENT(status) == 0) {
        int sig = WSTOPSIG(status);
        int forward_sig = (sig == SIGSTOP || sig == SIGTRAP) ? 0 : sig;
        LOGV("forwarding pre-exec signal %s (%d) to traced process %d", sigabbrev_np(sig), sig, pid);
        ptrace(PTRACE_CONT, pid, 0, forward_sig);
        keep_attached = true;
    }
    // Unexpected state during the pre-exec phase.
    else {
        LOGW("traced process %d stopped with unexpected status: %s", pid,
             parse_status(status).c_str());
    }

    // Determine lifecycle routing based on the handlers above.
    if (keep_attached) {
        // If handleExecEvent promoted it to a stub or initiated injection,
        // it no longer belongs in the pre-exec candidate pool.
        if (stopped_with(status, SIGTRAP, PTRACE_EVENT_EXEC)) {
            process_.erase(pid);
        }
        return;
    }

    // If the process is irrelevant (e.g., a random system daemon), clean up and detach.
    process_.erase(pid);
    if (WIFSTOPPED(status)) {
        LOGV("detaching irrelevant process %d", pid);
        ptrace(PTRACE_DETACH, pid, 0, 0);
    }
}

/**
 * @brief Identifies the biological identity of a process post-execve.
 *
 * @return true if the process was promoted (Stub) or handed off (Zygote).
 *         false if the process is irrelevant and should be detached.
 */
bool AppMonitor::SigChldHandler::handleExecEvent(int pid, int &status) {
    auto program = get_program(pid);
    LOGV("process %d executed program: %s", pid, program.c_str());

    bool handled = false;

    do {
        // --- Intermediate Stub Identification ---
        // If this program is a stub_zygote, we must promote it to a Process Factory.
        // It will remain attached forever so we can shield it from SIGCHLD.
        if (program.find("stub_zygote") != std::string::npos) {
            LOGI("detected stub zygote at %d, promoting to parent monitor", pid);
            stub_processes_.insert(pid);

            // Upgrade tracing options to catch when it forks the real zygote.
            ptrace(PTRACE_SETOPTIONS, pid, 0, PTRACE_O_TRACEFORK | PTRACE_O_TRACEEXEC);
            ptrace(PTRACE_CONT, pid, 0, 0);

            handled = true;
            break;
        }

        // --- Zygote Target Validation ---
        if (monitor_.get_tracing_state() != TRACING) {
            LOGW("ignoring potential target %d because tracing state is STOPPED", pid);
            break;
        }

        std::string clean_prog = program;
        if (clean_prog.ends_with(" (deleted)")) {
            clean_prog.resize(clean_prog.size() - 10);
        }

        bool is_zygote =
            (clean_prog == monitor_.get_abi_manager().program_path_) && is_zygote_cmdline(pid);
#if defined(__LP64__)
        bool is_hyos_spawner = (clean_prog == "/system_ext/bin/hyos_spawner" ||
                                clean_prog.ends_with("/hyos_spawner"));
#else
        bool is_hyos_spawner = false;
#endif

        bool is_zn_service = false;
        if (!is_zygote && !is_hyos_spawner && pid != 1) {
            monitor_.refresh_zn_targets();
            if (monitor_.zn_services_active() && zn_targets::matches(monitor_.zn_targets_, clean_prog)) {
                if (zn_targets::elf_class_matches_self(pid)) {
                    is_zn_service = true;
                } else {
                    LOGI("native service %d (%s) is of the other ABI, not injected", pid,
                         clean_prog.c_str());
                }
            }
        }

        if (!is_zygote && !is_hyos_spawner && !is_zn_service) {
#if defined(__LP64__)
            // A 32-bit Zygote next to this one (app_process32, or Tango's arm32 translator):
            // KriZygisk installs the primary ABI only, so its apps run without modules. It is
            // let go untouched; the status says so instead of reporting all green.
            if (!monitor_.zygote32_seen_ &&
                (clean_prog == "/system/bin/app_process32" ||
                 clean_prog == "/system_ext/bin/tango_translator") &&
                is_zygote_cmdline(pid)) {
                monitor_.zygote32_seen_ = true;
                monitor_.update_status();
            }
#endif
            break;  // Irrelevant program, exit block and return false.
        }

        const char *tracer;
        if (is_hyos_spawner || is_zn_service) {
            // Not check_and_prepare_injection(): that would count hyos_spawner execs
            // in the Zygote crash-loop counter and reset zygote_injected.
            tracer = monitor_.get_abi_manager().prepare_aux_injection();
            if (!tracer) {
                LOGE("daemon unavailable, skipping %s %d",
                     is_zn_service ? "native service" : "hyos_spawner", pid);
                break;
            }
        } else {
            tracer = monitor_.get_abi_manager().check_and_prepare_injection();
            if (tracer == nullptr) {
                LOGE("failed to prepare injector for zygote %d", pid);
                break;
            }
        }

        // --- Target Handover Sequence ---
        LOGI("intercepted %s %d, halting for injector hand-off",
             is_zn_service ? clean_prog.c_str() : is_hyos_spawner ? "hyos_spawner" : "zygote", pid);

        // Force the process into a standard SIGSTOP state.
        kill(pid, SIGSTOP);
        ptrace(PTRACE_CONT, pid, 0, 0);
        for (;;) {
            while (waitpid(pid, &status, __WALL) == -1 && errno == EINTR) {}
            if (stopped_with(status, SIGSTOP, 0)) {
                break;
            }
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                break;
            }
            if (WIFSTOPPED(status)) {
                int sig = (WPTEVENT(status) == 0) ? WSTOPSIG(status) : 0;
                if (sig == SIGSTOP || sig == SIGTRAP) sig = 0;
                LOGV("forwarding intermediate stop %s while halting target %d",
                     parse_status(status).c_str(), pid);
                ptrace(PTRACE_CONT, pid, 0, sig);
                continue;
            }
            break;
        }

        if (stopped_with(status, SIGSTOP, 0)) {
            LOGV("target %d halted, detaching monitor to allow injector seize", pid);

            // Detach, but leave the process frozen (SIGSTOP) for the injector daemon.
            if (ptrace(PTRACE_DETACH, pid, 0, SIGSTOP) == -1) {
                PLOGE("detach target %d", pid);
            }

            // Fork and execute the external injector daemon.
            auto p = fork_dont_care();
            if (p == 0) {
                if (is_zn_service) {
                    execl(tracer, basename(tracer), "trace", int_to_string(pid).c_str(),
                          "--zn-other", nullptr);
                } else if (is_hyos_spawner) {
                    execl(tracer, basename(tracer), "trace", int_to_string(pid).c_str(),
                          nullptr);
                } else {
                    execl(tracer, basename(tracer), "trace", int_to_string(pid).c_str(), "--spawn",
                          nullptr);
                }
                PLOGE("execute injector daemon");
                // The target is parked in SIGSTOP waiting for an injector that will not
                // arrive, so release it. Killing it feeds a zygote restart loop, which
                // RescueParty answers by rebooting into the "wipe data" prompt.
                kill(pid, SIGCONT);
                _exit(1);
            } else if (p == -1) {
                PLOGE("fork injector daemon");
                kill(pid, SIGCONT);
            }

            if (is_zn_service) {
                // not a boot milestone: the services come and go independently of Zygote
            } else if (is_hyos_spawner) {
                monitor_.mark_hyos_spawner_ready();
            } else {
                monitor_.reset_boot_milestones();
            }
            handled = true;
        } else {
            LOGE("target %d did not stop (%s), released", pid,
                 parse_status(status).c_str());
            ptrace(PTRACE_DETACH, pid, 0, SIGCONT);
        }

    } while (false);

    // Ensure state transitions (like zygote_injected flags) are flushed to disk.
    monitor_.update_status();
    // A zygote hand-off ends the busy part of boot (or of a zygote restart) for the monitor.
    if (handled) release_free_memory();
    monitor_.try_auto_detach_init();
    return handled;
}
