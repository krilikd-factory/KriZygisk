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

# Exactly one Zygisk implementation may be enabled. KriZygisk shares the family id
# (zygisksu), so it replaces an installed Zygisk Next/NeoZygisk/NyaZygisk in place. Another
# enabled implementation under its own id (ReZygisk, BreZygisk, YukiZygisk, OnyxZygisk) would
# run next to it: stop here and say what to do, never disable or remove it ourselves.
krz_conflicts=""
for krz_d in /data/adb/modules/*; do
  [ -d "$krz_d" ] || continue
  [ -f "$krz_d/module.prop" ] || continue
  [ -e "$krz_d/disable" ] && continue
  [ -e "$krz_d/remove" ] && continue
  krz_id=$(sed -n 's/^id=//p' "$krz_d/module.prop" | head -n 1 | tr -d '\r' | tr '[:upper:]' '[:lower:]')
  case "$krz_id" in
    rezygisk|yukizygisk|onyxzygisk) krz_conflicts="$krz_conflicts $krz_id" ;;
  esac
done
if [ -n "$krz_conflicts" ]; then
  ui_print "*********************************************************"
  ui_print "! Another Zygisk implementation is enabled:$krz_conflicts"
  ui_print "! Two Zygisk implementations must not run at the same time."
  ui_print "! Remove it in your root manager, reboot,"
  ui_print "! then install KriZygisk again. Nothing was changed."
  abort    "*********************************************************"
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
