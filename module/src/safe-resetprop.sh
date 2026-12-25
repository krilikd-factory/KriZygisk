#!/system/bin/sh
# KriZygisk: Safe resetprop for OnePlus - automatic, once per boot, on a supported OnePlus only.
#
#   sh safe-resetprop.sh boot     one pass per boot (boot-completed stage; the loader's service
#                                 stage call and Magisk's resetprop -w path end up here too)
#   sh safe-resetprop.sh status   print the last status snapshot
#
# What it may write is fixed here and nowhere else: a key + exact value allowlist. Nothing is
# read from spoof.prop, config.prop or any other editable file; no eval, no `sh -c`, no value
# from a file ever reaches resetprop. (Until v2.7 a WebUI switch, preview and manual apply
# existed; the policy is unchanged, it now runs by itself and has no switch.)
#
# Gates, all fail-closed (zero writes when any of them does not pass):
#   - this boot is not a KriZygisk Safe mode boot (the boot guard's marker is absent);
#   - sys.boot_completed=1 already: no waiting and no polling - a call before that only says
#     waiting_boot and the boot-completed stage runs the pass;
#   - at least two read-only system signals agree the device is a OnePlus, none disagrees
#     (an override this script could make is never one of the signals; OPPO/realme, the same
#     ColorOS family, count neither way, so OPPO vendor fields on a OnePlus do not block it);
#   - resetprop is present.
# Per key: an absent property is never created (skipped_absent); resetprop and getprop must
# read the same value before anything is decided (error_read_mismatch otherwise); a correct
# value is never rewritten (already_ok); after a write both readers must return the target
# (applied, else error_write / error_readback).
# One pass per boot (boot_id): later calls in the same boot change nothing, even if another
# component changes a value afterwards - no fight over it; the next boot checks again.
#
# This is not a root, Zygisk, bootloader or attestation hiding feature. It touches no
# ro.boot.*, verified-boot, vbmeta, warranty, OEM unlock, build identity or persist.* key,
# and never generates a vbmeta digest.

WORK_DIR="${SRP_WORK_DIR:-@WORK_DIRECTORY@}"
CONFIG="$WORK_DIR/config.prop"
STATUS="$WORK_DIR/safe-resetprop.status"
BOOT_MARK="$WORK_DIR/safe-resetprop.boot"
# The root manager starts boot scripts with umask 0: without this every file here would be 0666.
umask 022
LOCK="$WORK_DIR/safe-resetprop.lock"
BOOT_ID_FILE="${SRP_PROC:-/proc}/sys/kernel/random/boot_id"
SAFE_MARK="${SRP_SAFE_MARK:-/data/adb/krizygisk/safe_mode}"

# The allowlist: key, exact value, and whether the key may only be touched when it exists
# (all of them: an absent key is never created).
ALLOW="ro.debuggable=0 ro.secure=1 ro.adb.secure=1 ro.force.debuggable=0"

ACTION="${1:-status}"

find_resetprop() {
  if command -v resetprop >/dev/null 2>&1; then RP="resetprop"; RP_SUB=""
  elif [ -x /data/adb/ksu/bin/resetprop ]; then RP="/data/adb/ksu/bin/resetprop"; RP_SUB=""
  elif [ -x /data/adb/ap/bin/resetprop ]; then RP="/data/adb/ap/bin/resetprop"; RP_SUB=""
  elif [ -x /data/adb/magisk/magisk ]; then RP="/data/adb/magisk/magisk"; RP_SUB="resetprop"
  else RP=""; return 1
  fi
  return 0
}

# rp_get KEY -> prints the value; non-zero when the property does not exist.
# $RP_SUB is unquoted on purpose: empty, it adds no argument; otherwise it is the one word
# "resetprop" (magisk's applet name).
rp_get() { "$RP" $RP_SUB "$1" 2>/dev/null; }
# rp_set KEY VALUE (KEY and VALUE come from $ALLOW only)
rp_set() { "$RP" $RP_SUB -n "$1" "$2" >/dev/null 2>&1; }
gp() { getprop "$1" 2>/dev/null; }

lc() { printf '%s' "$1" | tr '[:upper:]' '[:lower:]'; }

# Device gate: prints oneplus | unsupported_device | unknown | conflicting.
device_gate() {
  yes=0; no=0
  for k in ro.product.manufacturer ro.product.brand ro.product.vendor.manufacturer ro.product.vendor.brand; do
    v=$(lc "$(gp "$k")")
    case "$v" in
      '') ;;
      oneplus) yes=$((yes + 1)) ;;
      oppo|realme) ;;
      *) no=$((no + 1)) ;;
    esac
  done
  if [ "$yes" -ge 2 ] && [ "$no" -eq 0 ]; then echo oneplus
  elif [ "$yes" -ge 1 ] && [ "$no" -ge 1 ]; then echo conflicting
  elif [ "$yes" -eq 0 ] && [ "$no" -ge 1 ]; then echo unsupported_device
  else echo unknown
  fi
}

boot_id() { tr -cd '0-9a-f-' < "$BOOT_ID_FILE" 2>/dev/null | cut -c1-40; }

write_status() {
  tmp="$STATUS.tmp.$$"
  {
    echo "schema=1"
    echo "state=$1"
    echo "action=$ACTION"
    echo "device=$DEVICE"
    echo "compat=untested"
    echo "applied=$N_APPLIED"
    echo "already_ok=$N_OK"
    echo "skipped_absent=$N_ABSENT"
    echo "errors=$N_ERR"
    echo "legacy_spoof_prop=$LEGACY"
    printf '%s' "$KEYS"
  } > "$tmp" 2>/dev/null && mv -f "$tmp" "$STATUS" 2>/dev/null
  rm -f "$tmp" 2>/dev/null
  chmod 0644 "$STATUS" 2>/dev/null
  return 0
}

N_APPLIED=0; N_OK=0; N_ABSENT=0; N_ERR=0; KEYS=""; DEVICE=unchecked
LEGACY=absent; [ -e "$WORK_DIR/spoof.prop" ] && LEGACY=present_not_applied

finish() { write_status "$1"; release; exit 0; }

release() { [ -n "$HELD" ] && rm -rf "$LOCK" 2>/dev/null; HELD=""; }

acquire() {
  if mkdir "$LOCK" 2>/dev/null; then echo $$ > "$LOCK/pid"; HELD=1; return 0; fi
  old=$(tr -cd '0-9' < "$LOCK/pid" 2>/dev/null)
  if [ -n "$old" ] && [ -d "/proc/$old" ]; then return 1; fi
  rm -rf "$LOCK" 2>/dev/null
  mkdir "$LOCK" 2>/dev/null || return 1
  echo $$ > "$LOCK/pid"; HELD=1; return 0
}

case "$ACTION" in
  status) [ -f "$STATUS" ] && cat "$STATUS"; exit 0 ;;
  boot) ;;
  *) echo "usage: $0 boot|status" >&2; exit 2 ;;
esac

[ -d "$WORK_DIR" ] || exit 0
HELD=""
# Another pass holds the lock: it writes the status; this call leaves it alone.
acquire || exit 0

bid=$(boot_id)
if [ -n "$bid" ] && [ -f "$BOOT_MARK" ] && [ "$(cat "$BOOT_MARK" 2>/dev/null)" = "$bid" ]; then
  # This boot was handled already (another stage, a late load): nothing to do, nothing read.
  release; exit 0
fi

# Safe mode (KriZygisk's boot guard): this boot runs without Zygisk and changes nothing else.
if [ -e "$SAFE_MARK" ]; then finish safe_mode; fi

# Not yet booted: say so and stop; the boot-completed stage runs the pass. No wait, no poll.
[ "$(gp sys.boot_completed)" = 1 ] || finish waiting_boot

find_resetprop || finish error_no_resetprop

DEVICE=$(device_gate)
[ "$DEVICE" = oneplus ] || { [ -n "$bid" ] && echo "$bid" > "$BOOT_MARK" 2>/dev/null; finish "$DEVICE"; }
[ -n "$bid" ] && { echo "$bid" > "$BOOT_MARK" 2>/dev/null; }

for pair in $ALLOW; do
  key=${pair%%=*}; want=${pair#*=}
  if ! cur=$(rp_get "$key"); then
    N_ABSENT=$((N_ABSENT + 1)); KEYS="${KEYS}key.$key=skipped_absent
"; continue
  fi
  # Two readers must agree before anything is decided.
  if [ "$cur" != "$(gp "$key")" ]; then
    N_ERR=$((N_ERR + 1)); KEYS="${KEYS}key.$key=error_read_mismatch
"; continue
  fi
  if [ -z "$cur" ]; then
    N_ABSENT=$((N_ABSENT + 1)); KEYS="${KEYS}key.$key=skipped_absent
"; continue
  fi
  if [ "$cur" = "$want" ]; then
    N_OK=$((N_OK + 1)); KEYS="${KEYS}key.$key=already_ok
"; continue
  fi
  if ! rp_set "$key" "$want"; then
    N_ERR=$((N_ERR + 1)); KEYS="${KEYS}key.$key=error_write
"; continue
  fi
  # Independent read-back: both readers must now return the target.
  if [ "$(rp_get "$key")" = "$want" ] && [ "$(gp "$key")" = "$want" ]; then
    N_APPLIED=$((N_APPLIED + 1)); KEYS="${KEYS}key.$key=applied:$want
"
  else
    N_ERR=$((N_ERR + 1)); KEYS="${KEYS}key.$key=error_readback
"
  fi
done

if [ "$N_ERR" -gt 0 ] && [ "$N_APPLIED" -gt 0 ]; then finish partial; fi
if [ "$N_ERR" -gt 0 ]; then finish error; fi
if [ "$N_APPLIED" -gt 0 ]; then finish applied; fi
finish already_ok
