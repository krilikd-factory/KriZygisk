// Host test for gate_idle (loader/src/ptracer/gate_idle.hpp): when the monitor disarms the
// KRILIKD exec gate after Zygote injection and when it arms it again; and gate_proto.hpp:
// which answers to the "version 1" handshake let the monitor use the gate.
#include <cstdio>
#include <cstdlib>

#include "gate_idle.hpp"
#include "gate_proto.hpp"
#include "zygote_name.hpp"

using gate_idle::Idle;
using gate_idle::OnZygoteExit;

static int failures;

static const char *name(Idle v) {
    switch (v) {
    case Idle::NotApplicable: return "not-applicable";
    case Idle::WaitHyos: return "wait-hyos";
    case Idle::KeepArmed: return "keep-armed";
    case Idle::Disarm: return "disarm";
    }
    return "?";
}

static const char *name(OnZygoteExit v) {
    switch (v) {
    case OnZygoteExit::PtracePath: return "ptrace-path";
    case OnZygoteExit::Ignore: return "ignore";
    case OnZygoteExit::Rearm: return "rearm";
    case OnZygoteExit::ClearOnly: return "clear-only";
    }
    return "?";
}

template <typename T>
static void expect(const char *what, T got, T want) {
    bool ok = got == want;
    std::printf("%s %-58s -> %s\n", ok ? "ok  " : "FAIL", what, name(got));
    if (!ok) std::printf("     wanted %s\n", name(want));
    failures += !ok;
}

static gate_idle::State injected() {
    gate_idle::State s;
    s.gate_mode = true;
    s.tracing = true;
    s.zygote_injected = true;
    s.zygotes = 1;
    return s;
}

int main() {
    // Boot with the gate: Zygote caught and injected -> the gate goes idle.
    expect("gate mode, injected, one zygote", gate_idle::decide(injected()), Idle::Disarm);

    gate_idle::State s = injected();
    s.zygote_injected = false;
    expect("not injected yet (hand-off in progress)", gate_idle::decide(s), Idle::NotApplicable);

    s = injected();
    s.gate_mode = false;
    expect("ptrace mode: detach_init_after_boot decides", gate_idle::decide(s), Idle::NotApplicable);

    s = injected();
    s.tracing = false;
    expect("stopped (user or crash loop): gate already disarmed", gate_idle::decide(s), Idle::NotApplicable);

    s = injected();
    s.idle = true;
    expect("already idle: nothing twice", gate_idle::decide(s), Idle::NotApplicable);

    s = injected();
    s.hyos_spawner_present = true;
    expect("HyperOS, hyos_spawner not caught yet", gate_idle::decide(s), Idle::WaitHyos);
    s.hyos_spawner_ready = true;
    expect("HyperOS, hyos_spawner caught", gate_idle::decide(s), Idle::Disarm);

    s = injected();
    s.zygotes = 0;
    expect("no zygote to watch: stay armed", gate_idle::decide(s), Idle::KeepArmed);
    s.zygotes = 2;
    expect("two zygotes of this ABI: stay armed", gate_idle::decide(s), Idle::KeepArmed);

    // Zygote exits.
    expect("idle gate, tracing: arm again", gate_idle::on_zygote_exit(true, true, true), OnZygoteExit::Rearm);
    expect("idle gate, stopped meanwhile: arm on next start",
           gate_idle::on_zygote_exit(true, true, false), OnZygoteExit::ClearOnly);
    expect("gate still armed: nothing to do", gate_idle::on_zygote_exit(true, false, true), OnZygoteExit::Ignore);
    expect("ptrace mode: init tracing path", gate_idle::on_zygote_exit(false, false, true), OnZygoteExit::PtracePath);
    expect("ptrace mode ignores a stale idle flag", gate_idle::on_zygote_exit(false, true, true),
           OnZygoteExit::PtracePath);

    // A whole cycle: boot, inject, idle, Zygote dies, armed again, the new Zygote is injected.
    s = injected();
    bool armed = true;
    if (gate_idle::decide(s) == Idle::Disarm) { armed = false; s.idle = true; }
    if (gate_idle::on_zygote_exit(s.gate_mode, s.idle, s.tracing) == OnZygoteExit::Rearm) {
        armed = true; s.idle = false; s.zygote_injected = false;
    }
    bool rearmed_while_bare = armed && gate_idle::decide(s) == Idle::NotApplicable;
    s.zygote_injected = true;
    bool idle_again = gate_idle::decide(s) == Idle::Disarm;
    std::printf("%s full cycle: idle, armed on exit, idle again after the next injection\n",
                rearmed_while_bare && idle_again ? "ok  " : "FAIL");
    failures += !(rearmed_while_bare && idle_again);

    // Version handshake (gate_proto.hpp): new client against each kind of gate.
    struct Case { const char *what; ssize_t written; int err; bool use; } cases[] = {
        {"gate speaks protocol 1 (KRILIKD-kernel 294d46b+)", 9, 0, true},
        {"gate from before 'version' (EINVAL): protocol 1", -1, EINVAL, true},
        {"gate with another protocol (EPROTONOSUPPORT)", -1, EPROTONOSUPPORT, false},
        {"undocumented error (EIO): do not guess", -1, EIO, false},
        {"undocumented error (EPERM): do not guess", -1, EPERM, false},
        {"short write: not an answer", 4, 0, false},
        {"stale EINVAL after a short write", 4, EINVAL, false},
    };
    for (const auto &c : cases) {
        bool got = gate_proto::accepts(c.written, c.err);
        std::printf("%s %-58s -> %s\n", got == c.use ? "ok  " : "FAIL", c.what, got ? "use gate" : "trace init");
        failures += got != c.use;
    }
    static_assert(sizeof(gate_proto::kHello) - 1 == 9, "the hello is 'version 1'");

    // Running Zygote names (zygote_name.hpp, NyaZygisk 38cb3b7): exact names only.
    struct Name { const char *n; bool zygote; } names[] = {
        {"zygote64", true}, {"zygote", true}, {"zygote32", true}, {"zygote_secondary", true},
        {"zygote_next", false}, {"zygote64_helper", false}, {"zygoted", false},
        {"webview_zygote", false}, {"usap64", false}, {"app_process64", false}, {"", false},
    };
    for (const auto &c : names) {
        bool got = is_zygote_name(c.n);
        std::printf("%s zygote name %-45s -> %s\n", got == c.zygote ? "ok  " : "FAIL", c.n, got ? "zygote" : "other");
        failures += got != c.zygote;
    }

    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
