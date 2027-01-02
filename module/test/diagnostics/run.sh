#!/usr/bin/env bash
# Host test for module/src/diagnostics.sh, run under busybox ash (close to Android's sh).
# Fake /proc boot_id, tombstones, pstore and work dir; stubbed logcat/getprop/uname.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SCRIPT="$HERE/../../src/diagnostics.sh"
SH="${SH:-busybox ash}"
T="$(mktemp -d "${TMPDIR:-/tmp}/kz_diag.XXXXXX")"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if eval "$2"; then pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL: $1"; fi; }

mkdir -p "$T/work" "$T/tomb" "$T/pstore" "$T/mods/modA/zygisk" "$T/mods/plain" "$T/dl" "$T/bin"
echo "id-1" > "$T/boot_id"
cat > "$T/bin/logcat" <<'X'
#!/bin/sh
echo "11-30 10:00:00.000 I/kzd64( 1): Welcome to KriZygisk"
echo "11-30 10:00:00.000 I/other( 2): unrelated"
X
# getprop prints $T/props/<name> when the test wrote one (an empty file is an unset property).
printf '#!/bin/sh\necho "$1" >> "%s/getprop.log"\n[ -f "%s/props/$1" ] && { cat "%s/props/$1"; exit 0; }\necho "fake-$1"\n' "$T" "$T" "$T" > "$T/bin/getprop"
mkdir -p "$T/props"; : > "$T/props/ro.product.cpu.abilist32"   # a 64-bit only device unless a test says otherwise
# dmesg prints whatever the test puts in $T/dmesg_out (nothing at first).
printf '#!/bin/sh\n[ -f "%s/dmesg_out" ] && cat "%s/dmesg_out"\nexit 0\n' "$T" "$T" > "$T/bin/dmesg"
chmod +x "$T/bin/logcat" "$T/bin/getprop" "$T/bin/dmesg"
export KZ_WORK_DIR="$T/work" KZ_DIAG_ROOT="$T/kz" KZ_TOMBSTONES="$T/tomb" KZ_PSTORE="$T/pstore" \
       KZ_BOOT_ID_FILE="$T/boot_id" KZ_MODULES_DIR="$T/mods" KZ_DOWNLOAD_DIR="$T/dl" PATH="$T/bin:$PATH"
run() { $SH "$SCRIPT" "$@"; }
D="$T/kz/diag"

# Boot 1: first capture creates the state, nothing to keep.
run capture
ok "state created" '[ "$(cat "$D/boot.state")" = "$(printf "boot_id=id-1\ncompleted=0\nfailed=0\nactive=1")" ]'
ok "no previous evidence on first boot" '[ ! -d "$D/prev_boot" ]'
ok "diag dir is private" '[ "$(stat -c %a "$D")" = 700 ]'
# Boot 1 never completes; it leaves pstore and an app tombstone behind.
sleep 1
echo "console of boot 1" > "$T/pstore/console-ramoops-0"
printf 'pid: 1, tid: 1, name: x  >>> com.example.app <<<\n' > "$T/tomb/tombstone_00"
echo "id-2" > "$T/boot_id"
run capture
ok "incomplete boot keeps pstore" '[ "$(cat "$D/prev_boot/console-ramoops-0")" = "console of boot 1" ]'
ok "app tombstones are never kept" '[ ! -f "$D/prev_boot/tombstone_00" ]'
ok "summary says not completed" 'grep -qx "completed=0" "$D/prev_boot/summary.txt" && grep -qx "boot_id=id-1" "$D/prev_boot/summary.txt"'
# boot-completed for a different boot id changes nothing; for this one marks it.
echo "id-x" > "$T/boot_id"; run boot-completed; echo "id-2" > "$T/boot_id"
ok "foreign boot-completed ignored" 'grep -qx "completed=0" "$D/boot.state"'
run boot-completed
ok "boot completed marked" 'grep -qx "completed=1" "$D/boot.state" && grep -qx "boot_id=id-2" "$D/boot.state"'
# Boot 2 completed but Zygote crashed: only the Zygote tombstone is kept, no pstore.
sleep 1
printf 'pid: 2, tid: 2, name: main  >>> zygote64 <<<\nbacktrace:\n' > "$T/tomb/tombstone_01"
printf 'binary' > "$T/tomb/tombstone_01.pb"
printf 'pid: 3, tid: 3, name: x  >>> com.other <<<\n' > "$T/tomb/tombstone_02"
echo "id-3" > "$T/boot_id"
run capture
ok "zygote tombstone kept" '[ -f "$D/prev_boot/tombstone_01" ]'
ok "pb and app tombstones not kept" '[ ! -f "$D/prev_boot/tombstone_01.pb" ] && [ ! -f "$D/prev_boot/tombstone_02" ]'
ok "pstore not kept for a completed boot" '[ ! -f "$D/prev_boot/console-ramoops-0" ]'
ok "old tombstone_00 not re-kept" '[ ! -f "$D/prev_boot/tombstone_00" ]'
# Boot 3 completes cleanly: the next capture keeps the earlier evidence untouched.
run boot-completed
before=$(ls "$D/prev_boot" | sort | tr '\n' ' ')
sleep 1; echo "id-4" > "$T/boot_id"; run capture
ok "clean boot leaves evidence as it was" '[ "$(ls "$D/prev_boot" | sort | tr "\n" " ")" = "$before" ]'

# Status = the Action screen (KernelSU Next: one monospace text, wraps, scrolls to the end,
# stderr hidden). The v2.7 output of the same state is kept in fixtures/status_v2.7_baseline.txt.
st() { out=$(run status) && rc=0 || rc=$?; }
cw() { local LC_ALL=C.UTF-8 m=0 l; while IFS= read -r l; do [ "${#l}" -gt "$m" ] && m=${#l}; done <<<"$1"; echo "$m"; }   # widest line, in characters
flat() { tr -s '\n ' '  ' <<<"$1"; }   # the text with the presentation's line breaks undone
mprop() { printf 'id=krizygisk\nversion=%s\n' "$1" > "$T/mp0/module.prop"; }
mkdir -p "$T/mp0"; mprop v9.9-test; export KZ_MODULE_PROP="$T/mp0/module.prop"
rt() { printf 'description=x\nmonitor_status=%s\n' "$1" > "$T/work/module.prop"; shift; for l in "$@"; do echo "$l" >> "$T/work/module.prop"; done; }
healthy() {
  rt tracing zygote_64_status=injected daemon_64_status=running zygote_32_status=injected daemon_32_status=running
  printf 'schema=1\nmode=auto\nsusfs=detected\nsusfs_version=v1.5.9\nunmount_owner=kernel\n' > "$T/work/kernel_hiding.status"
  printf "exec_gate\n" > "$T/work/monitor_mode"
  printf 'schema=1\nenabled=1\nboot_id=id-4\n' > "$T/work/crash_protection.status"
  printf 'schema=1\nreporter=system_server\nmodule=modA|loaded\nmodule=modB|loaded\n' > "$T/work/modules.status"
  printf 'schema=1\nstate=already_ok\napplied=0\nalready_ok=4\nskipped_absent=0\nerrors=0\n' > "$T/work/safe-resetprop.status"
}
healthy; st
ok "S1 healthy: version and one result in the first two lines" '[ "$(sed -n 1p <<<"$out")" = "KriZygisk v9.9-test" ] && [ "$(sed -n 2p <<<"$out")" = "Result: working" ] && [ "$rc" = 0 ]'
ok "S1 every fact from its source" 'grep -qx "+ Zygote caught by exec_gate" <<<"$out" && grep -qx "+ Unmounting       kernel (SUSFS v1.5.9)" <<<"$out" && grep -qx "+ Crash protection on" <<<"$out" && grep -qx "+ Zygote 64-bit    injected" <<<"$out" && grep -qx "+ Zygote 32-bit    injected" <<<"$out" && grep -qx "+ Monitor          running" <<<"$out"'
ok "S1 modules counted, one per line" 'grep -qx "Modules system_server: 2" <<<"$out" && [ "$(grep -c "^+ loaded     mod[AB]$" <<<"$out")" = 2 ]'
ok "S1 result also last" '[ "$(tail -n 1 <<<"$out")" = "Result: working" ]'
ok "S1 no notes without a problem" '! grep -q "^Notes:" <<<"$out"'
ok "S1 no log in the Action output, two separators" '! flat "$out" | grep -q "Welcome to KriZygisk" && ! grep -qi "technical log" <<<"$out" && [ "$(grep -c "^-----" <<<"$out")" = 2 ]'
ok "S1 at most 44 characters a line" '[ "$(cw "$out")" -le 44 ]'
healthy; rt detached zygote_64_status=injected daemon_64_status=running zygote_32_status=injected daemon_32_status=running; printf "ptrace_init_detached\n" > "$T/work/monitor_mode"; st
ok "D1 init released after boot reads as a running monitor" 'grep -qx "+ Monitor          running, init released" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ] && [ "$(cw "$out")" -le 44 ]'
# 32-bit Zygote next to the 64-bit one: one line, not a fault; only where the device has one.
a32() { printf '%s' "$1" > "$T/props/ro.product.cpu.abilist32"; }
healthy; rt tracing zygote_64_status=injected daemon_64_status=running zygote_32_status=unsupported; a32 armeabi-v7a,armeabi; st
ok "Z1 32-bit Zygote seen by the monitor: one line, still working" 'grep -qx -- "- 32-bit apps      without modules" <<<"$out" && ! grep -q "Zygote 32-bit" <<<"$out" && grep -qx "+ Zygote 64-bit    injected" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ] && [ "$rc" = 0 ] && [ "$(cw "$out")" -le 44 ]'
out=$(KZ_LANG=ru-RU run status) && rc=0 || rc=$?
ok "Z1 in Russian" 'grep -qx -- "- 32-bit приложения без модулей" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Итог: работает" ] && [ "$(cw "$out")" -le 44 ]'
rt tracing zygote_64_status=injected daemon_64_status=running; st
ok "Z2 not reported by the monitor (exec gate), abilist32 set: the line still shows" '[ "$(grep -c -- "^- 32-bit apps      without modules$" <<<"$out")" = 1 ] && [ "$rc" = 0 ]'
a32 ''; st
ok "Z3 64-bit only device: no line" '! grep -q "32-bit apps" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ]'
a32 armeabi-v7a,armeabi; rt tracing zygote_32_status=injected daemon_32_status=running; st
ok "Z4 32-bit device (KriZygisk itself is 32-bit): no line" '! grep -q "32-bit apps" <<<"$out" && grep -qx "+ Zygote 32-bit    injected" <<<"$out"'
a32 ''
healthy; st
first="$out"; st
ok "S2 a second run is identical (nothing accumulates)" '[ "$out" = "$first" ] && [ "$rc" = 0 ]'
before=$(ls -l --time-style=full-iso "$T/work" "$T/kz" 2>/dev/null | md5sum); st
ok "S2 status writes nothing" '[ "$(ls -l --time-style=full-iso "$T/work" "$T/kz" 2>/dev/null | md5sum)" = "$before" ]'
# Modules: none, one, many, a very long id, every state word.
printf 'schema=1\nreporter=system_server\n' > "$T/work/modules.status"; st
ok "M0 no modules" 'grep -qx "Modules system_server: 0" <<<"$out" && grep -q "no Zygisk modules loaded" <<<"$out" && [ "$rc" = 0 ]'
printf 'schema=1\nreporter=system_server\nmodule=solo|loaded\n' > "$T/work/modules.status"; st
ok "M1 one module" 'grep -qx "Modules system_server: 1" <<<"$out" && grep -qx "+ loaded     solo" <<<"$out"'
{ printf 'schema=1\nreporter=system_server\n'; i=1; while [ $i -le 14 ]; do echo "module=m$i|loaded"; i=$((i+1)); done; } > "$T/work/modules.status"; st
ok "M14 many modules, each once" 'grep -qx "Modules system_server: 14" <<<"$out" && [ "$(grep -c "^+ loaded     m[0-9]*$" <<<"$out")" = 14 ]'
long=very_long_module_identifier_that_keeps_going.with.many.segments-and-more-segments_for_wrapping_tests
printf 'schema=1\nreporter=system_server\nmodule=%s|dlopen_failed\nmodule=s1|suspended\nmodule=r1|rejected\nmodule=n1|no_entry\nmodule=w1|weird\n' "$long" > "$T/work/modules.status"; st
ok "M-long long id wraps inside its column" '[ "$(cw "$out")" -le 44 ] && grep -q "^x error      very_long_module" <<<"$out" && [ "$(tr -d "\n " <<<"$out" | grep -c "$long")" = 1 ]'
ok "M-states error / not loaded / unknown" 'grep -q "^! not loaded s1 (suspended)$" <<<"$out" && grep -q "^! not loaded r1 (rejected)$" <<<"$out" && grep -q "^x error      n1 (no_entry)$" <<<"$out" && grep -qx "? unknown    w1" <<<"$out"'
ok "M-states a failed module is a warning, not a KriZygisk error" 'grep -qx "Result: working, with warnings" <<<"$out" && [ "$rc" = 0 ] && grep -q "^Notes:" <<<"$out"'
ok "M-states a bare rejected (loader before v3.5) gets the register note" 'flat "$out" | grep -q "did not register with the Zygisk API correctly"'
# v3.5: the reject causes. A module made only for another Zygisk (NULL impl) reads rejected_incomplete.
printf 'schema=1\nreporter=app\nmodule=modA|loaded\nmodule=ra|rejected_api\nmodule=ru|rejected_unregistered\nmodule=ri|rejected_incomplete\n' > "$T/work/modules.status"; st
ok "M-reject causes listed as not loaded" 'grep -q "^! not loaded ra (rejected_api)$" <<<"$out" && grep -q "^! not loaded ru (rejected_unregistered)$" <<<"$out" && grep -q "^! not loaded ri (rejected_incomplete)$" <<<"$out" && grep -qx "+ loaded     modA" <<<"$out"'
ok "M-reject causes a warning with one note, KriZygisk still working" 'grep -qx "Result: working, with warnings" <<<"$out" && [ "$rc" = 0 ] && [ "$(flat "$out" | grep -o "did not register with the Zygisk API" | wc -l)" = 1 ] && flat "$out" | grep -q "another Zygisk (e.g. ReZygisk only) or another API version. Update it or ask its author."'
ok "M-reject at most 44 characters a line" '[ "$(cw "$out")" -le 44 ]'
out=$(KZ_LANG=ru-RU run status) && rc=0 || rc=$?
ok "M-reject note in Russian" 'flat "$out" | grep -q "Модуль не зарегистрировался в Zygisk API как надо" && flat "$out" | grep -q "Обновите его или спросите автора."'
printf 'schema=1\nreporter=app\nmodule=s1|suspended\nmodule=modA|loaded\n' > "$T/work/modules.status"; st
ok "M-suspended alone gets no register note" 'grep -q "^! not loaded s1 (suspended)$" <<<"$out" && ! flat "$out" | grep -q "did not register"'
# Contract C-A: a module sleeping at its own request is neither failed nor a warning, listed once.
healthy
printf 'schema=1\nreporter=app\nmodule=modA|loaded\nmodule=zz|dlopen_failed\ndormant.zz=1\ndormant.solo=1\n' > "$T/work/modules.status"; st
ok "DZ1 dormant modules read as sleeping, each once, no warning" 'grep -qx -- "- sleeping   zz" <<<"$out" && grep -qx -- "- sleeping   solo" <<<"$out" && ! grep -q "^x " <<<"$out" && grep -qx "Modules app: 3" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ] && flat "$out" | grep -q "sleeping at its own request"'
out=$(KZ_LANG=ru-RU run status) && rc=0 || rc=$?
ok "DZ2 dormant note in Russian" 'flat "$out" | grep -q "Модуль спит по своей просьбе"'
healthy
# LSPosed / Vector: its own service and system_server, whoever reported last.
mkdir -p "$T/lsm/zygisk_lsposed"; printf '#!/bin/sh\n[ -f "%s/lspd_on" ] && echo 812\n' "$T" > "$T/pidof"; chmod +x "$T/pidof"
ls_() { printf 'schema=1\nreporter=app\nmodule=zygisk_lsposed|loaded\n%s' "$1" > "$T/work/modules.status"; out=$(KZ_PIDOF="$T/pidof" KZ_MODULES_DIR="$T/lsm" KZ_LANG="${2:-en}" run status) && rc=0 || rc=$?; }
echo 1 > "$T/props/sys.boot_completed"; : > "$T/lspd_on"; ls_ 'server.zygisk_lsposed=loaded
'
ok "LS1 loaded in system_server, service running" 'grep -qx "+ LSPosed          system_server: loaded" <<<"$out" && flat "$out" | grep -q "+ LSPosed service lspd: running" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ] && ! grep -q "Not installed" <<<"$out"'
rm "$T/lspd_on"; ls_ 'server.zygisk_lsposed=loaded
'
ok "LS2 service not running: a warning with the reason" 'flat "$out" | grep -q "x LSPosed service lspd: not running" && flat "$out" | grep -q "may say \"Not installed\"" && grep -qx "Result: working, with warnings" <<<"$out" && [ "$(cw "$out")" -le 44 ]'
ls_ 'server.zygisk_lsposed=dlopen_failed
' ru-RU
ok "LS3 failed in system_server while an app loaded it, in Russian" 'flat "$out" | grep -q "x LSPosed system_server: ошибка (dlopen_failed)" && flat "$out" | grep -q "«Не установлен»" && [ "$(cw "$out")" -le 44 ]'
: > "$T/lspd_on"; ls_ 'server.zygisk_lsposed=skipped
'
ok "LS4 kept out by the app choice" 'flat "$out" | grep -q "! LSPosed system_server: skipped: app choice"'
rm "$T/lspd_on" "$T/props/sys.boot_completed"; ls_ ''
ok "LS5 no data yet and still booting: unknown, not a fault" 'grep -qx "? LSPosed          system_server: no data" <<<"$out" && ! grep -q "^x " <<<"$out"'
: > "$T/lsm/zygisk_lsposed/disable"; ls_ ''
ok "LS6 a disabled LSPosed has no rows" '! grep -q "LSPosed  " <<<"$out"'
healthy; st
# Missing evidence is unknown, never success.
rm -f "$T/work/module.prop" "$T/work/monitor_mode"; st
ok "U1 no monitor/zygote evidence: unknown" 'grep -qx "? Monitor          no data" <<<"$out" && grep -qx "? Zygote           no data" <<<"$out" && grep -qx "? Zygote caught by not determined" <<<"$out" && grep -qx "Result: partly unknown" <<<"$out" && ! grep -q "^+ Monitor" <<<"$out" && [ "$rc" = 0 ]'
healthy; printf 'schema=1\nsusfs=unknown\nunmount_owner=kernel\n' > "$T/work/kernel_hiding.status"; st
ok "U2 SUSFS unknown" 'grep -q "^? Unmounting       kernel, SUSFS: unknown" <<<"$out" && grep -qx "Result: partly unknown" <<<"$out"'
healthy; rm -f "$T/work/kernel_hiding.status"; st
ok "U3 no unmount status" 'grep -qx "? Unmounting       no data" <<<"$out"'
healthy; printf 'schema=1\nsusfs=absent\nunmount_owner=krizygisk\n' > "$T/work/kernel_hiding.status"; st
ok "U4 SUSFS absent, KriZygisk unmounts" 'grep -qx "+ Unmounting       KriZygisk" <<<"$out" && grep -qx "Result: working" <<<"$out"'
# Crash protection: off, unknown, malformed, suspended.
healthy; printf 'schema=1\nenabled=0\n' > "$T/work/crash_protection.status"; st
ok "C1 protection off is a warning" 'grep -qx "! Crash protection off" <<<"$out" && grep -qx "Result: working, with warnings" <<<"$out" && [ "$rc" = 0 ]'
rm -f "$T/work/crash_protection.status"; st
ok "C2 protection unknown" 'grep -qx "? Crash protection no data" <<<"$out" && grep -qx "Result: partly unknown" <<<"$out"'
printf 'schema=1\nenabled=maybe\n' > "$T/work/crash_protection.status"; st
ok "C3 malformed protection state is an error, exit 1" 'grep -qx "x Crash protection state error" <<<"$out" && grep -qx "Result: error" <<<"$out" && [ "$rc" = 1 ]'
printf 'schema=1\nenabled=1\nboot_id=id-4\nsuspended=crashy\n' > "$T/work/crash_protection.status"; st
ok "C4 suspension shown as a warning" 'grep -q "^! Crash protection on; suspended until" <<<"$out" && grep -q "crashy" <<<"$out" && grep -qx "Result: working, with warnings" <<<"$out"'
# Critical: the monitor stopped, Zygote not injected, a daemon crashed.
healthy; rt stopped zygote_64_status=unknown daemon_64_status=running monitor_stop_reason=ptrace_failed; st
ok "E1 monitor stopped: error and exit 1" 'grep -qx "x Monitor          stopped (ptrace_failed)" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: error" ] && [ "$rc" = 1 ]'
healthy; rt tracing zygote_64_status=not_injected daemon_64_status=crashed daemon_64_error=SIGSEGV; st
ok "E2 not injected and a crashed daemon" 'grep -q "^x Zygote 64-bit    not injected, daemon" <<<"$out" && grep -q "SIGSEGV" <<<"$out" && [ "$rc" = 1 ]'
# The Action output carries no log: status reads neither logcat nor dmesg (the report has both).
healthy
printf '#!/bin/sh\ntouch "%s/logcat_called"\n' "$T" > "$T/bin/logcat"
printf '#!/bin/sh\ntouch "%s/dmesg_called"\n' "$T" > "$T/bin/dmesg2"; mv "$T/bin/dmesg" "$T/bin/dmesg.keep"; mv "$T/bin/dmesg2" "$T/bin/dmesg"; chmod +x "$T/bin/dmesg"; st
ok "L1 status reads no log" '[ ! -e "$T/logcat_called" ] && [ ! -e "$T/dmesg_called" ] && grep -qx "Result: working" <<<"$out"'
mv "$T/bin/dmesg.keep" "$T/bin/dmesg"
printf '#!/bin/sh\necho "11-30 10:00:00.000 I/kzd64( 1): Welcome to KriZygisk"\necho "11-30 10:00:00.000 I/other( 2): unrelated"\n' > "$T/bin/logcat"
# Safe resetprop: the last boot pass from its status file.
healthy; st
ok "P1 resetprop all normal" 'grep -qx "+ OnePlus props    ok 4" <<<"$out" && grep -qx "Result: working" <<<"$out"'
printf 'schema=1\nstate=partial\napplied=3\nalready_ok=0\nskipped_absent=0\nerrors=1\n' > "$T/work/safe-resetprop.status"; st
ok "P2 resetprop partial is a warning with counts" 'grep -qx "! OnePlus props    changed 3, errors 1" <<<"$out" && grep -qx "Result: working, with warnings" <<<"$out" && [ "$rc" = 0 ]'
printf 'schema=1\nstate=unsupported_device\napplied=0\n' > "$T/work/safe-resetprop.status"; st
ok "P3 not a OnePlus: not applicable, not a warning" 'grep -qx "\- OnePlus props    n/a: not a OnePlus" <<<"$out" && grep -qx "Result: working" <<<"$out"'
printf 'schema=1\nstate=safe_mode\n' > "$T/work/safe-resetprop.status"; st
ok "P4 Safe mode skip" 'grep -qx "\- OnePlus props    skipped: Safe mode" <<<"$out"'
rm -f "$T/work/safe-resetprop.status"; st
ok "P5 no status yet: unknown" 'grep -qx "? OnePlus props    no data" <<<"$out" && grep -qx "Result: partly unknown" <<<"$out"'
healthy
# Russian labels on a Russian system; technical names unchanged; valid UTF-8 within the width.
st; en="$out"; out=$(KZ_LANG=ru-RU run status) && rc=0 || rc=$?
ok "R1 Russian labels, same facts" '[ "$(sed -n 2p <<<"$out")" = "Итог: работает" ] && grep -qx "+ Перехват Zygote  шлюз exec ядра" <<<"$out" && grep -qx "+ Размонтирование  ядро (SUSFS v1.5.9)" <<<"$out" && grep -qx "+ загружен    modA" <<<"$out" && grep -qx "+ Свойства OnePlus 4 в норме" <<<"$out"'
ok "R1 valid UTF-8, at most 44 characters" 'iconv -f UTF-8 -t UTF-8 <<<"$out" >/dev/null && [ "$(cw "$out")" -le 44 ]'
ok "R2 en/ru carry the same markers" '[ "$(grep -o "^[+!x?] " <<<"$out" | tr -d "\n")" = "$(grep -o "^[+!x?] " <<<"$en" | tr -d "\n")" ]'
# Russian: module states, the mode, a stopped daemon and the previous boot in words, one column.
printf 'schema=1\nreporter=app\nmodule=a1|loaded\nmodule=s1|suspended\nmodule=n1|no_entry\nmodule=w1|weird\n' > "$T/work/modules.status"
printf "ptrace_init_detached\n" > "$T/work/monitor_mode"; rt tracing zygote_64_status=injected daemon_64_status=stopped
out=$(KZ_LANG=ru-RU run status) && rc=0 || rc=$?
ok "R3 Russian words, no English state codes" 'grep -qx "+ загружен    a1" <<<"$out" && grep -qx "! не загружен s1 (suspended)" <<<"$out" && grep -qx "x ошибка      n1 (no_entry)" <<<"$out" && grep -qx "? неизвестно  w1" <<<"$out" && grep -q "^+ Перехват Zygote  ptrace, init отпущен" <<<"$out" && flat "$out" | grep -q "демон: остановлен" && ! grep -qw "loaded\|stopped\|ptrace_init_detached" <<<"$out" && [ "$(cw "$out")" -le 44 ]'
healthy
unset KZ_MODULE_PROP

# Export: archive in the download dir, without the exclusion list.
printf 'exclude_apps=com.secret.app,com.other\nanonymous_memory=1\n' > "$T/work/config.prop"
arc=$(run export)
ok "export prints the archive path" '[ -f "$arc" ] && case "$arc" in "$T/dl/"KriZygisk-report-*.tar.gz) true;; *) false;; esac'
mkdir -p "$T/x" && tar -xzf "$arc" -C "$T/x"
ok "report has status and config" '[ -f "$T"/x/report-*/status.txt ] && grep -q anonymous_memory=1 "$T"/x/report-*/config.prop'
ok "report has no package names" '! grep -rq "com.secret.app" "$T/x"'
# The WebUI's "Copy information" puts the status text in the clipboard: it must carry no package
# name of the exclusion list and read no device identifier (serial, IMEI, accounts, network).
rm -f "$T/getprop.log"; st
ok "status prints no excluded package" '! grep -q "com.secret.app\|com.other" <<<"$out"'
ok "status reads only locale and ABI properties" '[ -z "$(grep -vxE "persist.sys.locale|ro.product.locale|ro.product.cpu.abilist32" "$T/getprop.log")" ]'
ok "report lists zygisk modules only" 'grep -qx "modA enabled" "$T"/x/report-*/zygisk-modules.txt && ! grep -q plain "$T"/x/report-*/zygisk-modules.txt'
ok "report work dir cleaned" '[ -z "$(ls -d "$D"/report-* 2>/dev/null)" ]'
ok "no dmesg file when the kernel log has no KriZygisk lines" '[ ! -e "$T"/x/report-*/dmesg.txt ]'

# Kernel-log mirror: in the report only, never in the Action output.
printf '#!/bin/sh\nexit 0\n' > "$T/bin/logcat"
printf '[ 5.1] krizygisk: daemon v2.7 started, root KernelSU, denylist_mode 2\n[ 5.2] other: noise\n' > "$T/dmesg_out"
st
ok "status shows no kernel-log lines" '! grep -q "krizygisk: daemon" <<<"$out" && ! grep -q "other: noise" <<<"$out"'
rm -rf "$T/x"; arc=$(run export); mkdir -p "$T/x" && tar -xzf "$arc" -C "$T/x"
ok "report keeps the kernel-log key events" 'grep -q "krizygisk: daemon v2.7 started" "$T"/x/report-*/dmesg.txt && ! grep -q noise "$T"/x/report-*/dmesg.txt'
ok "usage error" '! run bogus 2>/dev/null'

# Zygote signatures (K4): read from the device's framework with dexdump, matched against the
# strings in libzygisk.so. The fake library knows two of the three: an unknown (future) layout
# of nativeSpecializeAppProcess must say "none". A same-named method of another class is ignored.
mkdir -p "$T/m/lib64"; cp "$SCRIPT" "$T/m/diagnostics.sh"; cp "${SCRIPT%/*}/bootlib.sh" "$T/m/"
# Strings are packed as '*', as in the real library.
printf 'x\0(III[II[[II**[I[IZ**ZZ[*[*ZZZ)I\0(II[II[[IJJ)I\0' > "$T/m/lib64/libzygisk.so"
printf '#!/bin/sh\necho "$@" >> "%s/dexdump.args"\ncat "%s/dexdump_zygote.txt"\n' "$T" "$HERE/fixtures" > "$T/bin/dexdump"; chmod +x "$T/bin/dexdump"
rm -f "$T/getprop.log"
sg=$(KZ_FRAMEWORK=/fw.jar $SH "$T/m/diagnostics.sh" sigs)
ok "sigs: three lines, Zygote's own methods" '[ "$(printf "%s\n" "$sg" | wc -l)" = 3 ] && ! grep -q "(J)I" <<<"$sg"'
ok "sigs: known signature found in libzygisk.so" 'grep -qx "nativeForkAndSpecialize (III\[II\[\[IILjava/lang/String;Ljava/lang/String;\[I\[IZLjava/lang/String;Ljava/lang/String;ZZ\[Ljava/lang/String;\[Ljava/lang/String;ZZZ)I known" <<<"$sg" && grep -qx "nativeForkSystemServer (II\[II\[\[IJJ)I known" <<<"$sg"'
ok "sigs: a layout the table lacks is none" 'grep -q "^nativeSpecializeAppProcess (.*\[J\[J)V none$" <<<"$sg"'
ok "sigs: reads the framework given, no properties" 'grep -qx /fw.jar "$T/dexdump.args" && [ ! -s "$T/getprop.log" ]'
cp "$SCRIPT" "$T/m/diagnostics.sh"; rm -rf "$T/x"; arc=$($SH "$T/m/diagnostics.sh" export); mkdir -p "$T/x" && tar -xzf "$arc" -C "$T/x"
ok "report carries the signatures" '[ "$(wc -l < "$(echo "$T"/x/report-*/zygote-sigs.txt)")" = 3 ]'
rm -f "$T/bin/dexdump"
ok "sigs: no dexdump on the device is said, not guessed" '[ "$($SH "$T/m/diagnostics.sh" sigs)" = "dexdump: none" ] && ! $SH "$T/m/diagnostics.sh" sigs >/dev/null'

# Boot guard: two KriZygisk boots in a row that never complete put the next boot in safe mode.
rm -rf "$T/kz"; mkdir -p "$T/mp"
printf 'id=krizygisk\nname=KriZygisk\nversion=v2.7\ndescription=[🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote 64-bit ✅]\n' > "$T/mp/module.prop"
printf 'description=x\nmonitor_status=tracing\nzygote_64_status=injected\ndaemon_64_status=running\n' > "$T/work/module.prop"
printf 'anonymous_memory=1\n' > "$T/work/config.prop"
export KZ_MODULE_PROP="$T/mp/module.prop"
boot() { echo "$1" > "$T/boot_id"; run capture; if run guard; then echo safe; else echo normal; fi; }
ok "boot 1 normal" '[ "$(boot b1)" = normal ]'
ok "boot 2 normal (1 failed)" '[ "$(boot b2)" = normal ] && grep -qx "failed=1" "$D/boot.state"'
for f in modules.status monitor_mode kernel_hiding.status watcher.status launch.status crash_protection.status; do echo stale=1 > "$T/work/$f"; done
ok "boot 3 safe after 2 failed boots" '[ "$(boot b3)" = safe ] && [ -f "$T/kz/safe_mode" ] && run safe-now'
ok "KZB-02 safe boot drops the previous boot's status, keeps the canary evidence" '[ -z "$(cd "$T/work" && ls modules.status monitor_mode kernel_hiding.status watcher.status launch.status 2>/dev/null)" ] && grep -qx stale=1 "$T/work/crash_protection.status"'
ok "guard status says safe" 'grep -qx "state=safe" "$T/work/boot_guard.status" && grep -qx "failed_boots=2" "$T/work/boot_guard.status"'
ok "card says safe mode and names Monitor" 'grep -q "^description=\[🟠 KriZygisk · 🛰️ Monitor ⏸ · 🛟 Safe mode: 2 boots did not complete\]$" "$T/mp/module.prop" && grep -qx "version=v2.7" "$T/mp/module.prop"'
ok "runtime status says stopped" 'grep -qx monitor_status=stopped "$T/work/module.prop" && grep -qx zygote_64_status=not_injected "$T/work/module.prop" && grep -qx daemon_64_status=stopped "$T/work/module.prop"'
ok "failed boots kept as evidence" 'grep -qx "completed=0" "$D/prev_boot/summary.txt"'
st
ok "status explains safe mode, as an error" 'flat "$out" | grep -q "Safe mode: Zygisk is off after 2 boots in a row did not complete" && grep -qx "Result: error" <<<"$out" && [ "$rc" = 1 ] && ! grep -q "^+ loaded\\|^+ Zygote caught" <<<"$out"'
run boot-completed
ok "safe mode is sticky across a completed boot" '[ "$(boot b4)" = safe ]'
run boot-completed
ok "safe boots that fail do not count" 'echo b5 > "$T/boot_id"; run capture; grep -qx "failed=0" "$D/boot.state"'
ok "later stages see safe mode only in this boot" 'run guard; run safe-now && echo b6 > "$T/boot_id" && ! run safe-now'
msg=$(run guard-clear)
ok "clear leaves safe mode" '[ ! -f "$T/kz/safe_mode" ] && grep -q "starts again after the next reboot" <<<"$msg" && grep -qx "state=armed" "$T/work/boot_guard.status"'
ok "after clear the next boot is normal" '[ "$(boot b7)" = normal ]'
run boot-completed
ok "a completed boot resets the count" '[ "$(boot b8)" = normal ] && grep -qx "failed=0" "$D/boot.state"'
printf 'boot_guard=0\n' > "$T/work/config.prop"
boot b9 >/dev/null; boot b10 >/dev/null
ok "boot_guard=0 never enters safe mode" '[ "$(boot b11)" = normal ] && grep -qx "failed=3" "$D/boot.state"'

# Another Zygisk next to KriZygisk: that boot runs without KriZygisk, counts as no failed boot,
# and the other module is never touched. Zygisk modules (zygisk/*.so) are not providers.
printf 'anonymous_memory=1\n' > "$T/work/config.prop"
run boot-completed; boot r0 >/dev/null; run boot-completed
mkdir -p "$T/mods/rezy" "$T/mods/odd/bin" "$T/mods/offp"
printf 'id=rezygisk\nname=ReZygisk\n' > "$T/mods/rezy/module.prop"
printf 'id=rezygisk\n' > "$T/mods/offp/module.prop"; : > "$T/mods/offp/disable"
ok "rival boot runs without KriZygisk" '[ "$(boot r1)" = safe ] && run safe-now && grep -qx "state=rival" "$T/work/boot_guard.status" && grep -qx "rival=rezy" "$T/work/boot_guard.status"'
ok "rival is not a failed boot" 'grep -qx "active=0" "$D/boot.state" && grep -qx "failed=0" "$D/boot.state" && [ ! -f "$T/kz/safe_mode" ]'
ok "card names the other Zygisk" 'grep -q "^description=\[🟠 KriZygisk · 🛰️ Monitor ⏸ · ⛔ Not started: another Zygisk (rezy)\]$" "$T/mp/module.prop"'
ok "the other module is untouched" '[ ! -e "$T/mods/rezy/disable" ] && [ "$(cat "$T/mods/rezy/module.prop")" = "$(printf "id=rezygisk\nname=ReZygisk")" ]'
st
ok "status explains the rival, as an error" 'flat "$out" | grep -q "Not started: rezy is on too. Keep one Zygisk." && grep -qx "Result: error" <<<"$out"'
rm -rf "$T/mods/rezy"; : > "$T/mods/odd/bin/zygiskd64"
ok "an unknown module with a Zygisk daemon is a provider" '[ "$(boot r2)" = safe ] && grep -qx "rival=odd" "$T/work/boot_guard.status"'
rm -rf "$T/mods/odd"
ok "no rival: back to normal, rival cleared" '[ "$(boot r3)" = normal ] && grep -qx "state=armed" "$T/work/boot_guard.status" && grep -qx "rival=" "$T/work/boot_guard.status"'
mkdir -p "$T/mods/znsu"; printf 'id=zygisknextsu\n' > "$T/mods/znsu/module.prop"
ok "KZB-03 zygisknextsu without binaries is a rival" '[ "$(boot r3a)" = safe ] && grep -qx "rival=znsu" "$T/work/boot_guard.status"'
rm -rf "$T/mods/znsu"; mkdir -p "$T/mods/crlf"; printf 'id=ReZygisk\r\n' > "$T/mods/crlf/module.prop"
ok "KZB-03 id in capitals with a CRLF line end is a rival" '[ "$(boot r3b)" = safe ] && grep -qx "rival=crlf" "$T/work/boot_guard.status"'
rm -rf "$T/mods/crlf"; mkdir -p "$T/mods/odd2/lib/arm64-v8a"; echo id=whatever > "$T/mods/odd2/module.prop"; : > "$T/mods/odd2/lib/arm64-v8a/libzygisk.so"
ok "KZB-03 a module with lib/<abi>/libzygisk.so is a provider" '[ "$(boot r3c)" = safe ] && grep -qx "rival=odd2" "$T/work/boot_guard.status"'
rm -rf "$T/mods/odd2"
ok "rival gone: normal again" '[ "$(boot r3d)" = normal ]'
run boot-completed
# KriZygisk up to v4.8 had the id zygisksu. If its removal is cancelled in the manager it is no
# rival, only switched off; Zygisk Next under the same id is one, and is not touched.
mkdir -p "$T/mods/zygisksu/bin"; printf 'id=zygisksu\nname=-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸\n' > "$T/mods/zygisksu/module.prop"; : > "$T/mods/zygisksu/bin/kzd64"
ok "an earlier KriZygisk under the old id is no rival, and goes off" '[ "$(boot r3e)" = normal ] && [ -e "$T/mods/zygisksu/disable" ]'
# Its guard, run in the same boot, stands down and writes that verdict into the shared state.
printf 'boot_id=r3e\ncompleted=0\nfailed=0\nactive=0\n' > "$D/boot.state"
ok "its verdict does not stop this one's later stages" '! run safe-now'
ok "... nor when it came first" '! run guard && ! run safe-now'
rm -f "$T/mods/zygisksu/disable"; printf 'id=zygisksu\nname=Zygisk Next\n' > "$T/mods/zygisksu/module.prop"; run boot-completed
ok "Zygisk Next is a rival, untouched" '[ "$(boot r3f)" = safe ] && grep -qx "rival=zygisksu" "$T/work/boot_guard.status" && [ ! -e "$T/mods/zygisksu/disable" ]'
rm -rf "$T/mods/zygisksu"; mkdir -p "$T/ksu"; : > "$T/ksu/.builtin_zygisk"; echo 'x builtin_zygisk x' > "$T/ksud"
ok "SukiSU Ultra's built-in Zygisk is a rival" '[ "$(boot r3g)" = safe ] && grep -qx "rival=sukisu-builtin" "$T/work/boot_guard.status"'
echo 'KernelSU Next' > "$T/ksud"
ok "... its switch left under another KernelSU is not" '[ "$(boot r3h)" = normal ]'
run boot-completed
rm -rf "$T/ksu" "$T/ksud"; mkdir -p "$T/ap"; echo '{"enabled":true}' > "$T/ap/zygisk.json"; echo 'x folkzygisk x' > "$T/apd"
ok "FolkPatch's built-in Zygisk is a rival" '[ "$(boot r3i)" = safe ] && grep -qx "rival=folkpatch-builtin" "$T/work/boot_guard.status"'
echo '{"enabled":false}' > "$T/ap/zygisk.json"
ok "... switched off it is not" '[ "$(boot r3j)" = normal ]'
run boot-completed
rm -rf "$T/ap" "$T/apd"
run boot-completed
printf '#!/bin/sh\necho value=1\n' > "$T/bin/magisk"; chmod +x "$T/bin/magisk"
ok "Magisk built-in Zygisk is a rival" '[ "$(boot r4)" = safe ] && grep -qx "rival=magisk" "$T/work/boot_guard.status"'
run boot-completed
printf '#!/bin/sh\necho value=0\n' > "$T/bin/magisk"
ok "Magisk Zygisk off is no rival" '[ "$(boot r5)" = normal ]'
rm -f "$T/bin/magisk"

# FinaSU knows a Zygisk by the name of its module directory only: a directory with a known name.
N="$T/mods/nekozygisk"; neko() { [ -L "$N/disable" ] && [ -L "$N/remove" ] && [ ! -e "$N/disable" ] && [ ! -e "$N/remove" ]; }
echo 'KernelSU Next' > "$T/ksud"
ok "FinaSU mark: none under another manager" '[ "$(boot f1)" = normal ] && [ ! -e "$N" ]'
run boot-completed; echo 'x /data/adb/ksu/bin/folkzygisk x' > "$T/ksud"
ok "FinaSU mark: set under FinaSU, active, no module.prop" '[ "$(boot f2)" = normal ] && neko && [ ! -e "$N/module.prop" ]'
run boot-completed
ok "FinaSU mark: the next boot keeps it, KriZygisk is no rival of itself" '[ "$(boot f3)" = normal ] && neko && grep -qx "rival=" "$T/work/boot_guard.status"'
run boot-completed; mkdir -p "$T/mods/krizygisk"
for f in disable remove; do : > "$T/mods/krizygisk/$f"; ok "FinaSU mark: follows KriZygisk's $f" '[ -e "$N/$f" ]'; rm "$T/mods/krizygisk/$f"; done
rm -rf "$N"; mkdir "$N"
ok "FinaSU mark: an empty directory made by hand is taken over" '[ "$(boot f4)" = normal ] && neko'
run boot-completed; mkdir -p "$T/mods/rz"; echo id=rezygisk > "$T/mods/rz/module.prop"
ok "FinaSU mark: gone in a boot without KriZygisk" '[ "$(boot f5)" = safe ] && [ ! -e "$N" ]'
rm -rf "$T/mods/rz"
ok "FinaSU mark: back with KriZygisk" '[ "$(boot f6)" = normal ] && neko'
run boot-completed; echo 'KernelSU Next' > "$T/ksud"
ok "FinaSU mark: gone after a move to another manager" '[ "$(boot f7)" = normal ] && [ ! -e "$N" ]'
run boot-completed; echo folkzygisk > "$T/ksud"; mkdir -p "$N/bin"; echo id=nekozygisk > "$N/module.prop"; : > "$N/bin/zygiskd64"
ok "FinaSU mark: a real NekoZygisk is a rival and stays untouched" '[ "$(boot f8)" = safe ] && [ -e "$N/module.prop" ] && [ ! -L "$N/disable" ] && grep -qx "rival=nekozygisk" "$T/work/boot_guard.status"'
rm -rf "$N" "$T/ksud" "$T/mods/krizygisk"; boot f9 >/dev/null; run boot-completed

# A present gate the monitor did not take: the mode row says why (K8 handshake).
healthy; rt tracing zygote_64_status=injected daemon_64_status=running monitor_gate_fallback=protocol; printf "ptrace_init\n" > "$T/work/monitor_mode"; st
ok "gate fallback shown next to the mode" 'grep -q "+ Zygote caught by ptrace_init, exec gate: protocol" <<<"$(flat "$out")"'
# KRILIKD caps (contract C-B): no_node is explained; the kernel row only with a caps file (the
# kernel's shared samples, loader/test/krilikd_caps_host/fixtures).
CF="$HERE/../../../loader/test/krilikd_caps_host/fixtures/caps"
healthy; rt tracing zygote_64_status=injected daemon_64_status=running monitor_gate_fallback=no_node; printf "ptrace_init\n" > "$T/work/monitor_mode"
KZ_CAPS="$CF/current.txt" st
ok "CAPS1 no_node explained next to the mode" 'grep -q "+ Zygote caught by ptrace_init, exec gate: no_node (kernel built with the gate, no device node)" <<<"$(flat "$out")"'
ok "CAPS2 kernel row: contract and EXECGATE yes" 'grep -q -- "- Kernel KRILIKD caps contract 1, EXECGATE yes" <<<"$(flat "$out")"'
KZ_CAPS="$CF/older.txt" st
ok "CAPS3 a kernel without the gate: EXECGATE no" 'grep -q -- "- Kernel KRILIKD caps contract 1, EXECGATE no" <<<"$(flat "$out")"'
KZ_CAPS="$CF/broken.txt" st
ok "CAPS4 a broken contract is not repeated" 'grep -q -- "- Kernel KRILIKD caps contract ?, EXECGATE no" <<<"$(flat "$out")"'
KZ_CAPS="$T/no-caps" st
ok "CAPS5 no caps file: no kernel row" '! grep -q "KRILIKD caps" <<<"$out"'
rm -rf "$T/x"; arc=$(KZ_CAPS="$CF/current.txt" run export); mkdir -p "$T/x" && tar -xzf "$arc" -C "$T/x"
ok "CAPS7 report export: the whole caps file and the stack" 'grep -qx "stack_id=k-0123456789ab" "$T/x"/report-*/krilikd.txt && grep -q "^owner.unmount=" "$T/x"/report-*/krilikd.txt'
ok "CAPS6 report export: the kernel line in system.txt" 'grep -qx "kernel: KRILIKD caps contract 1, EXECGATE yes" "$T/x"/report-*/system.txt'
ok "ROM1 report export: ColorOS skin, build and device in system.txt" 'grep -qx "rom=fake-ro.build.version.oplusrom.display build=fake-ro.build.display.id device=fake-ro.product.brand/fake-ro.product.model" "$T/x"/report-*/system.txt'
rm -rf "$T/x" "$arc"

# Exec gate kernel module (K6, KRILIKD-kernel docs/EXEC_GATE_LKM.md): loaded only from a file
# the user put in place, once per boot, never next to an existing gate, never after a boot
# that loaded it and did not complete. uname/insmod/sleep are stubs; the device node and
# /sys/module are files the stubs create.
L="$T/kz/exec_gate"; G="$T/dev_gate"; SM="$T/sysmod"
export KZ_GATE_DEV="$G" KZ_SYS_MODULE="$SM"
mkdir -p "$SM"
printf '#!/bin/sh\ncat "%s/uname_r"\n' "$T" > "$T/bin/uname"
# insmod: appends its argument to insmod.log; fails with the text of $T/insmod_err if present,
# else "loads": creates /sys/module/krilikd_exec_gate and, unless $T/insmod_nodev, the node.
printf '#!/bin/sh\necho "$1" >> "%s/insmod.log"\n[ -f "%s/insmod_err" ] && { cat "%s/insmod_err" >&2; exit 1; }\nmkdir -p "%s/krilikd_exec_gate"\n[ -f "%s/insmod_nodev" ] || : > "%s"\nexit 0\n' \
  "$T" "$T" "$T" "$SM" "$T" "$G" > "$T/bin/insmod"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sleep"
chmod +x "$T/bin/uname" "$T/bin/insmod" "$T/bin/sleep"
echo "6.1.99-android14-11-g0123abcd" > "$T/uname_r"
lres() { cat "$T/work/exec_gate_lkm"; }
ins() { cat "$T/insmod.log" 2>/dev/null | wc -l | tr -d ' '; }
reset_lkm() { rm -rf "$L" "$SM/krilikd_exec_gate" "$G" "$T/insmod.log" "$T/insmod_err" "$T/insmod_nodev" "$T/work/exec_gate_lkm"; }
# lk: what post-fs-data does (capture, then guard, which loads the module in a boot that runs
# KriZygisk). boot_guard=0 keeps the boots below that never complete from turning on safe mode.
lk() { run capture; if run guard; then echo "guard: unexpected safe boot" >&2; fi; }
rm -f "$T/kz/safe_mode"; printf 'boot_guard=0\n' > "$T/work/config.prop"
reset_lkm; echo k1 > "$T/boot_id"
lk
ok "lkm: nothing without the user's folder" '[ ! -e "$T/work/exec_gate_lkm" ] && [ "$(ins)" = 0 ]'
mkdir -p "$L"; lk
ok "lkm: folder without the KMI's file is missing" '[ "$(lres)" = "missing android14-6.1" ] && [ "$(ins)" = 0 ]'
: > "$L/krilikd_exec_gate-android15-6.6.ko"; lk
ok "lkm: another KMI's file is not taken" '[ "$(lres)" = "missing android14-6.1" ] && [ "$(ins)" = 0 ]'
: > "$L/krilikd_exec_gate-android14-6.1.ko"
printf 'boot_guard=0\nexec_gate=off\n' > "$T/work/config.prop"; lk
ok "lkm: exec_gate=off keeps it out" '[ "$(lres)" = off ] && [ "$(ins)" = 0 ]'
printf 'boot_guard=0\n' > "$T/work/config.prop"; : > "$G"; lk
ok "lkm: a gate already there (built in) is left alone" '[ "$(lres)" = builtin ] && [ "$(ins)" = 0 ]'
rm -f "$G"; echo "4.19.157-perf+" > "$T/uname_r"; lk
ok "lkm: a kernel that is not GKI is unknown_kmi" '[ "$(lres)" = unknown_kmi ] && [ "$(ins)" = 0 ]'
echo "6.1.99-android14-11-g0123abcd" > "$T/uname_r"
printf 'insmod: failed to load %s: Exec format error\nsecond line\n' x > "$T/insmod_err"; lk
ok "lkm: insmod error is the reason, pending dropped" '[ "$(lres)" = "failed android14-6.1: insmod: failed to load x: Exec format error second line" ] && [ ! -f "$L/pending" ] && [ "$(ins)" = 1 ]'
rm -f "$T/insmod_err"; lk
ok "lkm: loads the KMI's file and waits for the node" '[ "$(lres)" = "loaded android14-6.1" ] && grep -qx "$L/krilikd_exec_gate-android14-6.1.ko" "$T/insmod.log" && [ "$(cat "$L/pending")" = k1 ]'
lk
ok "lkm: at most once per boot" '[ "$(lres)" = "loaded android14-6.1" ] && [ "$(ins)" = 2 ]'
# The boot that loaded it completes: pending goes, the next boot loads again.
run boot-completed
ok "lkm: boot-completed drops pending" '[ ! -f "$L/pending" ]'
rm -rf "$SM/krilikd_exec_gate" "$G"; echo k2 > "$T/boot_id"; lk
ok "lkm: next boot loads again" '[ "$(lres)" = "loaded android14-6.1" ] && [ "$(ins)" = 3 ]'
# Boot k2 never completes: the next boot does not load it and says so.
rm -rf "$SM/krilikd_exec_gate" "$G"; echo k3 > "$T/boot_id"; lk
ok "lkm: after a boot that loaded it and did not complete: blocked" '[ "$(lres)" = blocked ] && [ -f "$L/blocked" ] && [ ! -f "$L/pending" ] && [ "$(ins)" = 3 ]'
echo k4 > "$T/boot_id"; lk
ok "lkm: blocked stays until the user removes it" '[ "$(lres)" = blocked ] && [ "$(ins)" = 3 ]'
rm -f "$L/blocked"; : > "$T/insmod_nodev"; echo k5 > "$T/boot_id"; lk
ok "lkm: loaded without a device node is no_device" '[ "$(lres)" = "no_device android14-6.1" ] && [ "$(ins)" = 4 ]'
healthy; rt tracing zygote_64_status=injected daemon_64_status=running; printf "exec_gate\n" > "$T/work/monitor_mode"; echo "loaded android14-6.1" > "$T/work/exec_gate_lkm"; st
ok "lkm: Action shows the module next to the mode" 'grep -q "+ Zygote caught by exec_gate, LKM: loaded android14-6.1" <<<"$(flat "$out")"'
echo k6 > "$T/boot_id"; run capture
ok "lkm: a new boot drops the last boot's module status" '[ ! -e "$T/work/exec_gate_lkm" ]'
echo "missing android14-6.1" > "$T/work/exec_gate_lkm"; run capture
ok "lkm: the same boot keeps it" '[ -e "$T/work/exec_gate_lkm" ]'
ok "lkm: diagnostics export carries the module status" 'p=$(run export) && tar -tzf "$p" | grep -q "/exec_gate_lkm$"'
pf="$HERE/../../src/post-fs-data.sh"
ok "lkm: post-fs-data runs the guard before the monitor" '[ "$(grep -n "diagnostics.sh\" boot" "$pf" | cut -d: -f1)" -lt "$(grep -n "stage post-fs-data" "$pf" | cut -d: -f1)" ]'
# Not in a boot that runs without KriZygisk: safe mode, or another Zygisk.
reset_lkm; mkdir -p "$L"; : > "$L/krilikd_exec_gate-android14-6.1.ko"
echo k7 > "$T/boot_id"; echo "failed_boots=2" > "$T/kz/safe_mode"; run capture; run guard
ok "lkm: safe mode does not load it" '[ "$(ins)" = 0 ] && [ ! -e "$T/work/exec_gate_lkm" ]'
rm -f "$T/kz/safe_mode"; mkdir -p "$T/mods/rz"; echo id=rezygisk > "$T/mods/rz/module.prop"
echo k8 > "$T/boot_id"; run capture; run guard
ok "lkm: another Zygisk does not load it" '[ "$(ins)" = 0 ] && [ ! -e "$T/work/exec_gate_lkm" ]'
rm -rf "$T/mods/rz"; echo k9 > "$T/boot_id"; lk
ok "lkm: the next normal boot loads it" '[ "$(lres)" = "loaded android14-6.1" ] && [ "$(ins)" = 1 ]'
ok "lkm: boot-completed clears pending" 'grep -q "rm -f \"\$DIAG_ROOT/exec_gate/pending\"" "${SCRIPT%/*}/bootlib.sh"'

rm -f "$T/work/monitor_mode" "$T/work/config.prop"; reset_lkm; rm -f "$T/bin/uname" "$T/bin/insmod" "$T/bin/sleep"
unset KZ_GATE_DEV KZ_SYS_MODULE

# Status contract: with the exec gate monitor_status stays "tracing", so readers (ASB) need
# monitor_mode to tell how Zygote is caught; every value the monitor writes is documented.
MON="$HERE/../../../loader/src/ptracer/monitor_impl.cpp"
modes=$(grep -oE '"(exec_gate|ptrace_init[a-z_]*)"' "$MON" | tr -d '"' | sort -u)
ok "monitor writes the four known modes" '[ "$(printf "%s\n" $modes | wc -l)" = 4 ]'
for m in $modes; do
  for doc in "$HERE/../../../README.md" "$HERE/../../../docs/README.ru.md"; do
    ok "contract documents monitor_mode $m in ${doc##*/}" 'grep -q "^| \`monitor_mode\` |.*\`$m\`" "$doc"'
  done
done

# monitor_gate_fallback: every reason the monitor writes is documented.
fbs=$(grep -oE 'gate_fallback_ = (fallback \? fallback : )?"[a-z]+"|const char \*fallback = .*"[a-z]+"' "$MON" | grep -oE '"[a-z]+"' | tr -d '"' | sort -u)
ok "monitor writes three gate fallback reasons" '[ "$(printf "%s\n" $fbs | tr "\n" " ")" = "open protocol refused " ]'
for r in $fbs; do
  for doc in "$HERE/../../../README.md" "$HERE/../../../docs/README.ru.md"; do
    ok "contract documents monitor_gate_fallback=$r in ${doc##*/}" 'grep -q "^| \`module.prop\` |.*monitor_gate_fallback.*\`$r\`" "$doc"'
  done
done

# launch.status (K13): every key the daemon writes is in the contract row.
SET="$HERE/../../../loader/src/daemon/settings.c"
lks=$(grep -oE '\\n[a-z0-9_]+=%u' "$SET" | sed 's/^..//; s/=.*//' | sort -u)
ok "daemon writes five launch.status keys" '[ "$(printf "%s\n" $lks | wc -l)" = 5 ]'
for k in $lks; do
  for doc in "$HERE/../../../README.md" "$HERE/../../../docs/README.ru.md"; do
    ok "contract documents launch.status $k in ${doc##*/}" 'grep -q "^| \`launch.status\` |.*\`$k\`" "$doc"'
  done
done

# v4.2: the keys zygiskd.c adds (requests, status writes, skip-map samples and publishes) too.
ZD="$HERE/../../../loader/src/daemon/zygiskd.c"
zks=$(grep -oE '\\n[a-z0-9_]+=%u' "$ZD" | sed 's/^..//; s/=.*//' | sort -u)
ok "daemon appends skipped_samples and skip_publish_total to launch.status" 'printf "%s\n" $zks | grep -qx skipped_samples && printf "%s\n" $zks | grep -qx skip_publish_total'
for k in $zks; do
  for doc in "$HERE/../../../README.md" "$HERE/../../../docs/README.ru.md"; do
    ok "contract documents launch.status $k in ${doc##*/}" 'grep -q "^| \`launch.status\` |.*\`$k\`" "$doc"'
  done
done

# K22: status.json - one valid JSON document of the status files, printed and kept.
printf 'schema=1\nsamples=9\nwindow=9\nmedian_us=800\np90_us=2100\nmax_us=2500\n' > "$T/work/launch.status"
printf 'schema=1\nreporter=app\nmodule=modA|loaded\nmodule=bad"mod\\x|no_entry\n' > "$T/work/modules.status"
printf 'exec_gate\n' > "$T/work/monitor_mode"
echo "failed android14-6.1: insmod: a=b" > "$T/work/exec_gate_lkm"
js=$(run json)
# jq_ a/b/c: the value at that path of the JSON in $js (lists printed as Python lists).
jq_() { python3 -c 'import json,sys
d=json.loads(sys.argv[1])
for k in sys.argv[2].split("/"): d=d[k]
print(d)' "$js" "$1"; }
ok "J1 json parses: schema 1, this boot's id" '[ "$(jq_ schema)" = 1 ] && [ "$(jq_ boot_id)" = "$(cat "$T/boot_id")" ]'
ok "J1 kept as status.json, same text" '[ "$(cat "$T/work/status.json")" = "$js" ] && [ ! -e "$T/work/status.json.tmp" ]'
ok "J2 launch.status numbers" '[ "$(jq_ files/launch.status/p90_us)" = 2100 ] && [ "$(jq_ files/launch.status/schema)" = 1 ]'
ok "J2 module lines are an array, quotes and backslashes dropped" '[ "$(jq_ files/modules.status/module)" = "['"'"'modA|loaded'"'"', '"'"'badmodx|no_entry'"'"']" ]'
ok "J2 monitor_mode as mode, files carry their time" '[ "$(jq_ files/monitor_mode/mode)" = exec_gate ] && [ "$(jq_ files/module.prop/_mtime)" -gt 0 ]'
ok "J2 exec_gate_lkm as state, a '=' in it kept" '[ "$(jq_ files/exec_gate_lkm/state)" = "failed android14-6.1: insmod: a=b" ]'
# Android's tr is toybox: no range between two escapes, its "-" is a character of its own to drop.
ok "J4 no tr range between escapes in the scripts" '! grep -nE "tr .*\\\\[0-7]{3}-" "$HERE"/../../src/*.sh'
printf 'device_kernel=6.12.69-android16-6-g68\nx=a\002b\rc\033d\te\n' > "$T/work/dash.status"
printf 'schema=1\nseen=tombstone_00|1|2\nseen=tombstone_01|3|4\n' > "$T/work/seen.status"
js=$(run json); rm "$T/work/dash.status" "$T/work/seen.status"
ok "J4 dashes stay, control characters go" '[ "$(jq_ files/dash.status/device_kernel)" = 6.12.69-android16-6-g68 ] && [ "$(jq_ files/dash.status/x)" = abcde ]'
ok "J5 every seen= line is kept" '[ "$(jq_ files/seen.status/seen)" = "['"'"'tombstone_00|1|2'"'"', '"'"'tombstone_01|3|4'"'"']" ]'
ok "J3 export carries status.json" 'p=$(run export) && tar -xzOf "$p" --wildcards "*/status.json" | python3 -c "import json,sys; json.load(sys.stdin)"'

# Per-app scope (scope.prop / scope.auto): merged lines, atomic replace, ids compared exactly.
W="$T/work"; sc() { run scope "$@"; }
rm -f "$W/scope.prop" "$W/scope.auto"
sc scope.prop a.b set +10123,+1000; sc scope.prop axb set -5
ok "SC1 set writes one line per module" '[ "$(cat "$W/scope.prop")" = "$(printf "a.b=+10123,+1000\naxb=-5")" ]'
sc scope.prop a.b add +1000; sc scope.prop a.b add -7
ok "SC2 add keeps other modules and drops duplicates" 'grep -qx "a.b=+10123,+1000,-7" "$W/scope.prop" && grep -qx "axb=-5" "$W/scope.prop"'
sc scope.prop a.b del +10123
ok "SC3 del removes one token, a dot is not a wildcard" 'grep -qx "a.b=+1000,-7" "$W/scope.prop" && grep -qx "axb=-5" "$W/scope.prop"'
sc scope.prop axb del -5
ok "SC4 the last token removes the line" '! grep -q "^axb=" "$W/scope.prop" && [ ! -e "$W/scope.prop.tmp" ]'
ok "SC5 bad file, id or token refused" '! sc other a set +1 && ! sc scope.prop "a;b" set +1 && ! sc scope.prop a set "+1;x" && ! sc scope.prop "" set +1 && [ ! -e "$W/other" ]'
sc scope.prop a.b set ''
ok "SC6 set with nothing clears the module" '! grep -q "^a.b=" "$W/scope.prop"'
# events.log: one line per event, over 32 KB only the last 16 KB stay (whole lines).
rm -f "$W/events.log"; run ev hello world
ok "EV1 event line" 'grep -qE "^[0-9]+ hello world$" "$W/events.log"'
i=0; while [ $i -lt 700 ]; do printf '1700000000 %050d\n' $i; i=$((i+1)); done >> "$W/events.log"; run ev last
ok "EV2 trimmed to 16 KB, whole lines, newest kept" '[ "$(wc -c < "$W/events.log")" -le 16384 ] && tail -n 1 "$W/events.log" | grep -qE "^[0-9]+ last$" && ! grep -qvE "^[0-9]+ " "$W/events.log"'

# modscan (guard, a boot that runs KriZygisk): trial runs (canary) and integrity.
echo arm64-v8a > "$T/props/ro.product.cpu.abi"
zm() { mkdir -p "$T/mods/$1/zygisk"; printf 'id=%s\nversionCode=%s\n' "$1" "$2" > "$T/mods/$1/module.prop"; printf '%s' "$3" > "$T/mods/$1/zygisk/arm64-v8a.so"; }
mb=0; mboot() { mb=$((mb+1)); echo "m$mb" > "$T/boot_id"; run capture; run guard && echo "guard: unexpected safe boot" >&2; true; }
evn() { grep -c " $1$" "$W/events.log"; }
rm -f "$W/scope.auto" "$W/known_modules" "$W/module_hashes" "$W/events.log" "$T/kz/safe_mode"
printf 'boot_guard=0\ncanary=1\n' > "$W/config.prop"; printf 'schema=1\nenabled=1\n' > "$W/crash_protection.status"
zm mz 1 one; mboot
ok "MS1 first run: known, hashed (with ctime and size), no trial" 'grep -qx mz "$W/known_modules" && grep -q "^mz 1 [0-9a-f]\{64\} .* 3$" "$W/module_hashes" && [ ! -e "$W/scope.auto" ] && [ ! -e "$W/canary" ]'
zm nw 3 new; mboot
ok "MS2 a new module runs without system_server once" 'grep -qx "nw=-1000" "$W/scope.auto" && grep -qx nw "$W/canary" && [ "$(evn "canary_start nw")" = 1 ] && grep -qx nw "$W/known_modules"'
mboot
ok "MS3 next boot promotes it" '! grep -q "^nw=" "$W/scope.auto" && [ ! -e "$W/canary" ] && [ "$(evn "canary_pass nw")" = 1 ] && [ "$(evn "canary_start nw")" = 1 ]'
zm n2 1 x; mboot; printf 'schema=1\nenabled=1\nsuspended=n2\n' > "$W/crash_protection.status"; mboot
ok "MS4 suspended by crash protection: held" 'grep -qx "n2=-1000" "$W/scope.auto" && [ "$(evn "canary_hold n2")" = 1 ] && [ ! -e "$W/canary" ]'
run allow n2
ok "MS5 allow lifts the hold" '! grep -q "^n2=" "$W/scope.auto" && [ "$(evn "allow n2")" = 1 ]'
printf 'schema=1\nenabled=1\n' > "$W/crash_protection.status"
sed -i 's/canary=1/canary=0/' "$W/config.prop"; zm n3 1 y; mboot
ok "MS6 canary off: a new module is only recorded" '! grep -q "^n3=" "$W/scope.auto" && grep -qx n3 "$W/known_modules"'
printf 'two' > "$T/mods/mz/zygisk/arm64-v8a.so"; mboot; mboot
ok "MS7 same versionCode, other .so: blocked once" 'grep -qx "mz=+0" "$W/scope.auto" && [ "$(evn "integrity_block mz")" = 1 ]'
run allow mz; mboot
ok "MS8 allow: unblocked, new hash recorded, no new block" '! grep -q "^mz=" "$W/scope.auto" && [ "$(grep "^mz " "$W/module_hashes" | cut -d" " -f3)" = "$(printf two | sha256sum | cut -c1-64)" ] && [ "$(evn "integrity_block mz")" = 1 ]'
zm mz 2 three; mboot
ok "MS9 a new versionCode updates silently" '! grep -q "^mz=" "$W/scope.auto" && grep -q "^mz 2 " "$W/module_hashes" && [ "$(evn "integrity_block mz")" = 1 ]'
rm -rf "$T/mods/mz" "$T/mods/nw" "$T/mods/n2" "$T/mods/n3"
# KZ40-1: the blocking post-fs-data path ("boot") runs few external commands; sha256sum only for
# a .so whose ctime or size changed. Every command below is a logging wrapper on PATH.
J="$T/journal"; PB="$T/pbin"; mkdir -p "$PB"
for c in ls grep sed awk cat cut sha256sum stat head tr wc mkdir chmod rm mv cp date find getprop; do
  r=$(PATH="$T/bin:$PATH" command -v "$c")
  printf '#!/bin/sh\necho %s >> "%s"\nexec "%s" "$@"\n' "$c" "$J" "$r" > "$PB/$c"; chmod +x "$PB/$c"
done
rm -f "$W/module_hashes" "$W/known_modules" "$W/scope.auto" "$W/events.log"
i=1; while [ $i -le 20 ]; do
  mkdir -p "$T/mods/q$i"; printf 'id=q%s\nversionCode=1\nname=Q %s\n' $i $i > "$T/mods/q$i/module.prop"
  [ $i -le 5 ] && { mkdir -p "$T/mods/q$i/zygisk"; printf 'lib%02d' $i > "$T/mods/q$i/zygisk/arm64-v8a.so"; }
  i=$((i+1))
done
pboot() { echo "$1" > "$T/boot_id"; : > "$J"; PATH="$PB:$PATH" run boot && r=0 || r=$?; echo $r > "$T/boot_rc"; PATH="$PB:$PATH" run boot-completed; }
nj() { grep -cx "$1" "$J"; }
pboot p1
ok "PB1 first boot hashes the 5 Zygisk modules, guard says normal" '[ "$(nj sha256sum)" = 5 ] && [ "$(cat "$T/boot_rc")" = 1 ] && [ "$(grep -c "^q[1-5] 1 [0-9a-f]\{64\} 20.* 5$" "$W/module_hashes")" = 5 ]'
pboot p2
ok "PB2 second boot: no sha256sum, at most 20 external commands" '[ "$(nj sha256sum)" = 0 ] && [ "$(wc -l < "$J")" -le 20 ]'
ok "PB2 no magisk on a KernelSU-like PATH: never asked" '! grep -qx magisk "$J"'
cp -p "$T/mods/q3/zygisk/arm64-v8a.so" "$T/ref.so"; sleep 1
printf 'LIB03' > "$T/mods/q3/zygisk/arm64-v8a.so"; touch -r "$T/ref.so" "$T/mods/q3/zygisk/arm64-v8a.so"
pboot p3
ok "PB3 a copy with its mtime set back: exactly one sha256sum, blocked at the same versionCode" '[ "$(nj sha256sum)" = 1 ] && grep -qx "q3=+0" "$W/scope.auto" && [ "$(evn "integrity_block q3")" = 1 ]'
run allow q3; sed -i 's/^\(q[12] 1 [0-9a-f]*\) .*/\1/' "$W/module_hashes"; pboot p4
ok "PB4 lines without ctime (before v4.0) are hashed once, then cached" '[ "$(nj sha256sum)" = 3 ] && ! grep -q "^q3=" "$W/scope.auto" && [ "$(grep -c "^q[1-5] 1 [0-9a-f]\{64\} 20.* 5$" "$W/module_hashes")" = 5 ]'
pboot p5
ok "PB5 then cached again" '[ "$(nj sha256sum)" = 0 ]'
printf '#!/bin/sh\necho stat >> "%s"\nexit 1\n' "$J" > "$PB/stat"; pboot p6
ok "PB6 without a working stat every module is hashed, nothing blocked" '[ "$(nj sha256sum)" = 5 ] && [ "$(evn "integrity_block q3")" = 1 ]'
rm -f "$PB/stat"; printf '#!/bin/sh\necho magisk >> "%s"\necho value=0\n' "$J" > "$PB/magisk"; chmod +x "$PB/magisk"; pboot p7
ok "PB7 with a magisk binary it is asked once" '[ "$(nj magisk)" = 1 ] && [ "$(cat "$T/boot_rc")" = 1 ]'
rm -rf "$PB" "$J" "$T/mods"/q*; rm -f "$T/props/ro.product.cpu.abi" "$W/config.prop"

# Boot timeline: post-fs-data resets it, each stage appends PHASE=uptime, with builtins only.
echo "7.25 1.00" > "$T/up"; export KZ_UPTIME="$T/up"
echo stale=1 > "$W/boot_timeline.status"; echo tl1 > "$T/boot_id"; run boot >/dev/null 2>&1 || :
ok "TL1 boot resets the timeline: pfd_start then pfd_end" '[ "$(cat "$W/boot_timeline.status")" = "$(printf "pfd_start=7.25\npfd_end=7.25")" ]'
echo "9.50 1.00" > "$T/up"; run service >/dev/null 2>&1 || :
echo "21.04 3.00" > "$T/up"; run boot-completed
ok "TL2 service and boot-completed append in order" '[ "$(cat "$W/boot_timeline.status")" = "$(printf "pfd_start=7.25\npfd_end=7.25\nservice_start=9.50\nboot_completed=21.04")" ]'
echo other > "$T/boot_id"; run boot-completed; echo tl1 > "$T/boot_id"
ok "TL3 boot-completed of another boot does not append" '[ "$(grep -c boot_completed "$W/boot_timeline.status")" = 1 ]'
healthy; printf 'pfd_start=7.25\npfd_end=7.37\nboot_completed=21.04\n' > "$W/boot_timeline.status"
echo monitor_zygote_injected_ms=12345 >> "$W/module.prop"; st
ok "TL4 Action: post-fs-data duration, Zygote and completion times" 'grep -q " Boot post-fs-data 120 ms, Zygote 12.3 s, completed 21.0 s " <<<"$(flat "$out")"'
printf 'schema=1\nsamples=32\nwindow=32\nmedian_us=850\np90_us=2100\nmax_us=2500\nipc_total=90\nstatus_writes=4\nskipped_samples=3\nskip_publish_total=1\n' > "$W/launch.status"; st
ok "LS1 Action: launch median and starts without a daemon request" 'grep -q " App starts median 850 µs, 3 of 32 samples without a daemon request" <<<"$(flat "$out")"'
rm -f "$W/launch.status"; st
ok "LS2 no launch.status: no row" '! grep -q "App starts" <<<"$(flat "$out")"'
ok "TL5 json carries the timeline" 'run json | grep -q "\"boot_timeline.status\":{\"_mtime\":[0-9]*,\"pfd_start\":\"7.25\""'
rm -f "$W/boot_timeline.status"; unset KZ_UPTIME

# The late boot stages read the boot state through bootlib.sh in their own shell: no "sh" fork
# and no external command at all, in every shell an Android root manager may run them with.
M="$T/lm"; PB="$T/pbin"; J="$T/journal"; mkdir -p "$M" "$PB"
for f in post-mount.sh service.sh bootlib.sh; do cp "${SCRIPT%/*}/$f" "$M/"; done
for c in sh ls grep sed awk cat cut stat head tr wc mkdir chmod rm mv cp date find getprop; do
  r=$(command -v "$c") || continue
  printf '#!/bin/sh\necho %s >> "%s"\nexec "%s" "$@"\n' "$c" "$J" "$r" > "$PB/$c"; chmod +x "$PB/$c"
done
echo "3.50 1.00" > "$T/up"; echo lb > "$T/boot_id"
for s in "busybox ash" mksh dash; do
  command -v ${s%% *} >/dev/null || { echo "skip: $s not installed"; continue; }
  for st in 0 1; do
    printf 'boot_id=lb\ncompleted=0\nfailed=0\nactive=%s\n' $st > "$D/boot.state"
    for e in post-mount.sh service.sh; do
      true > "$J"; true > "$W/boot_timeline.status"
      KZ_UPTIME="$T/up" KSU=1 PATH="$PB:$PATH" $s "$M/$e"; rc=$?
      ok "LB $s $e active=$st: exit 0, no external command" '[ "$rc" = 0 ] && [ ! -s "$J" ]'
    done
    ok "LB $s service.sh active=$st appends service_start" '[ "$(cat "$W/boot_timeline.status")" = service_start=3.50 ]'
  done
done
# Safe mode is still seen: post-mount stops before the monitor binary, a normal boot reaches it.
mkdir -p "$M/bin"; printf '#!/bin/sh\necho "$*" > "%s/lb_calls"\n' "$T" > "$M/bin/kzmon64"; chmod +x "$M/bin/kzmon64"
printf 'boot_id=lb\ncompleted=0\nfailed=2\nactive=0\nowner=krizygisk\n' > "$D/boot.state"; rm -f "$T/lb_calls"; $SH "$M/post-mount.sh"
ok "LB safe mode: post-mount does not start the monitor" '[ ! -e "$T/lb_calls" ]'
printf 'boot_id=lb\ncompleted=0\nfailed=0\nactive=1\n' > "$D/boot.state"; $SH "$M/post-mount.sh" x
ok "LB normal boot: post-mount runs the stage" '[ "$(cat "$T/lb_calls")" = "stage post-mount x" ]'
rm -f "$M/bootlib.sh" "$T/lb_calls"; $SH "$M/post-mount.sh" x
ok "LB without bootlib.sh the stage still runs (as without diagnostics.sh before)" '[ "$(cat "$T/lb_calls")" = "stage post-mount x" ]'
rm -rf "$M" "$PB" "$J" "$T/lb_calls" "$T/up" "$D/boot.state" "$W/boot_timeline.status"

healthy; printf 'schema=1\nreporter=system_server\nmodule=modA|loaded\nmodule=modS|skipped\ncost.modA=1234\n' > "$T/work/modules.status"; st
ok "SK1 a module kept out of system_server by scope reads as skipped, still working" 'grep -qx -- "- skipped    modS" <<<"$out" && grep -qx "Modules system_server: 2" <<<"$out" && [ "$(sed -n 2p <<<"$out")" = "Result: working" ]'

# selftest: the status checks as one verdict and one reason.
healthy
ok "ST1 healthy: ok" '[ "$(run selftest en)" = "$(printf "verdict=ok\nreason=")" ]'
echo failed_boots=2 > "$T/kz/safe_mode"
ok "ST2 safe mode: fail with the reason" 'o=$(run selftest en); grep -qx verdict=fail <<<"$o" && grep -q "^reason=Safe mode" <<<"$o"'
rm -f "$T/kz/safe_mode"

# Modes: the root manager runs the boot scripts with umask 0; nothing may become group or world
# writable. customize.sh repairs the files of earlier versions (its own loop is run here).
PM="$T/pm"; mkdir -p "$PM/work" "$PM/src" "$PM/old"
cp "$HERE/../../src/bootlib.sh" "$HERE/../../src/diagnostics.sh" "$PM/src/"
(umask 0; export KZ_WORK_DIR="$PM/work" KZ_DIAG_ROOT="$PM/kz"; $SH "$PM/src/diagnostics.sh" boot; $SH "$PM/src/diagnostics.sh" ev test) >/dev/null 2>&1 || true
ok "PM1 the boot stage writes its files" '[ -f "$PM/work/boot_timeline.status" ] && [ -f "$PM/work/events.log" ]'
ok "PM2 none of them is writable by others" '[ -z "$(find "$PM/work" "$PM/kz" -type f -perm /022)" ]'
echo a > "$PM/old/module_hashes"; echo b > "$PM/old/spoof.prop"; echo c > "$PM/target"; ln -s "$PM/target" "$PM/old/link"
chmod 666 "$PM/old/module_hashes" "$PM/target"; chmod 600 "$PM/old/spoof.prop"
awk '/^for krz_f in "\$WORK_DIR"\/\*; do/{p=1} p{print} p&&/^done/{exit}' "$HERE/../../src/customize.sh" > "$PM/fix.sh"
WORK_DIR="$PM/old" $SH "$PM/fix.sh"
ok "PM3 the installer repairs old files, keeps 0600 and follows no link" '[ "$(cd "$PM/old" && stat -c %a module_hashes spoof.prop | tr "\n" " ")" = "644 600 " ] && [ "$(stat -c %a "$PM/target")" = 666 ]'

# The KRILIKD stack row (krilikd_stack.sh): enabled neighbours with versions and conflicts; no row without them.
nb() { mkdir -p "$T/stk/modules/$1"; printf 'id=%s\nversion=%s\n' "$1" "$2" > "$T/stk/modules/$1/module.prop"; }
mkdir -p "$T/stk/modules"
KZ_MODULES_DIR="$T/stk/modules" st; ok "STK1 no row without neighbours" '! grep -q "KRILIKD stack" <<<"$out"'
nb krisusfs V4; nb AutoSystemBoost V68; nb krintegrity V8; : > "$T/stk/modules/krintegrity/disable"
KZ_MODULES_DIR="$T/stk/modules" st
ok "STK2 enabled neighbours only" 'grep -q -- "- KRILIKD stack KriSUSFS V4, ASB V68 *$\|- KRILIKD stack KriSUSFS V4, ASB V68 [^(,]" <<<"$(flat "$out")"'
nb krizygisk V5; nb rezygisk 1
KZ_MODULES_DIR="$T/stk/modules" st; ok "STK3 a conflict is named" 'grep -q "ASB V68 (two_zygisk)" <<<"$(flat "$out")"'
rm -rf "$T/alone"; mkdir -p "$T/alone"; cp "$HERE/../../src/diagnostics.sh" "$HERE/../../src/bootlib.sh" "$T/alone/"
out=$(KZ_MODULES_DIR="$T/stk/modules" $SH "$T/alone/diagnostics.sh" status 2>&1) || true
ok "STK4 without the reader the status is complete" 'grep -q "Crash protection" <<<"$out" && ! grep -q "KRILIKD stack\|krilikd_stack" <<<"$out"'

echo "diagnostics: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
