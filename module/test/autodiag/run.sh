#!/usr/bin/env bash
# Host test for module/src/autodiag.sh (debug builds' automatic detector log collector), under
# busybox ash. Real sleep processes stand in for zygote64 and a detector's main, app zygote and
# isolated processes; ps, getprop, logcat, screencap, cmd and pidof are stubs.
# Also: post-fs-data.sh keeps Zygisk out of a B boot only when autodiag.sh is installed.
set -uo pipefail
SRC="${1:-$(cd "$(dirname "$0")/../../src" && pwd)}"
SH="${SH:-busybox ash}"
T="$(mktemp -d "${TMPDIR:-/tmp}/kz_autodiag.XXXXXX")"
KIDS=
cleanup() { for k in $KIDS; do kill "$k" 2>/dev/null; done; rm -rf "$T"; }
trap cleanup EXIT
pass=0; fail=0
ok() { if eval "$2"; then pass=$((pass+1)); echo "ok:   $1"; else fail=$((fail+1)); echo "FAIL: $1"; fi; }
spawn() { sleep 300 >/dev/null 2>&1 & KIDS="$KIDS $!"; SP=$!; }

M="$T/mod"; B="$T/bin"; mkdir -p "$M" "$B" "$T/work" "$T/kz/diag" "$T/dl"
cp "$SRC/autodiag.sh" "$SRC/bootlib.sh" "$SRC/diagnostics.sh" "$M/"
printf "version=v-test\ndescription=[KriZygisk]\n" > "$M/module.prop"
spawn; Z=$SP; spawn; PM=$SP; spawn; PAZ=$SP; spawn; PI=$SP; spawn; PX=$SP; spawn; PO=$SP
echo "$PM" > "$T/main_pid"
# The detector is on screen (top app: oom_score_adj 0), whatever the host gives a sleep process.
mkdir -p "$T/oom/$PM"; echo 0 > "$T/oom/$PM/oom_score_adj"; export KZ_AUTODIAG_OOM_DIR="$T/oom"
cat > "$T/ps.txt" <<X
$Z 0 zygote64
$PX 10200 org.example.notes
$PM 10741 com.chunqiunativecheck
$PAZ 10741 com.chunqiunativecheck_zygote
$PI 99001 com.chunqiunativecheck:p4xxze
$PO 99002 com.other.app:isolated_svc
X
printf '#!/bin/sh\necho "PID UID NAME"\ncat "%s/ps.txt"\n' "$T" > "$B/ps"
printf '#!/bin/sh\n[ "$1" = sys.boot_completed ] && echo 1 || echo "fake-$1"\n' > "$B/getprop"
printf '#!/bin/sh\n[ "$1" = zygote64 ] && echo %s\nexit 0\n' "$Z" > "$B/pidof"
cat > "$B/logcat" <<X
#!/bin/sh
m=\$(cat "$T/main_pid")
echo "12-19 11:04:10.585  \$m  \$m I chunqiu: probe line"
echo "12-19 11:04:10.586  4242  4242 I other: unrelated app line"
echo "12-19 11:04:10.587  777  777 D kzcore64: injector line"
case " \$* " in *" -d "*) exit 0 ;; esac
exec sleep 300
X
n=0; printf '#!/bin/sh\necho "shot $$ $(date +%%s%%N)" > "$2"\n' > "$B/screencap"
printf '#!/bin/sh\necho "$*" >> "%s/notify"\n' "$T" > "$B/cmd"
printf '#!/bin/sh\nexit 0\n' > "$B/dumpsys"; cp "$B/dumpsys" "$B/dmesg"; cp "$B/dumpsys" "$B/su"
chmod +x "$B"/*
export PATH="$B:$PATH" KZ_WORK_DIR="$T/work" KZ_DIAG_ROOT="$T/kz" KZ_AUTODIAG_DL="$T/dl" KZ_AUTODIAG_SETTLE=0
echo "boot-A" > "$T/boot_id"; export KZ_BOOT_ID_FILE="$T/boot_id" KZ_MODULE_PROP="$M/module.prop"
echo "evt" > "$T/work/events.log"

$SH "$M/autodiag.sh" daemon >/dev/null 2>&1 & D=$!; KIDS="$KIDS $D"
for i in $(seq 1 40); do ls "$T/dl/KriZygisk_autodiag" 2>/dev/null | grep -q '_A_com.chunqiunativecheck$' && break; sleep 0.25; done
ok "a session starts for the detector" 'ls "$T/dl/KriZygisk_autodiag" | grep -q "_A_com.chunqiunativecheck$"'
sleep 6
# The detector closes.
grep -v chunqiu "$T/ps.txt" > "$T/ps.new"; mv "$T/ps.new" "$T/ps.txt"; kill "$PM" "$PAZ" "$PI" 2>/dev/null
for i in $(seq 1 60); do grep -q 'Лог собран' "$T/notify" 2>/dev/null && break; sleep 0.25; done
ok "the user is notified when the log is ready" 'grep -q "Лог собран: com.chunqiunativecheck" "$T/notify"'
O="$T/dl/KriZygisk_autodiag"
ok "the boot baseline is one archive" 'ls "$O" | grep -q "^boot_.*_A\.tar\.gz$"'
S=$(ls "$O" | grep '_A_com.chunqiunativecheck\.tar\.gz$')
ok "the session is one archive, no directory left" '[ -n "$S" ] && ! ls -d "$O"/*/ >/dev/null 2>&1'
mkdir "$T/x"; tar xzf "$O/$S" -C "$T/x"; X="$T/x/${S%.tar.gz}"
ok "main, app zygote and isolated process maps" 'ls "$X"/main_$PM.maps.* "$X"/appzygote_$PAZ.maps.* "$X"/sub-p4xxze_$PI.maps.* >/dev/null'
ok "the scheduled snapshot at 3 s" 'ls "$X"/main_$PM.maps.t3 >/dev/null'
ok "zygote64 maps at session start" '[ -s "$X/zygote64_$Z.maps.start" ]'
ok "the process status, mounts, fds and threads" '[ -s "$X/main_$PM.status" ] && [ -s "$X/main_$PM.mountinfo" ] && [ -f "$X/main_$PM.fd" ] && [ -s "$X/main_$PM.threads" ]'
ok "logcat: the detector and KriZygisk lines, not other apps" 'grep -q "probe line" "$X/logcat.txt" && grep -q kzcore64 "$X/logcat.txt" && ! grep -q unrelated "$X/logcat.txt"'
ok "no raw logcat left in the archive" '[ ! -e "$X/.logcat.raw" ]'
ok "screenshots while the detector is on screen, at most 3 early ones" 'n=$(ls "$X"/screen_t*.png 2>/dev/null | wc -l); [ "$n" -ge 1 ] && [ "$n" -le 3 ]'
ok "on-screen ticks are counted" 'grep -q "^on_screen_ticks=[1-9]" "$X/info.txt"'
ok "another app's isolated process is not collected" '! ls "$X" | grep -q "_$PO\."'
ok "KriZygisk state" '[ -s "$X/kz/events.log" ] && [ -f "$X/kz/module.prop.installed" ]'
ok "session info" 'grep -q "^package=com.chunqiunativecheck" "$X/info.txt" && grep -q "^mode_this_boot=A" "$X/info.txt"'
ok "the other app is not collected, only listed as skipped" '! ls "$O" | grep -q notes && grep -qx org.example.notes "$T/kz/autodiag/skipped"'
ok "one part to send" '[ -f "$T/dl/KriZygisk_autodiag_1.tar" ] && tar tf "$T/dl/KriZygisk_autodiag_1.tar" | grep -q "$S"'
# The daemon keeps its list of known pids as short as the process list, and right.
sessions() { ls "$O" | grep -c '_A_com.chunqiunativecheck'; }
spawn; PM=$SP; echo "$PM" > "$T/main_pid"; mkdir -p "$T/oom/$PM"; echo 0 > "$T/oom/$PM/oom_score_adj"
kill "$PX" 2>/dev/null; wait "$PX" 2>/dev/null  # an app the daemon has seen ends ...
grep -v "^$PX " "$T/ps.txt" > "$T/ps.new"; mv "$T/ps.new" "$T/ps.txt"; sleep 2.5
echo "$PX 10741 com.chunqiunativecheck" >> "$T/ps.txt"  # ... and its pid comes back as the detector
for i in $(seq 1 24); do [ "$(sessions)" = 2 ] && break; sleep 0.25; done
ok "a pid that comes back for the detector starts a session" '[ "$(sessions)" = 2 ]'
grep -v "^$PX " "$T/ps.txt" > "$T/ps.new"; mv "$T/ps.new" "$T/ps.txt"
for i in $(seq 1 60); do [ "$(grep -c 'Лог собран' "$T/notify")" = 2 ] && break; sleep 0.25; done
ok "... and it ends like any other" '[ "$(grep -c "Лог собран" "$T/notify")" = 2 ]'

ok "only one daemon" '$SH "$M/autodiag.sh" daemon; [ "$(cat "$T/kz/autodiag/pid")" = "$D" ]'
kill "$D" 2>/dev/null; pkill -P "$D" 2>/dev/null

# Parts stay under the limit (whole archives only).
for i in 1 2 3 4 5; do head -c 4000 /dev/urandom > "$O/f$i.tar.gz"; touch -d "@$((1700000000 + i))" "$O/f$i.tar.gz"; done
KZ_AUTODIAG_PART_MAX=9000 $SH "$M/autodiag.sh" bundle
ok "several parts when the sessions exceed the limit" '[ -f "$T/dl/KriZygisk_autodiag_2.tar" ]'
# An archive that is over the limit by itself (the runner's own maps can make one) travels alone.
# A subshell: a bare exit here would end the whole test without a word.
ok "every part holds at most the limit of archives" '( for p in "$T"/dl/KriZygisk_autodiag_*.tar; do s=0; n=0; for f in $(tar tf "$p"); do s=$((s + $(stat -c %s "$O/$f"))); n=$((n + 1)); done; [ $s -le 9000 ] || [ $n = 1 ] || { echo "$p: $n archives, $s bytes"; exit 1; }; done )'
ok "every archive is in exactly one part" '[ "$(for p in "$T"/dl/KriZygisk_autodiag_*.tar; do tar tf "$p"; done | sort | uniq -d)" = "" ] && [ "$(for p in "$T"/dl/KriZygisk_autodiag_*.tar; do tar tf "$p"; done | wc -l)" = "$(ls "$O" | wc -l)" ]'

# Action: one press only shows; a second press within 30 s switches the next boot.
A="$T/kz/autodiag"; rm -f "$A/action_stamp" "$A/noinject"
o=$($SH "$M/autodiag.sh" action)
ok "first press: status, nothing switched" '[ ! -e "$A/noinject" ] && printf "%s" "$o" | grep -q "Сессии"'
$SH "$M/autodiag.sh" action >/dev/null
ok "second press within 30 s: B next boot" '[ -e "$A/noinject" ]'
echo $(( $(date +%s) - 100 )) > "$A/action_stamp"; $SH "$M/autodiag.sh" action >/dev/null
ok "a press after 30 s does not switch back" '[ -e "$A/noinject" ]'
$SH "$M/autodiag.sh" action >/dev/null
ok "the next press switches back to A" '[ ! -e "$A/noinject" ]'

# post-fs-data.sh: a B boot runs without Zygisk (no monitor), only with autodiag.sh installed.
cp "$SRC/post-fs-data.sh" "$M/"; mkdir -p "$M/bin" "$T/mods"
printf '#!/bin/sh\necho "$*" >> "%s/calls"\n' "$T" > "$M/bin/kzmon64"; chmod +x "$M/bin/kzmon64"
export KZ_MODULES_DIR="$T/mods"
: > "$A/noinject"; rm -f "$T/calls"
printf 'boot_id=boot-0\ncompleted=1\nfailed=0\nactive=1\n' > "$T/kz/diag/boot.state"
$SH "$M/post-fs-data.sh"; rc=$?
ok "B boot: no monitor, exit 0" '[ "$rc" = 0 ] && [ ! -e "$T/calls" ]'
ok "B boot: this boot is recorded as one without Zygisk" 'grep -q "^boot_id=boot-A" "$T/kz/diag/boot.state" && grep -q "^active=0" "$T/kz/diag/boot.state" && grep -q "^state=autodiag_b" "$T/work/boot_guard.status"'
ok "B boot: the late stages skip it, no Safe mode" '$SH "$M/diagnostics.sh" safe-now && [ ! -e "$T/kz/safe_mode" ]'
ok "B boot: the card says so" 'grep -q "Autodiag B" "$M/module.prop"'
cp "$SRC/service.sh" "$M/"; rm -f "$T/calls"; KSU=1 $SH "$M/service.sh" >/dev/null 2>&1
ok "B boot: service.sh starts no stage" '[ ! -e "$T/calls" ]'
pkill -f "$M/autodiag.sh daemon" 2>/dev/null
rm -f "$A/noinject"; echo boot-B > "$T/boot_id"
$SH "$M/post-fs-data.sh" a1; rc=$?
ok "A boot: the monitor starts" '[ "$(cat "$T/calls")" = "stage post-fs-data a1" ]'
: > "$A/noinject"; rm -f "$M/autodiag.sh" "$T/calls"; echo boot-C > "$T/boot_id"
$SH "$M/post-fs-data.sh"
ok "without autodiag.sh (release) the flag is ignored" '[ "$(cat "$T/calls")" = "stage post-fs-data" ]'
echo "autodiag: $pass passed, $fail failed"; [ "$fail" -eq 0 ]
