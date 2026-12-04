# shellcheck disable=SC2034
SKIPUNZIP=1

DEBUG=@DEBUG@
MIN_APATCH_VERSION=@MIN_APATCH_VERSION@
MIN_KSU_VERSION=@MIN_KSU_VERSION@
MIN_KSUD_VERSION=@MIN_KSUD_VERSION@
MAX_KSU_VERSION=@MAX_KSU_VERSION@
MIN_MAGISK_VERSION=@MIN_MAGISK_VERSION@

if [ "$BOOTMODE" ] && [ "$APATCH" ]; then
  ui_print "- Installing from APatch or an APatch fork (FolkPatch, ...)"
  if ! [ "$APATCH_VER_CODE" ] || [ "$APATCH_VER_CODE" -lt "$MIN_APATCH_VERSION" ]; then
    ui_print "*********************************************************"
    ui_print "! APatch version is too old!"
    ui_print "! Please update APatch to latest version"
    abort    "*********************************************************"
  fi
  if [ "$(which magisk)" ]; then
    ui_print "*********************************************************"
    ui_print "! Multiple root implementation is NOT supported!"
    ui_print "! Please uninstall Magisk before installing KriZygisk"
    abort    "*********************************************************"
  fi
elif [ "$BOOTMODE" ] && [ "$KSU" ]; then
  # KernelSU and every fork of it (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU,
  # RKSU, ...) install through ksud with the same variables, paths and module format.
  ui_print "- Installing from KernelSU or a KernelSU fork (Next, SukiSU, ReSukiSU, YukiSU, ...)"
  ui_print "- KernelSU version: $KSU_KERNEL_VER_CODE (kernel) + $KSU_VER_CODE (ksud)"
  if ! [ "$KSU_KERNEL_VER_CODE" ] || [ "$KSU_KERNEL_VER_CODE" -lt "$MIN_KSU_VERSION" ]; then
    ui_print "*********************************************************"
    ui_print "! KernelSU version is too old!"
    ui_print "! Please update KernelSU to latest version"
    abort    "*********************************************************"
  elif [ "$KSU_KERNEL_VER_CODE" -ge "$MAX_KSU_VERSION" ]; then
    # Forks number their versions on their own scale; above the stock range is a fork, not a
    # problem: the interface KriZygisk uses is the same.
    ui_print "- KernelSU fork with its own version scale: supported"
  fi
  if ! [ "$KSU_VER_CODE" ] || [ "$KSU_VER_CODE" -lt "$MIN_KSUD_VERSION" ]; then
    ui_print "*********************************************************"
    ui_print "! ksud version is too old!"
    ui_print "! Please update KernelSU Manager to latest version"
    abort    "*********************************************************"
  fi
  if [ "$(which magisk)" ]; then
    ui_print "*********************************************************"
    ui_print "! Multiple root implementation is NOT supported!"
    ui_print "! Please uninstall Magisk before installing KriZygisk"
    abort    "*********************************************************"
  fi
elif [ "$BOOTMODE" ] && [ "$MAGISK_VER_CODE" ]; then
  ui_print "- Installing from Magisk or a Magisk fork (Kitsune Mask, Magisk Alpha, ...)"
  if [ "$MAGISK_VER_CODE" -lt "$MIN_MAGISK_VERSION" ]; then
    ui_print "*********************************************************"
    ui_print "! Magisk version is too old!"
    ui_print "! Please update Magisk to latest version"
    abort    "*********************************************************"
  fi
else
  ui_print "*********************************************************"
  ui_print "! Install from recovery is not supported"
  ui_print "! Install it from your root manager app (KernelSU and forks, APatch, Magisk)"
  abort    "*********************************************************"
fi

VERSION=$(grep_prop version "${TMPDIR}/module.prop")
ui_print "- Installing KriZygisk $VERSION"
ui_print "- KriZygisk: an independent fork of NyaZygisk/NeoZygisk (GPL-3.0)"

# Exactly one Zygisk implementation may run. KriZygisk shares the family id (zygisksu), so it
# replaces an installed Zygisk Next/NeoZygisk/NyaZygisk in place. Anything else that injects
# Zygote would run next to it. This installer never disables, removes or edits another
# module: it stops for what would run next to KriZygisk after the reboot, warns about what is
# installed but off, and lists files a removed implementation left behind (kept as they are).
#
# A provider is a module other than this one whose id is a known provider id, or that ships a
# provider's own files (a Zygisk daemon, ptrace injector or libzygisk.so). Zygisk modules
# (zygisk/*.so: LSPosed, Shamiko, ...) are not providers and are never matched.
krz_low() { tr -d '\r' | tr '[:upper:]' '[:lower:]'; }
krz_provider() {  # module dir -> prints a short label when it is a provider
  krz_i=$(sed -n 's/^id=//p' "$1/module.prop" 2>/dev/null | head -n 1 | krz_low | tr -cd 'a-z0-9._-')
  case "$krz_i" in
    rezygisk|yukizygisk|onyxzygisk|zygisksu) ;;
    # ls prints the ones that exist (and fails if any one is missing, so its output decides).
    *) [ -n "$(ls "$1"/bin/zygiskd* "$1"/bin/*/zygiskd "$1"/bin/zygisk-ptrace* "$1"/lib*/libzygisk.so "$1"/lib*/*/libzygisk.so 2>/dev/null)" ] || return 1 ;;
  esac
  krz_n=$(sed -n 's/^name=//p' "$1/module.prop" 2>/dev/null | head -n 1 | tr -cd 'A-Za-z0-9 ._()-' | cut -c1-32)
  echo "${krz_n:-${1##*/}} (${1##*/})"
}
krz_conflicts=""; krz_off=""; krz_ids=" "
for krz_d in /data/adb/modules/* /data/adb/modules_update/*; do
  [ -d "$krz_d" ] || continue
  krz_b=${krz_d##*/}
  krz_ids="$krz_ids$(printf '%s' "$krz_b" | krz_low) $(sed -n 's/^id=//p' "$krz_d/module.prop" 2>/dev/null | head -n 1 | krz_low | tr -cd 'a-z0-9._-') "
  [ "$krz_b" = "$MODID" ] && continue
  krz_l=$(krz_provider "$krz_d") || continue
  krz_m="/data/adb/modules/$krz_b"
  if [ -e "$krz_m/remove" ]; then
    ui_print "- $krz_l: removal pending, gone after the reboot"
  elif [ -e "$krz_m/disable" ]; then
    case "$krz_off" in *"$krz_l"*) ;; *) krz_off="$krz_off
!   $krz_l" ;; esac
  else
    case "$krz_d" in /data/adb/modules_update/*) krz_l="$krz_l, installed, waits for a reboot" ;; esac
    case "$krz_conflicts" in *"(${krz_b})"*) ;; *) krz_conflicts="$krz_conflicts
!   $krz_l" ;; esac
  fi
done
# Magisk's own Zygisk injects Zygote by itself; its saved setting is what the next boot uses.
if [ "$MAGISK_VER_CODE" ] && magisk --sqlite "SELECT value FROM settings WHERE key='zygisk'" 2>/dev/null | grep -q 'value=1'; then
  krz_conflicts="$krz_conflicts
!   Magisk's built-in Zygisk (Magisk app > Settings > Zygisk)"
fi
if [ -n "$krz_conflicts" ]; then
  ui_print "*********************************************************"
  ui_print "! Another Zygisk implementation would run next to KriZygisk:$krz_conflicts"
  ui_print "! Two Zygisk implementations must not run at the same time."
  ui_print "! Remove it in your root manager (or turn Magisk's Zygisk"
  ui_print "! off), then install KriZygisk again. Nothing was changed."
  abort    "*********************************************************"
fi
if [ -n "$krz_off" ]; then
  ui_print "! Installed but disabled Zygisk implementation:$krz_off"
  ui_print "!   Left as it is. Remove it in your root manager: if it is"
  ui_print "!   enabled again, KriZygisk does not start next to it."
fi
# YukiSU stages its built-in YukiZygisk in its own directory, and with it switched on its ksud
# disables other Zygisk modules, this one included. Its on/off state is not readable here.
krz_ksud=""; for krz_k in /data/adb/ksud /data/adb/ksu/bin/ksud; do [ -f "$krz_k" ] && { krz_ksud="$krz_k"; break; }; done
krz_yuki=0; [ -n "$krz_ksud" ] && grep -qa -m 1 'yukizygisk' "$krz_ksud" 2>/dev/null && krz_yuki=1
if [ "$krz_yuki" = 1 ] && { [ -d /data/adb/ksu/lib/yukizygisk ] || [ -d /data/adb/ksu/yukizygisk ]; }; then
  ui_print "! YukiSU: switch its built-in YukiZygisk off in the YukiSU"
  ui_print "!   app, or YukiSU disables KriZygisk at the next boot."
fi
# Files a removed implementation left behind: a name with "zygisk" that no installed module
# (in any state, by directory or id) owns, in the places providers keep data and boot scripts.
# A provider replaced in place by KriZygisk (same id) never ran its own uninstall.sh, so its
# data stays; a boot script left in service.d still runs at every boot. They are listed and
# kept unless the user presses Vol+ here: then they are moved, not deleted, into
# /data/adb/krizygisk/leftovers.d/<time>/ under their full path, with a manifest, so moving
# them back restores them exactly (KriZygisk's own uninstall removes that directory).
krz_left=""
for krz_dir in /data/adb /data/adb/post-fs-data.d /data/adb/service.d /data/adb/post-mount.d /data/adb/boot-completed.d /data/system_de; do
  [ -d "$krz_dir" ] || continue
  for krz_p in $(ls "$krz_dir" 2>/dev/null | grep -i zygisk); do
    krz_q=$(printf '%s' "$krz_p" | krz_low)
    case "$krz_dir/$krz_q" in /data/adb/krizygisk|"@WORK_DIRECTORY@") continue ;; esac
    krz_own=0
    for krz_i in $krz_ids; do case "$krz_q" in "$krz_i"*) krz_own=1 ;; esac; done
    [ "$krz_own" = 1 ] || krz_left="$krz_left$krz_dir/$krz_p
"
  done
done
[ "$krz_yuki" = 0 ] && for krz_p in /data/adb/ksu/lib/yukizygisk /data/adb/ksu/yukizygisk; do
  [ -d "$krz_p" ] && krz_left="$krz_left$krz_p
"
done
mkdir -p /data/adb/krizygisk && chmod 0700 /data/adb/krizygisk
# Vol+ within 10 s; anything else, no key events or no getevent: no.
krz_vol_up() {
  command -v getevent >/dev/null 2>&1 || return 1
  case "$(timeout 10 getevent -lq 2>/dev/null | grep -m 1 -E 'KEY_VOLUME(UP|DOWN) +DOWN')" in *KEY_VOLUMEUP*) return 0 ;; esac
  return 1
}
if [ -n "$krz_left" ]; then
  ui_print "- Left by a removed Zygisk implementation (not used by any module):"
  printf '%s' "$krz_left" | while IFS= read -r krz_p; do ui_print "    $krz_p"; done
  ui_print "  Vol+  move them aside (reversible, nothing is deleted)"
  ui_print "  Vol-  or wait 10 s: keep them as they are"
  if krz_vol_up; then
    krz_q="/data/adb/krizygisk/leftovers.d/$(date +%Y%m%d-%H%M%S)"
    mkdir -p "$krz_q"
    printf '%s' "$krz_left" | while IFS= read -r krz_p; do
      mkdir -p "$krz_q${krz_p%/*}" && mv "$krz_p" "$krz_q$krz_p" && echo "$krz_p" >> "$krz_q/manifest" \
        && ui_print "    moved: $krz_p"
    done
    ui_print "  Kept in $krz_q (full paths, manifest); move back to restore."
    rm -f /data/adb/krizygisk/leftovers
  else
    ui_print "  Kept as they are."
    printf '%s' "$krz_left" > /data/adb/krizygisk/leftovers
  fi
else
  rm -f /data/adb/krizygisk/leftovers
fi
if [ -f "/data/adb/modules/$MODID/module.prop" ]; then
  krz_prev=$(sed -n 's/^name=//p' "/data/adb/modules/$MODID/module.prop" | head -n 1 | tr -cd 'A-Za-z0-9 ._-' | cut -c1-40)
  case "$krz_prev" in
    KriZygisk*) ;;
    *) ui_print "- Replaces the installed ${krz_prev:-Zygisk module} ($MODID) after the reboot" ;;
  esac
fi

# check android
if [ "$API" -lt 25 ]; then
  ui_print "! Unsupported sdk: $API"
  abort "! Minimal supported sdk is 25 (Android 7.1)"
else
  ui_print "- Device sdk: $API"
fi

# check architecture
if [ "$ARCH" != "arm" ] && [ "$ARCH" != "arm64" ] && [ "$ARCH" != "x64" ] && [ "$ARCH" != "riscv64" ]; then
  abort "! Unsupported platform: $ARCH"
else
  ui_print "- Device platform: $ARCH"
fi

ui_print "- Extracting verify.sh"
unzip -o "$ZIPFILE" 'verify.sh' -d "$TMPDIR" >&2
if [ ! -f "$TMPDIR/verify.sh" ]; then
  ui_print "*********************************************************"
  ui_print "! Unable to extract verify.sh!"
  ui_print "! This zip may be corrupted, please try downloading again"
  abort    "*********************************************************"
fi
. "$TMPDIR/verify.sh"
extract "$ZIPFILE" 'customize.sh'  "$TMPDIR/.vunzip"
extract "$ZIPFILE" 'verify.sh'     "$TMPDIR/.vunzip"
extract "$ZIPFILE" 'sepolicy.rule' "$TMPDIR"

if [ "$KSU" ]; then
  ui_print "- Checking SELinux patches"
  if ! check_sepolicy "$TMPDIR/sepolicy.rule"; then
    ui_print "*********************************************************"
    ui_print "! ksud rejected our SELinux rules!"
    ui_print "! Please report this along with your ksud version"
    abort    "*********************************************************"
  fi
fi

ui_print "- Extracting module files"
extract "$ZIPFILE" 'module.prop'               "$MODPATH"
extract "$ZIPFILE" 'safe-resetprop.sh'         "$MODPATH"
extract "$ZIPFILE" 'post-fs-data.sh'           "$MODPATH"
extract "$ZIPFILE" 'late-load.sh'              "$MODPATH"
extract "$ZIPFILE" 'post-mount.sh'             "$MODPATH"
extract "$ZIPFILE" 'hotinstall.sh'            "$MODPATH"
extract "$ZIPFILE" 'service.sh'                "$MODPATH"
extract "$ZIPFILE" 'uninstall.sh'              "$MODPATH"
extract "$ZIPFILE" 'emulated-soft-reboot.sh'   "$MODPATH"
extract "$ZIPFILE" 'diagnostics.sh'            "$MODPATH"
extract "$ZIPFILE" 'boot-completed.sh'         "$MODPATH"
extract "$ZIPFILE" 'action.sh'                 "$MODPATH"
ui_print "- Extracting WebUI files"
unzip -o "$ZIPFILE" "webroot/*" -x "*.sha256" -d "$MODPATH" >&2
mv "$TMPDIR/sepolicy.rule" "$MODPATH"

WORK_DIR="@WORK_DIRECTORY@"

mkdir -p "$WORK_DIR"
chmod 0550 "$WORK_DIR"
chcon u:object_r:system_file:s0 "$WORK_DIR"
chown system:system "$WORK_DIR"

# First install only (no earlier KriZygisk and no saved settings): start with anonymous memory,
# the custom linker and init release after boot on; crash protection is on by default anyway.
# An update or a reinstall over saved settings keeps the user's config.prop untouched.
if [ ! -f "$WORK_DIR/config.prop" ] && [ ! -f "/data/adb/modules/$MODID/module.prop" ]; then
  ui_print "- First install: default settings"
  printf 'anonymous_memory=1\ncustom_linker=1\ndetach_init_after_boot=1\n' > "$WORK_DIR/config.prop"
fi

if [ -f "$WORK_DIR/config.prop" ]; then
  chmod 0644 "$WORK_DIR/config.prop"
  chcon u:object_r:system_file:s0 "$WORK_DIR/config.prop"
  chown system:system "$WORK_DIR/config.prop"
fi

# KriZygisk ships no spoof.prop and never applies one. A spoof.prop left by an earlier
# NyaZygisk install is kept (it is the user's file) but no longer read; the only property
# writer is the opt-in safe profile (safe-resetprop.sh, OFF by default).
if [ -f "$WORK_DIR/spoof.prop" ]; then
  ui_print "- Found an earlier spoof.prop: kept, but KriZygisk does not apply it"
  chmod 0600 "$WORK_DIR/spoof.prop"
  chcon u:object_r:system_file:s0 "$WORK_DIR/spoof.prop"
  chown root:root "$WORK_DIR/spoof.prop"
fi

# Only the directories this ABI fills: a 64-bit install used to carry an empty lib/ (one more
# directory entry in the manager's size and in the module tree, nothing in it).
mkdir "$MODPATH/bin"
if [ "$ARCH" = "arm" ]; then mkdir "$MODPATH/lib"; else mkdir "$MODPATH/lib64"; fi

if [ "$ARCH" = "x64" ]; then
  ui_print "- Extracting x64 libraries"
  extract "$ZIPFILE" 'bin/x86_64/zygiskd' "$MODPATH/bin" true
  mv "$MODPATH/bin/zygiskd" "$MODPATH/bin/zygiskd64"
  extract "$ZIPFILE" 'lib/x86_64/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/x86_64/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/zygisk-ptrace64"
elif [ "$ARCH" = "arm" ]; then
  ui_print "- Extracting arm libraries"
  extract "$ZIPFILE" 'bin/armeabi-v7a/zygiskd' "$MODPATH/bin" true
  mv "$MODPATH/bin/zygiskd" "$MODPATH/bin/zygiskd32"
  extract "$ZIPFILE" 'lib/armeabi-v7a/libzygisk.so' "$MODPATH/lib" true
  extract "$ZIPFILE" 'lib/armeabi-v7a/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/zygisk-ptrace32"
elif [ "$ARCH" = "arm64" ]; then
  ui_print "- Extracting arm64 libraries"
  extract "$ZIPFILE" 'bin/arm64-v8a/zygiskd' "$MODPATH/bin" true
  mv "$MODPATH/bin/zygiskd" "$MODPATH/bin/zygiskd64"
  extract "$ZIPFILE" 'lib/arm64-v8a/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/arm64-v8a/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/zygisk-ptrace64"
elif [ "$ARCH" = "riscv64" ]; then
  ui_print "- Extracting riscv64 libraries"
  extract "$ZIPFILE" 'bin/riscv64/zygiskd' "$MODPATH/bin" true
  mv "$MODPATH/bin/zygiskd" "$MODPATH/bin/zygiskd64"
  extract "$ZIPFILE" 'lib/riscv64/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/riscv64/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/zygisk-ptrace64"
fi

# A new install is a new attempt: leave the boot guard's safe mode and forget earlier failed
# boots (the evidence of them stays in /data/adb/krizygisk/diag/prev_boot).
if [ -f /data/adb/krizygisk/safe_mode ]; then
  rm -f /data/adb/krizygisk/safe_mode
  ui_print "- Safe mode from earlier failed boots cleared; KriZygisk starts after the reboot"
fi
if [ -f /data/adb/krizygisk/diag/boot.state ]; then
  sed -i 's/^failed=.*/failed=0/' /data/adb/krizygisk/diag/boot.state 2>/dev/null
fi

ui_print "- Setting permissions"
set_perm_recursive "$MODPATH/bin" 0 0 0755 0755
[ -d "$MODPATH/lib" ] && set_perm_recursive "$MODPATH/lib" 0 0 0755 0644 u:object_r:system_lib_file:s0
[ -d "$MODPATH/lib64" ] && set_perm_recursive "$MODPATH/lib64" 0 0 0755 0644 u:object_r:system_lib_file:s0
set_perm_recursive "$MODPATH/webroot" 0 0 0755 0644
set_perm "$MODPATH/late-load.sh" 0 0 0755

# If Huawei's Maple is enabled, system_server is created with a special way which is out of Zygisk's control
HUAWEI_MAPLE_ENABLED=$(grep_prop ro.maple.enable)
if [ "$HUAWEI_MAPLE_ENABLED" = "1" ]; then
  ui_print "- Add ro.maple.enable=0"
  echo "ro.maple.enable=0" >>"$MODPATH/system.prop"
fi

# Only hot-install on a temp-root (KSU_LATE_LOAD=1) fresh install where no previous
# KriZygisk/NyaZygisk session is running and no system.prop needs a boot stage. Any in-place
# upgrade or persistent-root install requires a reboot so a fresh zygote maps the new
# libzygisk.so cleanly alongside the new monitor and daemon.
if [ "$KSU" ] && [ "$KSU_LATE_LOAD" = "1" ] && [ ! -d "/data/adb/modules/$MODID" ] && [ ! -f "$MODPATH/system.prop" ]; then
  ui_print "- Temp-root fresh install: applying without a reboot"
  export MODULE_HOT_INSTALL_REQUEST=true
  export MODULE_HOT_RUN_SCRIPT=hotinstall.sh
elif [ "$KSU" ] && [ -d "/data/adb/modules/$MODID" ]; then
  # Update without a full reboot (KernelSU family with ksud hot install): the new files go live
  # now, the running monitor, daemon and the injector inside Zygote stay the old ones - nothing
  # mixes versions. A userspace restart ("soft reboot", ~20 s, no kernel reboot) then starts
  # the new ones: KriZygisk's WebUI offers it, or enable "Soft reboot after module flash" in
  # KernelSU Next's developer settings. A manager without hot install installs as before.
  ui_print "- Update: applies with a quick userspace restart (no full reboot needed)"
  touch "$MODPATH/.hot_upgrade"
  export MODULE_HOT_INSTALL_REQUEST=true
  export MODULE_HOT_RUN_SCRIPT=hotinstall.sh
fi
