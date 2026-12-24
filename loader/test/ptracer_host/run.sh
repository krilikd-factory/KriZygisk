#!/usr/bin/env bash
# Host test of the ptrace monitor (loader/src/ptracer): the real monitor sources, built for the
# host, trace a fake init that is PID 1 of its own PID namespace, inside a small chroot laid out
# like Android (/system/bin/app_process64, the module in /mod, the work directory in
# /data/system_de/kzd). ptrace, fork/exec events, pidfds and signals are the host
# kernel's, the same as on a phone; what is fake is around the monitor: init (fakes.c, driven
# from here through a FIFO), Zygote, an intermediate stub, the daemon, the injector (it records
# the hand-off and lets the target run) and /dev/krilikd_exec_gate (host_support.cpp).
#
# Scenarios: normal start, a process that is not Zygote, Zygote restart, Zygote through an
# intermediate process, a Zygote crash loop, releasing init after boot and taking it back, and
# a rearm that races the spawn path's injection, the first start under KriZygisk's own module id
# while the previous version's monitor still runs (old-id, old-id-trash), the exec gate: accepted (protocol 1 and the older EINVAL gate), refused (other protocol, an
# unknown error, arm refused, open refused) and switched off in config.prop, and a kernel whose
# KRILIKD caps list EXECGATE without the gate node (no_node).
#
#   sudo run.sh            (needs root: PID and mount namespaces, chroot, ptrace of PID 1)
#   KEEP=1 sudo run.sh     keep the build and the test roots
#   ONLY=<scenario> ...    run one scenario
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
CC="${CC:-clang}"
[ "$(id -u)" = 0 ] || { echo "ptracer_host: needs root (sudo)" >&2; exit 2; }
for tool in unshare nsenter pgrep chroot mkfifo; do command -v "$tool" >/dev/null || { echo "missing $tool" >&2; exit 2; }; done

OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_ptracer_host.XXXXXX")"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT

# ---- build -----------------------------------------------------------------------------------
# The monitor's own files, unchanged; only open()/write() of monitor_impl.cpp are routed through
# host_support.cpp (fake gate) and main() is the wrapper that plays the injector.
FLAGS=(-std=c++20 -O1 -g -Wall -Wno-unused-parameter -I"$HERE/shim" -I"$SRC/include" -I"$SRC/ptracer"
       -include "$HERE/shim/host_prelude.h" -DZKSU_VERSION=\"host-test\")
mkdir -p "$OUT/obj"
for f in event_loop main monitor_impl stage zygote_abi utils new_delete; do
    extra=()
    [ "$f" = main ] && extra=(-Dmain=kz_real_main)
    [ "$f" = monitor_impl ] && extra=(-Dopen=kzt_open -Dwrite=kzt_write)
    "$CXX" "${FLAGS[@]}" "${extra[@]}" -c "$SRC/ptracer/$f.cpp" -o "$OUT/obj/$f.o"
done
for f in daemon files misc socket_utils; do
    "$CC" -std=gnu18 -O1 -g -I"$HERE/shim" -I"$SRC/include" -include "$HERE/shim/host_prelude.h" \
        -c "$SRC/common/$f.c" -o "$OUT/obj/$f.o"
done
"$CXX" "${FLAGS[@]}" -c "$HERE/host_support.cpp" -o "$OUT/obj/host_support.o"
"$CXX" -static -o "$OUT/kzmon64" "$OUT"/obj/*.o 2> >(grep -v 'statically linked' >&2)
"$CC" -std=gnu18 -O1 -g -Wall -Wextra -Werror -static "$HERE/fakes.c" -o "$OUT/fakes"

# ---- one test root per scenario --------------------------------------------------------------
WORK=/data/system_de/kzd
R=
NS_PID=
fail=0

setup() { # scenario [config.prop line]
    R="$OUT/root-$1"
    rm -rf "$R"
    mkdir -p "$R"/{proc,dev,results,mod/bin,system/bin,tmp} "$R$WORK"
    cp "$OUT/fakes" "$R/init"
    cp "$OUT/fakes" "$R/system/bin/app_process64"
    cp "$OUT/fakes" "$R/system/bin/stub_zygote"
    cp "$OUT/fakes" "$R/mod/bin/kzd64"
    cp "$OUT/kzmon64" "$R/mod/bin/kzmon64"
    printf 'id=krizygisk\nname=KriZygisk\nversion=host\nversionCode=1\ndescription=host test\n' > "$R/mod/module.prop"
    : > "$R/dev/null"
    mkfifo "$R/ctl"
    if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$R$WORK/config.prop"; fi
}

start() { # [VAR=value ...] environment for init and everything it starts
    env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin KZT_RESULTS=/results "$@" \
        unshare --pid --mount --fork --kill-child -- sh -c \
        'mount --make-rprivate / && mount -t proc proc "$0/proc" && mount --bind /dev/null "$0/dev/null" && exec chroot "$0" /init' \
        "$R" 2> "$R/stderr.log" &
    NS_PID=$!
    wait_line init.log '^ready 1$' 10
}

stop() {
    ctl exit
    for _ in $(seq 50); do kill -0 "$NS_PID" 2>/dev/null || break; sleep 0.1; done
    kill -9 "$NS_PID" 2>/dev/null || true
    wait "$NS_PID" 2>/dev/null || true
}

ctl() { printf '%s\n' "$*" > "$R/ctl"; }

# wait_line FILE REGEX SECONDS: true once FILE (in /results) has a matching line.
wait_line() {
    local i
    for i in $(seq $(( $3 * 20 ))); do
        grep -qE "$2" "$R/results/$1" 2>/dev/null && return 0
        sleep 0.05
    done
    return 1
}
line() { grep -E "$2" "$R/results/$1" | tail -n1; }
pid_of() { line init.log "^spawned $1 " | awk '{print $3}'; }
status() { cat "$R$WORK/module.prop" 2>/dev/null; }
mode() { head -n1 "$R$WORK/monitor_mode" 2>/dev/null; }

# tracer EXPECTED: TracerPid of init becomes EXPECTED (0 = not traced) within 10 s.
tracer_is() {
    local i
    for i in $(seq 40); do
        sed -i '/^tracer /d' "$R/results/init.log"
        ctl tracer
        if wait_line init.log '^tracer ' 2 && [ "$(line init.log '^tracer ' | awk '{print $2}')" = "$1" ]; then
            return 0
        fi
        sleep 0.25
    done
    return 1
}

CURRENT=
ok=0
check() { # description, then a command
    local what=$1
    shift
    if "$@"; then
        ok=$((ok + 1))
    else
        echo "FAIL [$CURRENT] $what"
        fail=1
        SCENARIO_FAILED=1
    fi
}

begin() {
    CURRENT=$1
    SCENARIO_FAILED=
    echo "== $1"
}

end() {
    stop
    if [ -n "$SCENARIO_FAILED" ]; then
        echo "--- $CURRENT: init.log";   cat "$R/results/init.log" 2>/dev/null || true
        echo "--- $CURRENT: events.log"; cat "$R/results/events.log" 2>/dev/null || true
        echo "--- $CURRENT: gate.log";   cat "$R/results/gate.log" 2>/dev/null || true
        echo "--- $CURRENT: status";     status || true
        echo "--- $CURRENT: monitor log"; tail -n 80 "$R/stderr.log" || true
    fi
}

want() { [ -z "${ONLY:-}" ] || [ "$ONLY" = "$1" ]; }

start_monitor() {
    ctl spawn monitor /mod/bin/kzmon64 monitor
    wait_line init.log '^spawned monitor ' 5
    local i
    for i in $(seq 100); do [ -S "$R$WORK/init_monitor" ] && break; sleep 0.05; done
    [ -S "$R$WORK/init_monitor" ]
}

zygote_args='-Xzygote /system/bin --zygote --start-system-server'

# A Zygote started by init is held at exec, handed to the injector, and only then runs.
zygote_injected() { # name
    local pid
    ctl spawn "$1" /system/bin/app_process64 $zygote_args
    wait_line init.log "^spawned $1 " 5 || return 1
    pid=$(pid_of "$1")
    wait_line events.log "^alive $pid zygote$" 10 || return 1
    grep -qE "^injected $pid --spawn$" "$R/results/events.log" || return 1
    # The hand-off came first: the injector's line precedes the Zygote's own.
    [ "$(grep -nE "^injected $pid " "$R/results/events.log" | cut -d: -f1)" -lt \
      "$(grep -nE "^alive $pid " "$R/results/events.log" | cut -d: -f1)" ]
}

if want normal; then
    begin normal
    setup normal
    start
    check "monitor starts and binds its control socket" start_monitor
    check "init is traced by the monitor" tracer_is "$(pid_of monitor)"
    check "monitor_mode is ptrace_init" test "$(mode)" = ptrace_init
    check "Zygote is held, handed to the injector, then runs" zygote_injected zygote
    check "the daemon is running" wait_line events.log '^daemon [0-9]+$' 5
    check "status: monitor tracing" grep -qx 'monitor_status=tracing' <(status)
    check "status: Zygote injected" grep -q '^zygote_64_status=.*injected' <(status)
    check "status: no gate fallback without a gate" bash -c "! grep -q monitor_gate_fallback '$R$WORK/module.prop'"
    check "status: boot timeline, Zygote injected at (ms)" grep -qE '^monitor_zygote_injected_ms=[0-9]+$' <(status)
    # app_process64 without --zygote, and another program, are let go untouched.
    ctl spawn tool /system/bin/app_process64 /system/bin com.example.Tool
    check "a non-Zygote app_process64 runs" wait_line events.log "^alive [0-9]+ other$" 5
    check "... and is not handed to the injector" bash -c "! grep -q \"^injected $(line events.log '^alive [0-9]+ other$' | awk '{print $2}') \" '$R/results/events.log'"
    check "init is still traced" tracer_is "$(pid_of monitor)"
    end
fi

if want restart; then
    begin restart
    setup restart
    start
    check "monitor starts" start_monitor
    check "first Zygote injected" zygote_injected z1
    ctl kill z1 9
    check "first Zygote gone" wait_line init.log '^exited z1 ' 5
    check "restarted Zygote injected again" zygote_injected z2
    check "two hand-offs in all" test "$(grep -c '^injected .* --spawn$' "$R/results/events.log")" = 2
    check "init still traced after the restart" tracer_is "$(pid_of monitor)"
    end
fi

if want daemonlife; then
    begin daemonlife
    setup daemonlife
    start
    check "monitor starts" start_monitor
    # Started at monitor startup, so its pid is allocated here among the post-fs-data services
    # instead of one or two pids after Zygote's -- the number an app can find with kill(pid, 0)
    # alone and the one Zygisk Detector prints as its candidate.
    check "the daemon runs before any Zygote" wait_line events.log '^daemon [0-9]+$' 5
    d1="$(line events.log '^daemon [0-9]+$' | awk '{print $2}')"
    check "... with no Zygote spawned yet" bash -c "! grep -q '^spawned z1 ' '$R/results/init.log'"
    check "first Zygote injected" zygote_injected z1
    check "and needed no daemon of its own" test "$(grep -cE '^daemon [0-9]+$' "$R/results/events.log")" = 1
    # A daemon that dies is replaced at once. Left for the next Zygote exec, as before, its
    # socket stays unbound and every app started meanwhile waits out the injector's connect
    # retries inside its own ptrace stop.
    ctl killpid "$d1" 9
    check "a dead daemon is replaced at once" bash -c "for i in \$(seq 100); do [ \"\$(grep -cE '^daemon [0-9]+\$' '$R/results/events.log')\" -ge 2 ] && exit 0; sleep 0.1; done; exit 1"
    check "... without restarting the Zygote" test "$(grep -c -- '--spawn$' "$R/results/events.log")" = 1
    end
fi

if want chain; then
    begin chain
    setup chain
    start
    check "monitor starts" start_monitor
    ctl spawn stub /system/bin/stub_zygote
    check "stub forked the Zygote" wait_line events.log '^stub-child [0-9]+$' 5
    child=$(line events.log '^stub-child ' | awk '{print $2}')
    check "Zygote behind the stub is injected" wait_line events.log "^injected $child --spawn$" 10
    check "... and runs" wait_line events.log "^alive $child zygote$" 5
    check "the stub stays alive" bash -c "! grep -q '^exited stub ' '$R/results/init.log'"
    check "init still traced" tracer_is "$(pid_of monitor)"
    end
fi

if want crashloop; then
    # No SYSTEM_SERVER_STARTED from the injector: every Zygote "dies" before system_server.
    begin crashloop
    setup crashloop
    start KZT_NO_SERVER=1
    check "monitor starts" start_monitor
    for i in 1 2 3 4; do
        check "Zygote $i injected" zygote_injected "z$i"
        ctl kill "z$i" 9
        wait_line init.log "^exited z$i " 5 || true
    done
    ctl spawn z5 /system/bin/app_process64 $zygote_args
    wait_line init.log '^spawned z5 ' 5 || true
    z5=$(pid_of z5)
    check "the fifth start in a minute runs" wait_line events.log "^alive $z5 zygote$" 10
    check "... without injection" bash -c "! grep -q '^injected $z5 ' '$R/results/events.log'"
    check "status: monitor stopped, reason zygote crashed" bash -c "grep -qx 'monitor_stop_reason=zygote crashed' '$R$WORK/module.prop'"
    check "init released" tracer_is 0
    end
fi

if want release; then
    begin release
    setup release detach_init_after_boot=1
    start
    check "monitor starts" start_monitor
    check "Zygote injected" zygote_injected z1
    check "init released after boot (system_server up)" tracer_is 0
    check "monitor_mode is ptrace_init_detached" bash -c "for i in \$(seq 40); do [ \"\$(head -n1 '$R$WORK/monitor_mode' 2>/dev/null)\" = ptrace_init_detached ] && exit 0; sleep 0.1; done; exit 1"
    check "status: detached" grep -qx 'monitor_status=detached' <(status)
    check "status: boot timeline, system_server after the injection" bash -c "z=\$(sed -n 's/^monitor_zygote_injected_ms=//p' '$R$WORK/module.prop'); s=\$(sed -n 's/^monitor_system_server_ms=//p' '$R$WORK/module.prop'); [ -n \"\$z\" ] && [ -n \"\$s\" ] && [ \"\$s\" -ge \"\$z\" ]"
    ctl kill z1 9
    check "Zygote exit takes init back" tracer_is "$(pid_of monitor)"
    check "the next Zygote is injected" zygote_injected z2
    end
fi

# service.sh rearms while the spawn path is still injecting the same Zygote: the rearm must
# leave it alone (no second injector), and attach only once the Zygote runs uninjected.
if want rearm-race; then
    begin rearm-race
    setup rearm-race
    start KZT_HOLD=1
    check "monitor starts" start_monitor
    ctl spawn z1 /system/bin/app_process64 $zygote_args
    check "Zygote handed to the injector, still parked" wait_line events.log '^injected [0-9]+ --spawn$' 5
    z1=$(pid_of z1)
    # The fake daemon never answers RefreshModules, so the monitor takes a few seconds and
    # the ctl client may time out first: watch the monitor's own log instead.
    ctl spawn r1 /mod/bin/kzmon64 ctl rearm
    check "rearm during the injection skips the Zygote" bash -c "for i in \$(seq 300); do grep -q 'rearm: zygote (pid $z1) is being injected, skipping' '$R/stderr.log' && exit 0; sleep 0.1; done; exit 1"
    check "... and starts no second injector" bash -c "! grep -q '^injected $z1 --standalone' '$R/results/events.log' && ! grep -q 'rearm: attaching to running zygote' '$R/stderr.log'"
    touch "$R/results/release"
    check "the Zygote runs after the hand-off" wait_line events.log "^alive $z1 zygote$" 10
    # The fake Zygote maps no libzygisk.so, so a rearm now finds it bare and attaches.
    ctl spawn r2 /mod/bin/kzmon64 ctl rearm
    check "a rearm of a running bare Zygote attaches" wait_line events.log "^injected $z1 --standalone$" 30
    end
fi

gate_case() { # scenario, KZT_GATE, expected mode, expected fallback (or -), config line, caps file
    local name=$1 gate=$2 want_mode=$3 want_fb=$4 cfg=${5:-} caps=${6:-}
    want "$name" || return 0
    begin "$name"
    setup "$name" "$cfg"
    if [ -n "$caps" ]; then mkdir -p "$R/sys/kernel/krilikd"; printf '%s\n' "$caps" > "$R/sys/kernel/krilikd/caps"; fi
    start KZT_GATE="$gate"
    check "monitor starts" start_monitor
    check "monitor_mode is $want_mode" bash -c "for i in \$(seq 40); do [ \"\$(head -n1 '$R$WORK/monitor_mode' 2>/dev/null)\" = $want_mode ] && exit 0; sleep 0.1; done; exit 1"
    if [ "$want_fb" = - ]; then
        check "status: no gate fallback" bash -c "! grep -q monitor_gate_fallback '$R$WORK/module.prop'"
    else
        check "status: monitor_gate_fallback=$want_fb" bash -c "for i in \$(seq 40); do grep -qx 'monitor_gate_fallback=$want_fb' '$R$WORK/module.prop' && exit 0; sleep 0.1; done; exit 1"
    fi
    if [ "$want_mode" = exec_gate ]; then
        check "init is not traced" tracer_is 0
        check "handshake, watch and arm reached the gate" bash -c "grep -q '^version 1 -> ' '$R/results/gate.log' && grep -q '^watch /system/bin/app_process64 -> ok' '$R/results/gate.log' && grep -q '^arm -> ok' '$R/results/gate.log'"
    else
        check "init is traced instead" tracer_is "$(pid_of monitor)"
        check "Zygote is injected the ptrace way" zygote_injected zygote
    fi
    end
}

# The update that gave KriZygisk its own module id, applied with a userspace restart: the old
# version's monitor still runs from <modules>/zygisksu, which the root manager has deleted by the
# time the new version's post-fs-data stage starts. The stage ends that monitor and the new one
# takes init over; a second post-fs-data stage under the same id leaves the running one alone.
# old-id-trash: before that, a hot update of the old version had already moved the running
# monitor's directory to ksud's trash.
old_id_case() { # name
    begin "$1"
    setup "$1"
    M=/data/adb/modules
    for id in zygisksu krizygisk; do
        mkdir -p "$R$M/$id"
        cp -r "$R/mod/." "$R$M/$id/"
    done
    traced_from() { # module directory, as /proc shows init's tracer
        local pid
        ctl tracer
        wait_line init.log '^tracer [1-9]' 5 || return 1
        pid=$(line init.log '^tracer ' | awk '{print $2}')
        TRACER=$pid
        # The test root's own /proc is mounted in the scenario's mount namespace only.
        nsenter -t "$NS_INIT" -m readlink "$R/proc/$pid/exe" | grep -q "$M/$1/bin/kzmon64$"
    }
    start
    NS_INIT=$(pgrep -P "$NS_PID" | head -n1)
    ctl spawn oldmon $M/zygisksu/bin/kzmon64 monitor
    check "the old version's monitor starts" wait_line init.log '^spawned oldmon ' 5
    for _ in $(seq 100); do [ -S "$R$WORK/init_monitor" ] && break; sleep 0.05; done
    check "... and traces init" tracer_is "$(pid_of oldmon)"
    if [ "$1" = old-id-trash ]; then
        mkdir -p "$R/data/adb/ksu/hot_install_trash.old"
        mv "$R$M/zygisksu" "$R/data/adb/ksu/hot_install_trash.old/zygisksu.1"
    else
        rm -rf "$R$M/zygisksu"
    fi
    ctl spawn stage1 $M/krizygisk/bin/kzmon64 stage post-fs-data
    check "the old monitor ends" wait_line init.log '^exited oldmon ' 10
    check "the stage returns" wait_line init.log '^exited stage1 [0-9]+ code 0$' 10
    sed -i '/^tracer /d' "$R/results/init.log"
    check "init is traced by the new module's monitor" traced_from krizygisk
    FIRST=${TRACER:-none}
    check "Zygote is injected under the new monitor" zygote_injected zygote
    ctl spawn stage2 $M/krizygisk/bin/kzmon64 stage post-fs-data
    check "a second stage under the same id returns" wait_line init.log '^exited stage2 [0-9]+ code 0$' 10
    check "... and leaves the running monitor alone" tracer_is "$FIRST"
    end
}
if want old-id; then old_id_case old-id; fi
if want old-id-trash; then old_id_case old-id-trash; fi

gate_case gate-new new exec_gate -
gate_case gate-old old exec_gate -
gate_case gate-future future ptrace_init protocol
gate_case gate-eio eio ptrace_init protocol
gate_case gate-armfail armfail ptrace_init refused
gate_case gate-busy busy ptrace_init open
gate_case gate-off new ptrace_init - exec_gate=off
# KRILIKD caps (contract C-B): the kernel lists EXECGATE but has no gate node -> no_node; a
# kernel without the token, or with the gate switched off in config.prop, gives no reason.
CAPS_GATE=$'contract=1\ntokens=BORE ADIOS EXECGATE SUSFS\nstack_id=k-0123456789ab'
gate_case gate-nonode "" ptrace_init no_node "" "$CAPS_GATE"
gate_case gate-nonode-notoken "" ptrace_init - "" $'contract=1\ntokens=BORE ADIOS SUSFS\nstack_id=k-0123456789ab'
gate_case gate-nonode-off "" ptrace_init - exec_gate=off "$CAPS_GATE"
if want gate-future; then
    # The gate was left after the handshake: nothing after "version" was written to it.
    check "gate-future: only the handshake was written" test "$(wc -l < "$OUT/root-gate-future/results/gate.log")" = 1
fi
if want gate-off; then
    check "gate-off: the gate was never opened" test ! -e "$OUT/root-gate-off/results/gate.log"
fi

echo "checks passed: $ok"
[ "$fail" = 0 ] && echo "ptracer_host: all scenarios passed" || { echo "ptracer_host: FAILED"; exit 1; }
