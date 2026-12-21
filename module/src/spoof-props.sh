#!/system/bin/sh
# KriZygisk: the property list of spoof.prop (inherited from NyaZygisk), OFF by default.
#
#   sh spoof-props.sh boot     one pass per boot, only with spoof_props=1 in config.prop
#
# Unlike safe-resetprop.sh (a fixed OnePlus allowlist that runs by itself) this applies the
# editable list in <work dir>/spoof.prop, ro.boot.*, verified boot and vbmeta keys included.
# Such keys can break fingerprint/TEE or OTA checks on some ROMs, which is why KriZygisk keeps
# it behind a switch: nothing is written unless spoof_props=1.
#
# Only properties the ROM already has are rewritten, and only when the value differs; an absent
# key is never created and no vbmeta digest is generated. The inherited list names ~45 keys from
# every vendor; created on a ROM that never sets them (vendor.boot.verifiedbootstate,
# ro.vendor.boot.*, ro.boot.selinux, sys.oem_unlock_allowed, ro.boot.bootmode, ...) they form
# the NyaZygisk spoof.prop set itself, which detectors report as "Nyazygisk Detected" (seen on
# a OnePlus 15, ColorOS 17: the verdict went away with spoof_props=0, all existing keys there
# already held the listed values, so the created keys were the only writes). Gates, all fail-closed: the
# switch, no KriZygisk Safe mode boot, sys.boot_completed=1 (the boot-completed stage calls
# this; nothing waits or polls), resetprop present, one pass per boot (boot_id).

TMP_PATH="${SRP_WORK_DIR:-@WORK_DIRECTORY@}"
SPOOF_FILE="$TMP_PATH/spoof.prop"
CONFIG="$TMP_PATH/config.prop"
BOOT_MARK="$TMP_PATH/spoof-props.boot"
SAFE_MARK="${SRP_SAFE_MARK:-/data/adb/krizygisk/safe_mode}"
BOOT_ID_FILE="${SRP_PROC:-/proc}/sys/kernel/random/boot_id"
STAGE="${1:-boot}"

[ "$STAGE" = boot ] || { echo "usage: $0 boot" >&2; exit 2; }
[ -f "$SPOOF_FILE" ] || exit 0
grep -qx 'spoof_props=1' "$CONFIG" 2>/dev/null || exit 0
[ -e "$SAFE_MARK" ] && exit 0
[ "$(getprop sys.boot_completed 2>/dev/null)" = 1 ] || exit 0
bid=$(tr -cd '0-9a-f-' < "$BOOT_ID_FILE" 2>/dev/null | cut -c1-40)
if [ -n "$bid" ]; then
  [ "$(cat "$BOOT_MARK" 2>/dev/null)" = "$bid" ] && exit 0
  echo "$bid" > "$BOOT_MARK" 2>/dev/null
fi

if command -v resetprop >/dev/null 2>&1; then
  run_resetprop_get() { resetprop "$1" 2>/dev/null; }
  run_resetprop_n() { resetprop -n "$1" "$2"; }
elif [ -x /data/adb/ksu/bin/resetprop ]; then
  run_resetprop_get() { /data/adb/ksu/bin/resetprop "$1" 2>/dev/null; }
  run_resetprop_n() { /data/adb/ksu/bin/resetprop -n "$1" "$2"; }
elif [ -x /data/adb/ap/bin/resetprop ]; then
  run_resetprop_get() { /data/adb/ap/bin/resetprop "$1" 2>/dev/null; }
  run_resetprop_n() { /data/adb/ap/bin/resetprop -n "$1" "$2"; }
elif [ -x /data/adb/magisk/magisk ]; then
  run_resetprop_get() { /data/adb/magisk/magisk resetprop "$1" 2>/dev/null; }
  run_resetprop_n() { /data/adb/magisk/magisk resetprop -n "$1" "$2"; }
else
  log -p w -t "zygisk-sh" "spoof-props: resetprop not found, skipping"
  exit 0
fi

# VBMeta metadata that varies legitimately across Android/AVB releases (e.g. AVB 1.3
# or larger partition sizes): a present non-empty value is the ROM's own and is kept; only an
# existing key that reads empty or zero is filled in (avb_version from ro.boot.avb_version
# when that one is set).
is_fallback_vbmeta_prop() {
  case "$1" in
    ro.boot.vbmeta.size|ro.boot.vbmeta.avb_version)
      return 0
      ;;
    *)
      return 1
      ;;
  esac
}

apply_prop() {
  p_key="$1"
  p_val="$2"

  # Absent on this ROM: never created.
  cur=$(run_resetprop_get "$p_key") || return 0

  if is_fallback_vbmeta_prop "$p_key"; then
    case "$cur" in
      ""|0|0.0) ;;
      *) return 0 ;;
    esac
    if [ "$p_key" = "ro.boot.vbmeta.avb_version" ]; then
      if boot_avb=$(run_resetprop_get "ro.boot.avb_version"); then
        case "$boot_avb" in
          ""|0|0.0) ;;
          *) p_val="$boot_avb" ;;
        esac
      fi
    fi
  fi

  [ "$cur" = "$p_val" ] && return 0
  run_resetprop_n "$p_key" "$p_val"
}

CR=$(printf '\r')

while IFS= read -r line || [ -n "$line" ]; do
  line=${line%"$CR"}
  line="${line#"${line%%[![:space:]]*}"}"
  case "$line" in
    ""|\#*) continue ;;
    *=*) ;;
    *) continue ;;
  esac

  key=${line%%=*}
  val=${line#*=}
  key="${key%"${key##*[![:space:]]}"}"
  val="${val#"${val%%[![:space:]]*}"}"
  val="${val%"${val##*[![:space:]]}"}"
  case "$key" in
    ""|-*) continue ;;
  esac

  apply_prop "$key" "$val"
done < "$SPOOF_FILE"
