#!/system/bin/sh
# KriZygisk vs another Zygisk provider (e.g. BreZygisk): one read-only measurement pass on the
# phone. Run as root after a fresh boot with the provider under test as the only Zygisk provider:
#   su -c sh kz_measure.sh <label> [runs]      e.g.  su -c sh kz_measure.sh krizygisk 10
# It changes nothing: it reads boot events, memory of Zygote and the provider's own processes and
# times cold starts of the system Settings app (am start -S -W). It reads no serial, IMEI, account,
# network or package-list data. Output: kz_measure_<label>.txt next to the script.
LABEL=${1:?label}; RUNS=${2:-10}
OUT="${0%/*}/kz_measure_${LABEL}.txt"
[ "$(id -u)" = 0 ] || { echo "run as root"; exit 1; }
[ "$(getprop sys.boot_completed)" = 1 ] || { echo "boot not completed"; exit 1; }
pss() { awk '/^Pss:/ { print $2; exit }' "/proc/$1/smaps_rollup" 2>/dev/null; }
rss() { awk '/^VmRSS:/ { print $2; exit }' "/proc/$1/status" 2>/dev/null; }
{
  echo "label=$LABEL"
  echo "android=$(getprop ro.build.version.release) sdk=$(getprop ro.build.version.sdk) kernel=$(uname -r)"
  echo "uptime_s=$(cut -d' ' -f1 /proc/uptime)"
  # Which boot and which KriZygisk settings this pass ran under (v3.2 default choice: anonymous
  # memory and the custom linker on/off). boot_id is a random per-boot value, not a device id.
  echo "boot_id=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)"
  for k in anonymous_memory custom_linker; do
    v=$(sed -n "s/^$k=//p" /data/system_de/nyazygisk/config.prop 2>/dev/null | head -n1)
    echo "config $k=${v:-unset}"
  done
  # Boot milestones (ms since boot) from the events buffer, if it still holds them.
  logcat -b events -d 2>/dev/null | grep -E 'boot_progress_(start|preload_start|preload_end|system_run|ams_ready|enable_screen)' \
    | sed -n 's/.*\(boot_progress_[a-z_]*\): *\([0-9]*\).*/\1=\2/p' | sort -u
  for z in zygote64 zygote; do
    for p in $(pidof "$z"); do echo "$z pid_pss_kb=$(pss "$p") rss_kb=$(rss "$p")"; done
  done
  # The provider's own long-running processes (daemons, monitor) by name pattern.
  for p in $(ls /proc | grep -E '^[0-9]+$'); do
    c=$( { tr '\0' '\n' < "/proc/$p/cmdline"; } 2>/dev/null | head -n1); c=${c##*/}
    case "$c" in zygiskd*|zygisk-ptrace*|zygisk_ptrace*|zygisk-monitor*) echo "proc '$c' pss_kb=$(pss "$p") rss_kb=$(rss "$p")" ;; esac
  done
  am force-stop com.android.settings
  i=0; while [ "$i" -lt "$RUNS" ]; do
    i=$((i + 1)); sleep 2
    t=$(am start -S -W -n com.android.settings/.Settings 2>/dev/null | sed -n 's/^TotalTime: //p')
    echo "settings_cold_start_ms run$i=$t"
    am force-stop com.android.settings
  done
  # K13: KriZygisk's own time per sampled app start (launch.status; absent for other providers).
  sed -n 's/^\(samples\|median_us\|p90_us\|max_us\)=/launch \1=/p' /data/system_de/nyazygisk/launch.status 2>/dev/null
} > "$OUT" 2>&1
echo "written: $OUT"
