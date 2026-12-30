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
# FinaSU knows a Zygisk only by a list of module directory names, and krizygisk is not on it: it
# then tags every Zygisk module "Zygisk required", closes its WebUI and action, and would start its
# built-in FolkZygisk next to this one. A directory with a name from that list, without a
# module.prop (so it is no module and is not shown), answers both. Its disable and remove are links
# to this module's own, so it counts only while KriZygisk is on. FinaSU's ksud looks after the
# modules' post-fs-data scripts. A real NekoZygisk (it has a module.prop) is left alone.
finasu_mark() {  # on|off; "on" under any other root manager is "off"
  set -- "$1" "${KZ_MODULES_DIR:-/data/adb/modules}"
  m=$2/nekozygisk
  [ -e "$m/module.prop" ] && return 0
  if [ "$1" = on ] && grep -qa -m 1 folkzygisk "${2%/*}/ksud" 2>/dev/null; then
    [ -L "$m/remove" ] && return 0
    mkdir -p "$m" && ln -s ../krizygisk/disable ../krizygisk/remove "$m/"
  elif [ -d "$m" ]; then
    rm -f "$m/disable" "$m/remove"; rmdir "$m"
  fi 2>/dev/null
  return 0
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
