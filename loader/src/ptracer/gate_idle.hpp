#pragma once

#include <cstddef>

// When the monitor may disarm the KRILIKD exec gate, and when it arms it again.
//
// With the gate armed the kernel holds every exec of a watched program (app_process64,
// hyos_spawner) until the monitor releases it, and it counts towards a safe-mode limit.
// Once Zygote is injected nothing needs catching until that Zygote dies, so the gate is
// disarmed and a pidfd on the injected Zygote stands guard: when it exits the gate is armed
// again before init restarts it. Pure decisions, no system calls: tested on the host
// (loader/test/gate_idle_host).
namespace gate_idle {

struct State {
    bool gate_mode = false;        // the monitor uses the exec gate this boot
    bool tracing = false;          // tracing_state == TRACING (not stopped by the user or a crash loop)
    bool idle = false;             // already disarmed, watching the injected Zygote
    bool zygote_injected = false;
    bool hyos_spawner_present = false;
    bool hyos_spawner_ready = false;
    size_t zygotes = 0;            // running Zygotes of this ABI (started by init)
};

enum class Idle {
    NotApplicable,  // ptrace mode, stopped, already idle or Zygote not injected yet
    WaitHyos,       // HyperOS: hyos_spawner still has to be caught through the gate
    KeepArmed,      // not exactly one Zygote to watch: stay armed (the old behaviour)
    Disarm,         // watch that Zygote, then disarm
};

constexpr Idle decide(const State &s) {
    if (!s.gate_mode || !s.tracing || s.idle || !s.zygote_injected) return Idle::NotApplicable;
    if (s.hyos_spawner_present && !s.hyos_spawner_ready) return Idle::WaitHyos;
    if (s.zygotes != 1) return Idle::KeepArmed;
    return Idle::Disarm;
}

enum class OnZygoteExit {
    PtracePath,  // not gate mode: the detach_init_after_boot path decides
    Ignore,      // the gate was not idle (still armed, or never disarmed)
    Rearm,       // arm the gate again so the restarted Zygote is caught
    ClearOnly,   // idle but stopped meanwhile: forget the watch, arm on the next start
};

constexpr OnZygoteExit on_zygote_exit(bool gate_mode, bool idle, bool tracing) {
    if (!gate_mode) return OnZygoteExit::PtracePath;
    if (!idle) return OnZygoteExit::Ignore;
    return tracing ? OnZygoteExit::Rearm : OnZygoteExit::ClearOnly;
}

}  // namespace gate_idle
