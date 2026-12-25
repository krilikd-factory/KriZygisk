# KriZygisk boot helpers, sourced with "." by the boot stages and by diagnostics.sh: the late
# stages read the boot guard's state without forking a shell that parses all of diagnostics.sh.
# Builtins only, except what boot_completed has to change.
# The KZ_* overrides exist for the host tests (module/test/diagnostics/run.sh) only.
# WD: the daemon's work directory (config.prop and the status files it publishes).
WD="${KZ_WORK_DIR:-@WORK_DIRECTORY@}"
DIAG_ROOT="${KZ_DIAG_ROOT:-/data/adb/krizygisk}"
DIAG="$DIAG_ROOT/diag"
BOOT_ID_FILE="${KZ_BOOT_ID_FILE:-/proc/sys/kernel/random/boot_id}"
STATE="$DIAG/boot.state"
BID=; { read -r BID < "$BOOT_ID_FILE"; } 2>/dev/null
# The boot timeline: PHASE=SECONDS lines (/proc/uptime) in boot_timeline.status, from
# post-fs-data to boot completed; the monitor adds when Zygote was injected and system_server
# started. Builtins only: it costs post-fs-data no process.
tl() {
  up=; { read -r up _ < "${KZ_UPTIME:-/proc/uptime}"; } 2>/dev/null
  [ "$2" = reset ] && { true > "$WD/boot_timeline.status"; } 2>/dev/null
  { echo "$1=$up" >> "$WD/boot_timeline.status"; } 2>/dev/null
}
# boot.state into S_boot_id, S_completed, S_failed, S_active (write_state keeps them current).
# active=0 counts only with owner=krizygisk: KriZygisk up to v4.8 (id zygisksu), on next to this
# one for a boot, writes it for itself, and it must not stop this one's later stages.
load_state() {
  S_boot_id= S_completed= S_failed= S_active= S_owner=
  [ -f "$STATE" ] || return 0
  while IFS== read -r k v; do
    case "$k" in boot_id) S_boot_id=$v ;; completed) S_completed=$v ;; failed) S_failed=$v ;; active) S_active=$v ;; owner) S_owner=$v ;; esac
  done < "$STATE"
  [ "$S_active" = 0 ] && [ "$S_owner" != krizygisk ] && S_active=1
  return 0
}
write_state() {
  S_boot_id=$1 S_completed=$2 S_failed=$3 S_active=$4
  case "$4" in 0) set -- "$@" 'owner=krizygisk
' ;; *) set -- "$@" '' ;; esac
  printf 'boot_id=%s\ncompleted=%s\nfailed=%s\nactive=%s\n%s' "$@" > "$STATE.tmp" && mv "$STATE.tmp" "$STATE"
}
prepare() {
  [ -d "$DIAG" ] && return 0
  mkdir -p "$DIAG" || return 1
  chmod 0700 "$DIAG_ROOT" "$DIAG" 2>/dev/null
  return 0
}
# True when this boot runs in safe mode (later boot stages skip Zygisk then).
safe_now() {
  load_state
  [ "$S_boot_id" = "$BID" ] && [ "$S_active" = "0" ]
}
# Mark this boot as completed (only the boot that boot.state describes).
boot_completed() {
  prepare || return 0
  [ -e "$DIAG_ROOT/exec_gate/pending" ] && rm -f "$DIAG_ROOT/exec_gate/pending"
  load_state
  [ "$S_boot_id" = "$BID" ] || return 0
  tl boot_completed
  write_state "$BID" 1 0 "$S_active"
}
# KernelSU's kernel unmounts, in an app with "Umount modules", only the paths on its umount list,
# and only after someone reported that modules are mounted. The root manager's own mount code used
# to do both; a metamodule or a module that mounts by itself may do neither, and then the setting
# does nothing. When the kernel owns unmounting, put every module mount point of init's
# namespace on that list. $1: seconds before the second pass (modules that mount late).
umount_list() {
  k="${KZ_KSUD:-/data/adb/ksud}" seen=' ' n=0 bad=0
  [ "$KSU" = true ] && grep -qx unmount_owner=kernel "$WD/kernel_hiding.status" || return 0
  umount_pass
  [ "$1" = 0 ] || { sleep "$1"; umount_pass; }
}
umount_pass() {
  new=0
  while read -r _ _ _ r at o; do
    # Skipped: what no app sees, and an escaped name (a space, \040).
    case "$r $o" in /adb/*|*' KSU '*) ;; *) continue ;; esac
    case "$at$seen" in /data/adb/*|*\\*|*" $at "*) continue ;; esac
    seen="$seen$at "
    # 2 = MNT_DETACH. The newest entry is unmounted first, so nested mounts go before their parent.
    "$k" kernel umount add "$at" --flags 2 && n=$((n+1)) new=1 || bad=$((bad+1))
  done < "${KZ_MOUNTINFO:-/proc/1/mountinfo}"
  [ $new = 0 ] || "$k" kernel notify-module-mounted
  (umask 022; printf 'schema=1\npaths=%s\nfailed=%s\n' $n $bad > "$WD/umount_list.status")
}
