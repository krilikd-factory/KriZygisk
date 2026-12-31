#!/usr/bin/env bash
# Emulator end-to-end test of KriZygisk (ci.yml, job "Emulator e2e"; also runs by hand against
# any x86_64 google_apis AVD that is up and answers "adb root").
#
#   e2e.sh <KriZygisk ZIP> <test modules dir> <Magisk APK> <Magisk avd_setup.sh> [out dir]
#
# Root: Magisk's own "live" AVD setup (scripts/avd_setup.sh of the pinned Magisk release; it stops
# Zygote, starts magiskd and modules as a boot would, and starts Zygote again). Nothing is
# flashed. KriZygisk and the test modules (tools/test_modules: kz_test_zygisk, kz_test_unload,
# kz_test_zn) are installed with "magisk --install-module", then the live setup runs again so
# KriZygisk's monitor catches the new Zygote. Checks, all from logcat (tag KZTest) and the
# status KriZygisk writes:
#   - Magisk's own Zygisk is off: Magisk turns it on by default on an emulator (db.rs: the
#     default of "zygisk" is is_emulator), and then Magisk, not KriZygisk, loads the modules
#   - Zygote 64 injected, daemon running (the monitor's status, <work dir>/module.prop)
#   - Zygisk API in one app: getFlags, companion (uid 0), exemptFd, JNI hook, PLT hook, unload
#     (the first of a few stock apps with a uid of its own; Settings runs as uid 1000, which
#     DenyList and exclude_apps do not cover)
#   - Zygisk Next API in Zygote: inline hook and PLT hook
#   - Magisk DenyList: PROCESS_ON_DENYLIST reaches the module
#   - KriZygisk exclude_apps: an excluded app gets no module at all
#   - diagnostics.sh json (K22) is valid JSON and shows Zygote 64 injected
#   - launch.status (K13): at least one sample, median and p90 within the budget below
#   - SELinux (K16): no denial for Zygote on proc or nsfs files after the narrowed rules
#   - zygisk_only=1 (K21): after a Zygote restart no ZN module runs, a Zygisk module still does
# Any missing or FAIL line fails the run.
#
# KZ_PREV_ZIP=<KriZygisk ZIP with the module id zygisksu, v4.8 or earlier> installs and starts that
# version first, so every check above runs on a device updated from it, and adds: the old module is
# gone, its settings are kept, and only the new module's monitor runs.
#
# KZ_E2E_BREAK=1 empties libzygisk.so after installation, so nothing can be injected: the run
# must fail (ci.yml: Run workflow with "e2e_break"). That is how to see the test catch a
# broken injection.
set -uo pipefail
KZ_ZIP=$1 MODS=$2 APK=$3 SETUP=$4 OUT=${5:-e2e-out}
# K13 launch-time budget (µs, nearest rank over launch.status's window). Generous on purpose:
# a shared runner's emulator renders in software and boots while the samples are taken, so
# only a gross slowdown (a hang, a retry loop, a blocking call per launch) may fail the job.
KZ_LAUNCH_MEDIAN_US=${KZ_LAUNCH_MEDIAN_US:-250000}
KZ_LAUNCH_P90_US=${KZ_LAUNCH_P90_US:-1000000}
mkdir -p "$OUT"
T=/data/local/tmp
fail=0
say() { echo "== $*"; }
bad() { echo "::error::e2e: $*"; echo "FAIL $*" >> "$OUT/result.txt"; fail=1; }
good() { echo "ok   $*"; echo "ok   $*" >> "$OUT/result.txt"; }
sh_() { adb shell "$@" </dev/null; }
boot_wait() {
  for _ in $(seq 1 150); do
    [ "$(sh_ getprop sys.boot_completed | tr -d '\r')" = 1 ] && return 0
    sleep 2
  done
  return 1
}
WORK=/data/system_de/kzd
# Everything that explains a failed run; logcat-boot.txt is taken right after the boot with
# KriZygisk, before any check clears the log.
save_logs() {
  adb logcat -d -b main,system,crash > "$OUT/logcat.txt" 2>&1
  sh_ cat /data/adb/modules/krizygisk/module.prop > "$OUT/krizygisk-module.prop" 2>&1
  sh_ "for f in $WORK/* $WORK/*/*; do [ -f \"\$f\" ] && { echo \"--- \$f\"; cat \"\$f\"; }; done" > "$OUT/workdir.txt" 2>&1
  sh_ dmesg > "$OUT/dmesg.txt" 2>&1
  {
    echo "--- diagnostics.sh status"; sh_ sh /data/adb/modules/krizygisk/diagnostics.sh status
    echo "--- processes"; sh_ "ps -A -o PID,PPID,LABEL,NAME | grep -iE 'zygisk|zygote|magisk|ptrace|init$'"
    echo "--- init"; sh_ "grep -E 'TracerPid|State' /proc/1/status"
    echo "--- SELinux"; sh_ getenforce
    echo "--- native bridge"; sh_ getprop ro.dalvik.vm.native.bridge
    echo "--- Magisk settings"; sh_ "magisk --sqlite 'SELECT key, value FROM settings'"
    echo "--- Magisk denylist"; sh_ "magisk --sqlite 'SELECT * FROM denylist'"
    echo "--- modules"; sh_ "ls -laZ /data/adb/modules /data/adb/modules/krizygisk /data/adb/modules/krizygisk/bin /data/adb/modules/krizygisk/lib64 $WORK"
    echo "--- KriZygisk and module lines in logcat-boot.txt"; grep -iE 'zygisk|ptrace|KZTest|avc' "$OUT/logcat-boot.txt" 2>/dev/null | tail -n 200
  } > "$OUT/state.txt" 2>&1
}
# Lines of the target app's checks since the last "logcat -c".
kzlines() { adb logcat -d -s KZTest:I | tr -d '\r' | grep ' KZTest' | sed 's/.* KZTest *: //'; }
start_app() {
  sh_ am force-stop "$APP"
  adb logcat -c
  sh_ am start -W -n "$ACT" >/dev/null
  sleep 6
}
expect() {  # expect <label> <regex over the KZTest lines>
  if grep -Eq "$2" <<<"$LINES"; then good "$1"; else bad "$1 (no line matching: $2)"; fi
}

sdk=$(sh_ getprop ro.build.version.sdk | tr -d '\r')
pg=$(sh_ 'getconf PAGESIZE 2>/dev/null' | tr -d '\r')  # Android 9 has no getconf
say "Android $(sh_ getprop ro.build.version.release | tr -d '\r') (SDK $sdk), $(sh_ getprop ro.product.cpu.abi | tr -d '\r'), page size ${pg:-unknown}"
unzip -l "$KZ_ZIP" | grep -q kz_test && bad "test modules found inside the KriZygisk ZIP"

say "Magisk live setup"
adb root >/dev/null; adb wait-for-device; boot_wait || { bad "emulator did not boot"; exit 1; }
# API 34's default main buffer holds about half a minute of a booting emulator, and the ZN module
# logs its two lines when Zygote starts, well before sys.boot_completed: on a slow runner they are
# evicted before the capture below and the run fails for the log, not for the hook (API 34 on
# 2af0e8d, whose logcat-boot.txt begins nineteen seconds before the capture). A 16 MB buffer
# survives a boot, and logd keeps it across avd_setup.sh's framework restart.
adb logcat -G 16M >/dev/null 2>&1 || true
NB=$(sh_ getprop ro.dalvik.vm.native.bridge | tr -d '\r')
W=$(mktemp -d)
abi=$(sh_ getprop ro.product.cpu.abi | tr -d '\r')
unzip -p "$APK" "lib/$abi/libbusybox.so" > "$W/busybox"
for b in magisk magiskpolicy magiskboot magiskinit; do unzip -p "$APK" "lib/$abi/lib$b.so" > "$W/$b"; done
[ "$abi" = x86_64 ] && unzip -p "$APK" "lib/x86/libmagisk.so" > "$W/magisk32"
cp "$APK" "$W/magisk.apk"
# A real boot loads module SELinux rules in magiskinit. The live setup reloads the stock policy
# each run and adds module rules only where it finds a preinit partition (not on Android 9), so
# KriZygisk's rules are applied right after that reload, before Zygote starts.
sed '/^# Boot up/i for r in /data/adb/modules_update/krizygisk/sepolicy.rule /data/adb/modules/krizygisk/sepolicy.rule /data/adb/modules_update/zygisksu/sepolicy.rule; do [ -f "$r" ] \&\& ./magiskpolicy --live --apply "$r" 2>\&1; done' \
  "$SETUP" > "$W/avd_setup.sh"
grep -q 'krizygisk/sepolicy.rule' "$W/avd_setup.sh" || bad "Magisk's avd_setup.sh changed: no '# Boot up' line to add KriZygisk's SELinux rules before"
adb push "$W"/* "$T/" >/dev/null
sh_ "sh $T/avd_setup.sh" > "$OUT/avd_setup-1.txt" 2>&1
boot_wait || { bad "no boot after the Magisk live setup"; save_logs; exit 1; }
sh_ magisk -v | tr -d '\r' | grep -q . && good "Magisk $(sh_ magisk -V | tr -d '\r') live" || { bad "magisk not running"; save_logs; exit 1; }
# Magisk's Zygisk defaults to on in an emulator; KriZygisk must be the only Zygisk.
sh_ "magisk --sqlite \"REPLACE INTO settings (key, value) VALUES('zygisk', 0)\""
if [ "$(sh_ "magisk --sqlite \"SELECT value FROM settings WHERE key='zygisk'\"" | tr -d '\r')" = value=0 ]; then
  good "Magisk's own Zygisk off"
else
  bad "Magisk's own Zygisk could not be turned off: the checks below would test Magisk, not KriZygisk"
fi
# Magisk's Zygisk is loaded as Zygote's native bridge; the next live setup with Zygisk off does
# not undo the property the first one set, so put back what the image had.
[ "$(sh_ getprop ro.dalvik.vm.native.bridge | tr -d '\r')" = "$NB" ] || sh_ "magisk resetprop ro.dalvik.vm.native.bridge '${NB:-0}'"

# The test app: a stock app with a launcher activity and a uid no other package shares.
APP='' ACT=''
for p in com.android.documentsui com.android.contacts com.android.deskclock com.android.calendar \
         com.android.camera2 com.android.dialer com.google.android.apps.messaging com.android.messaging; do
  uid=$(sh_ cmd package list packages -U "$p" | tr -d '\r' | sed -n "s/^package:$p uid:\([0-9]*\)$/\1/p" | head -n1)
  [ -n "$uid" ] && [ "$uid" -ge 10000 ] || continue
  [ "$(sh_ cmd package list packages -U | tr -d '\r' | grep -c " uid:$uid$")" = 1 ] || continue
  a=$(sh_ cmd package resolve-activity --brief -c android.intent.category.LAUNCHER "$p" | tr -d '\r' | tail -n1)
  case "$a" in "$p"/*) APP=$p ACT=$a; break ;; esac
done
[ -n "$APP" ] && good "test app $ACT (uid $uid)" || { bad "no stock app with its own uid and a launcher activity"; save_logs; exit 1; }

if [ -n "${KZ_PREV_ZIP:-}" ]; then
  say "The previous release (module id zygisksu) first"
  adb push "$KZ_PREV_ZIP" "$T/kz_prev.zip" >/dev/null
  sh_ "magisk --install-module $T/kz_prev.zip" > "$OUT/install-previous.txt" 2>&1 || bad "previous KriZygisk install failed"
  sh_ "echo kz_e2e_kept=1 >> $WORK/config.prop"
  sh_ "sh $T/avd_setup.sh" > "$OUT/avd_setup-prev.txt" 2>&1
  boot_wait || { bad "no boot with the previous KriZygisk"; save_logs; exit 1; }
  sleep 5
  if sh_ cat "$WORK/module.prop" | tr -d '\r' | grep -qx 'zygote_64_status=injected' && [ "$(sh_ "ls -d /data/adb/modules/zygisksu/bin/kzmon64" | tr -d '\r')" = /data/adb/modules/zygisksu/bin/kzmon64 ]; then
    good "previous KriZygisk runs under the old id"
  else
    bad "the previous KriZygisk did not start: the update is not tested"
  fi
fi

say "Install KriZygisk and the test modules"
adb push "$KZ_ZIP" "$T/kz.zip" >/dev/null
for m in zygisk unload zn; do adb push "$MODS/kz_test_$m.zip" "$T/" >/dev/null; done
sh_ "magisk --install-module $T/kz.zip" > "$OUT/install-krizygisk.txt" 2>&1 || bad "KriZygisk install failed"
for m in zygisk unload zn; do sh_ "magisk --install-module $T/kz_test_$m.zip" >> "$OUT/install-tests.txt" 2>&1 || bad "kz_test_$m install failed"; done
for m in zygisk unload; do sh_ "echo $APP > /data/adb/modules_update/kz_test_$m/target"; done
if [ "${KZ_E2E_BREAK:-0}" = 1 ]; then
  say "KZ_E2E_BREAK=1: emptying libzygisk.so, this run must fail"
  sh_ ': > /data/adb/modules_update/krizygisk/lib64/libzygisk.so'
fi

say "Live setup again: modules load, Zygote restarts under KriZygisk"
adb logcat -c
sh_ "sh $T/avd_setup.sh" > "$OUT/avd_setup-2.txt" 2>&1
boot_wait || { bad "no boot with KriZygisk"; save_logs; exit 1; }
sleep 10
adb logcat -d -b main,system,crash > "$OUT/logcat-boot.txt" 2>&1
ZN=$(adb logcat -d -b main,system,crash -s KZTest:I | tr -d '\r' | sed -n 's/.* KZTest *: //p')
prop=$(sh_ cat "$WORK/module.prop" | tr -d '\r')
nb=$(sh_ getprop ro.dalvik.vm.native.bridge | tr -d '\r')
case "$nb" in *zygisk*) bad "Magisk's Zygisk is Zygote's native bridge ($nb): KriZygisk stands down next to it" ;; *) good "no Magisk Zygisk in Zygote (native bridge: ${nb:-none})" ;; esac
echo "$prop" | grep -E '_status=|monitor_' || true
if [ -n "${KZ_PREV_ZIP:-}" ]; then
  mods=$(sh_ "ls -d /data/adb/modules/zygisksu /data/adb/modules/krizygisk 2>/dev/null" | tr -d '\r' | tr '\n' ' ')
  [ "$mods" = "/data/adb/modules/krizygisk " ] && good "update: only the new module id is left" || bad "update: modules after the restart: $mods"
  sh_ "grep -x kz_e2e_kept=1 $WORK/config.prop" | grep -q kept && good "update: settings kept" || bad "update: config.prop was not kept"
  mons=$(sh_ "for p in /proc/[0-9]*; do e=\$(readlink \$p/exe 2>/dev/null); case \"\$e\" in */bin/kzmon64*) echo \"\$e\" ;; esac; done" | tr -d '\r' | sort -u | tr '\n' ' ')
  [ "$mons" = "/data/adb/modules/krizygisk/bin/kzmon64 " ] && good "update: only the new monitor runs" || bad "update: monitors running: ${mons:-none}"
fi
grep -qx 'zygote_64_status=injected' <<<"$prop" && good "Zygote 64 injected" || bad "zygote_64_status is not injected"
grep -qx 'daemon_64_status=running' <<<"$prop" && good "daemon 64 running" || bad "daemon_64_status is not running"
# Every Zygote entry point found its row in the JNI table (hook.cpp logs the ones that did not).
# Android 9 has no nativeSpecializeAppProcess at all (it came with USAP in 10), and hook.cpp
# names it there too: that one line is expected below SDK 29.
nosig=$(grep -o 'no matching signature for [A-Za-z]*' "$OUT/logcat-boot.txt" | sed 's/.* //' | sort -u || true)
if [ "${sdk:-0}" -lt 29 ] 2>/dev/null; then nosig=$(printf '%s\n' "$nosig" | grep -vx nativeSpecializeAppProcess || true); fi
if [ -n "$nosig" ]; then
  bad "Zygote JNI signature not in the table: $(printf '%s\n' "$nosig" | tr '\n' ';')"
else
  good "every Zygote JNI entry point matched a table row"
fi
# One injection per Zygote, and it returned: a second injector or a signal from one breaks the
# remote call of the first, and the ZN modules (loaded at its end) never log.
if grep -q 'did not return cleanly' "$OUT/logcat-boot.txt"; then
  bad "Zygote injection did not return cleanly: $(grep -E 'attaching to process|did not return cleanly|stopped unexpectedly' "$OUT/logcat-boot.txt" | sed 's/.*: //' | tr '\n' ';')"
else
  good "Zygote injection returned cleanly"
fi
LINES=$ZN
expect "ZN inline hook in Zygote" '^zn-inline ok'
expect "ZN PLT hook in Zygote" '^zn-plt ok'

say "Zygisk API in $APP"
start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
expect "getFlags" '^flags ok'
expect "companion runs as root" '^companion ok uid=0'
expect "exemptFd" '^fd ok'
expect "fdsan level kept in apps" '^fdsan ok'
expect "JNI hook" '^jni ok'
expect "PLT hook" '^plt ok'
expect "DLCLOSE_MODULE_LIBRARY unloads" '^unload ok'
grep -q 'FAIL' <<<"$LINES" && bad "a module check failed"

say "Magisk DenyList reaches the module"
sh_ "magisk --sqlite \"INSERT OR REPLACE INTO denylist (package_name, process) VALUES('$APP', '$APP')\"" || bad "denylist write"
sleep 2
start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
expect "PROCESS_ON_DENYLIST" '^flags ok 0x[0-9a-f]+ denylist'
sh_ "magisk --sqlite \"DELETE FROM denylist WHERE package_name='$APP'\""

say "KriZygisk exclusion list (v4.5: the module half of it follows denylist_mode)"
C=$WORK/config.prop
sh_ "cp $C $T/config.prop.bak 2>/dev/null; true"
# excl_cfg <denylist_mode> <exclude_unmount>: rewrite the three keys the exclusion rule reads
# and leave the rest of config.prop as it is. The daemon picks a rewrite up within a second.
excl_cfg() {
  sh_ "grep -vE '^(exclude_apps|exclude_unmount|denylist_mode)=' $C > $T/c 2>/dev/null; printf 'exclude_apps=%s\nexclude_unmount=%s\ndenylist_mode=%s\n' $APP $2 $1 >> $T/c; cat $T/c > $C"
  sleep 3
}
# What a first install writes. From v4.7 an excluded app loads no module whatever denylist_mode
# says (a module such as zygisk-detach is kept through the root manager's DenyList instead).
excl_cfg 2 1
start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
if [ -z "$LINES" ]; then good "excluded app gets no module (denylist_mode=2)"; else bad "excluded app ran module code under denylist_mode=2"; fi
# Mode 1: reverted mounts and no module at all, as before.
excl_cfg 1 1
start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
if [ -z "$LINES" ]; then good "excluded app gets no module (denylist_mode=1)"; else bad "excluded app ran module code under denylist_mode=1"; fi
# exclude_unmount=0: no module, and KriZygisk leaves the app's mounts alone.
excl_cfg 2 0
start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
if [ -z "$LINES" ]; then good "excluded app gets no module (exclude_unmount=0)"; else bad "excluded app ran module code with exclude_unmount=0"; fi
sh_ "if [ -f $T/config.prop.bak ]; then cat $T/config.prop.bak > $C; else grep -vE '^(exclude_apps|exclude_unmount|denylist_mode)=' $C > $T/c; cat $T/c > $C; fi"

say "status.json (K22): one JSON document of the status files"
sh_ sh /data/adb/modules/krizygisk/diagnostics.sh json | tr -d '\r' > "$OUT/status.json"
if python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["schema"] == 1 and d["files"]["module.prop"]["zygote_64_status"] == "injected"' "$OUT/status.json" 2>/dev/null; then
  good "diagnostics.sh json: schema 1, Zygote 64 injected"
else
  bad "diagnostics.sh json is not valid or does not show Zygote 64 injected"
fi

say "Launch time (K13): KriZygisk's own work per app start, against a generous budget"
# One app start in sixteen reports (pid & 15 == 0); the boot and the starts above usually give a
# few samples, otherwise the test app is started again (at most 64 times) until one arrives.
launch() { sh_ cat "$WORK/launch.status" | tr -d '\r'; }
lv() { sed -n "s/^$1=//p" <<<"$LS"; }
LS=$(launch)
for _ in $(seq 1 64); do
  [ "$(lv samples)" -ge 1 ] 2>/dev/null && break
  sh_ am start -S -W -n "$ACT" >/dev/null; LS=$(launch)
done
echo "$LS" | tee "$OUT/launch.status" | sed 's/^/     /'
n=$(lv samples) md=$(lv median_us) p9=$(lv p90_us)
if [ "${n:-0}" -ge 1 ] 2>/dev/null; then
  good "launch.status: $n samples, median $md us, p90 $p9 us"
  [ -z "${GITHUB_STEP_SUMMARY:-}" ] || printf '### Launch time, API %s\nsamples %s, median %s us, p90 %s us (budget %s / %s us)\n' \
    "$sdk" "$n" "$md" "$p9" "$KZ_LAUNCH_MEDIAN_US" "$KZ_LAUNCH_P90_US" >> "$GITHUB_STEP_SUMMARY"
  [ "$md" -le "$KZ_LAUNCH_MEDIAN_US" ] && good "launch median within $KZ_LAUNCH_MEDIAN_US us" || bad "launch median $md us is over the budget of $KZ_LAUNCH_MEDIAN_US us"
  [ "$p9" -le "$KZ_LAUNCH_P90_US" ] && good "launch p90 within $KZ_LAUNCH_P90_US us" || bad "launch p90 $p9 us is over the budget of $KZ_LAUNCH_P90_US us"
else
  bad "no launch time sample in $WORK/launch.status"
fi

say "SELinux (K16): no denial for Zygote on proc or nsfs files"
{ sh_ dmesg; adb logcat -d -b all; } 2>/dev/null | tr -d '\r' | grep 'avc: *denied' | grep 'scontext=u:r:zygote:s0' > "$OUT/avc-zygote.txt"
if grep -E 'tcontext=u:object_r:(proc|nsfs):s0 tclass=file' "$OUT/avc-zygote.txt"; then
  bad "Zygote was denied on a proc or nsfs file (sepolicy.rule narrowed too far)"
else
  good "no Zygote denial on proc or nsfs ($(grep -c . "$OUT/avc-zygote.txt") other Zygote denials, see avc-zygote.txt)"
fi

say "Zygisk only (K21): zygisk_only=1, Zygote restarted: no ZN module, Zygisk modules still load"
sh_ "grep -v '^zygisk_only=' $C > $T/c; echo zygisk_only=1 >> $T/c; cat $T/c > $C"
# Let the daemon read the rewrite before Zygote restarts. Without the wait the restart can
# race it, the new Zygote is injected while zygisk_only is still 0, and a ZN module loads:
# that is why API 35 failed this check on 976386f and passed it on the next run.
sleep 3
adb logcat -c
sh_ "sh $T/avd_setup.sh" > "$OUT/avd_setup-3.txt" 2>&1
if boot_wait; then
  sleep 10
  ZN=$(adb logcat -d -b main,system,crash -s KZTest:I | tr -d '\r' | sed -n 's/.* KZTest *: //p')
  if grep -q '^zn-' <<<"$ZN"; then bad "a ZN module ran with zygisk_only=1"; else good "no ZN module with zygisk_only=1"; fi
  start_app; LINES=$(kzlines); echo "$LINES" | sed 's/^/     /'
  expect "Zygisk module still loads with zygisk_only=1" '^jni ok'
else
  bad "no boot after the third live setup (zygisk_only=1)"
fi

save_logs
say "result"; cat "$OUT/result.txt"
exit "$fail"
