# shellcheck disable=SC2034
SKIPUNZIP=1

DEBUG=@DEBUG@
MIN_APATCH_VERSION=@MIN_APATCH_VERSION@
MIN_KSU_VERSION=@MIN_KSU_VERSION@
MIN_KSUD_VERSION=@MIN_KSUD_VERSION@
MAX_KSU_VERSION=@MAX_KSU_VERSION@
MIN_MAGISK_VERSION=@MIN_MAGISK_VERSION@

# Installer output in the style of the ASB installer: one frame, sections with an icon, rows
# marked ✓ (done), • (note) and ! (needs attention); a stop is framed with what to do. Russian
# when the system language is Russian, English otherwise.
KRZ_SEP="────────────────────────────────────────────"
krz_loc=$(getprop persist.sys.locale 2>/dev/null); [ -n "$krz_loc" ] || krz_loc=$(getprop ro.product.locale 2>/dev/null)
case "$krz_loc" in ru*) KRZ_RU=1 ;; *) KRZ_RU=0 ;; esac
krz_t() { if [ "$KRZ_RU" = 1 ]; then printf '%s' "$2"; else printf '%s' "$1"; fi; }
krz_sec() { ui_print " "; ui_print "  $1  $(krz_t "$2" "$3")"; }
krz_ok() { ui_print "      ✓  $(krz_t "$1" "$2")"; }
krz_note() { ui_print "      •  $(krz_t "$1" "$2")"; }
krz_warn() { ui_print "      !  $(krz_t "$1" "$2")"; }
krz_more() { ui_print "         $(krz_t "$1" "$2")"; }
krz_stop() {
  ui_print " "; ui_print "$KRZ_SEP"; ui_print "  ⛔  $(krz_t "$1" "$2")"; shift 2
  while [ $# -ge 2 ]; do ui_print "      $(krz_t "$1" "$2")"; shift 2; done
  abort "$KRZ_SEP"
}
# KriZygisk itself, by its name (plain, or in the bold letters it has had since v4.0) or its
# update URL.
krz_mine() { grep -qE '^(name=(KriZygisk|-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸)|updateJson=.*/KriZygisk/)' "$1/module.prop" 2>/dev/null; }
# This is not the first install since the last reboot, and the one before it retired the earlier
# KriZygisk (krz_retire at the end; its marks are not empty). The root manager has already dropped
# that install, so the marks are taken back first: if this install stops, the earlier version
# keeps running. Not when this module is in place already, from an earlier boot.
if [ ! -f "/data/adb/modules/$MODID/post-fs-data.sh" ]; then
  for krz_d in /data/adb/modules/zygisksu /data/adb/modules_update/zygisksu; do
    krz_mine "$krz_d" || continue
    for krz_f in "$krz_d/remove" "$krz_d/disable"; do
      [ -s "$krz_f" ] && grep -qx krizygisk "$krz_f" && rm -f "$krz_f"
    done
  done
fi
# End of the installer output helpers.

VERSION=$(grep_prop version "${TMPDIR}/module.prop")
ui_print " "
ui_print "$KRZ_SEP"
ui_print "  🌙  KriZygisk $VERSION"
ui_print "      $(krz_t 'Zygisk for KernelSU, APatch and Magisk' 'Zygisk для KernelSU, APatch и Magisk')"
ui_print "      $(krz_t 'independent fork of NyaZygisk/NeoZygisk · GPL-3.0' 'независимый форк NyaZygisk/NeoZygisk · GPL-3.0')"
ui_print "$KRZ_SEP"
krz_sec "🔑" "Root" "Root"
krz_two_roots() {
  krz_stop "Two root implementations at once are not supported" "Два root одновременно не поддерживаются" \
    "Uninstall Magisk, then install KriZygisk again." "Удали Magisk и установи KriZygisk снова."
}

if [ "$BOOTMODE" ] && [ "$APATCH" ]; then
  if ! [ "$APATCH_VER_CODE" ] || [ "$APATCH_VER_CODE" -lt "$MIN_APATCH_VERSION" ]; then
    krz_stop "APatch is too old" "APatch слишком старый" "Update APatch to the latest version." "Обнови APatch до последней версии."
  fi
  [ "$(which magisk)" ] && krz_two_roots
  krz_ok "APatch $APATCH_VER_CODE" "APatch $APATCH_VER_CODE"
elif [ "$BOOTMODE" ] && [ "$KSU" ]; then
  # KernelSU and every fork of it (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU,
  # RKSU, ...) install through ksud with the same variables, paths and module format.
  if ! [ "$KSU_KERNEL_VER_CODE" ] || [ "$KSU_KERNEL_VER_CODE" -lt "$MIN_KSU_VERSION" ]; then
    krz_stop "KernelSU is too old ($KSU_KERNEL_VER_CODE)" "KernelSU слишком старый ($KSU_KERNEL_VER_CODE)" \
      "Update KernelSU to the latest version." "Обнови KernelSU до последней версии."
  fi
  if ! [ "$KSU_VER_CODE" ] || [ "$KSU_VER_CODE" -lt "$MIN_KSUD_VERSION" ]; then
    krz_stop "ksud is too old ($KSU_VER_CODE)" "ksud слишком старый ($KSU_VER_CODE)" \
      "Update the KernelSU manager to the latest version." "Обнови приложение KernelSU до последней версии."
  fi
  [ "$(which magisk)" ] && krz_two_roots
  krz_ok "KernelSU · kernel $KSU_KERNEL_VER_CODE · ksud $KSU_VER_CODE" "KernelSU · ядро $KSU_KERNEL_VER_CODE · ksud $KSU_VER_CODE"
  # Forks number their versions on their own scale; above the stock range is a fork, not a
  # problem: the interface KriZygisk uses is the same.
  [ "$KSU_KERNEL_VER_CODE" -ge "$MAX_KSU_VERSION" ] && krz_note "a fork with its own version scale: supported" "форк со своей нумерацией версий: поддерживается"
elif [ "$BOOTMODE" ] && [ "$MAGISK_VER_CODE" ]; then
  if [ "$MAGISK_VER_CODE" -lt "$MIN_MAGISK_VERSION" ]; then
    krz_stop "Magisk is too old" "Magisk слишком старый" "Update Magisk to the latest version." "Обнови Magisk до последней версии."
  fi
  krz_ok "Magisk $MAGISK_VER_CODE" "Magisk $MAGISK_VER_CODE"
else
  krz_stop "Install from recovery is not supported" "Установка из recovery не поддерживается" \
    "Install it from your root manager app (KernelSU and forks, APatch, Magisk)." \
    "Устанавливай из приложения root-менеджера (KernelSU и форки, APatch, Magisk)."
fi

# Exactly one Zygisk implementation may run, and anything else that injects Zygote would run next
# to KriZygisk. This installer never disables, removes or edits another project's module: it
# stops for what would run next to KriZygisk after the reboot, warns about what is installed but
# off, and removes files an implementation that is gone left behind.
#
# KriZygisk's id is its own (krizygisk). Up to v4.8 it was installed under zygisksu, the id
# Zygisk Next and its forks use, so tools that go by the id took it for one of them. An earlier
# KriZygisk found under that id is the same module: it is retired at the end (krz_retire below)
# and its settings, which live outside the module directory, stay in use.
#
# A provider is a module other than this one whose id is a known provider id, or that ships a
# provider's own files (a Zygisk daemon, ptrace injector or libzygisk.so). Zygisk modules
# (zygisk/*.so: LSPosed, Shamiko, ...) are not providers and are never matched.
krz_low() { tr -d '\r' | tr '[:upper:]' '[:lower:]'; }
krz_provider() {  # module dir -> prints a short label when it is a provider
  krz_i=$(sed -n 's/^id=//p' "$1/module.prop" 2>/dev/null | head -n 1 | krz_low | tr -cd 'a-z0-9._-')
  case "$krz_i" in
    # zygisknextsu: ZNNext loads ZN modules itself and keeps them on next to a non-Zygisk-Next zygisksu.
    rezygisk|yukizygisk|onyxzygisk|zygisksu|zygisknextsu) ;;
    # ls prints the ones that exist (and fails if any one is missing, so its output decides).
    # zygiskd/zygisk-ptrace are Zygisk Next's and ReZygisk's names, kzd/kzmon are KriZygisk's
    # own since v4.7: both sets are matched, so a second install of either shape is still seen.
    *) [ -n "$(ls "$1"/bin/zygiskd* "$1"/bin/*/zygiskd "$1"/bin/*/kzd "$1"/bin/zygisk-ptrace* "$1"/bin/kzd[0-9]* "$1"/bin/kzmon[0-9]* "$1"/lib*/libzygisk.so "$1"/lib*/*/libzygisk.so 2>/dev/null)" ] || return 1 ;;
  esac
  krz_n=$(sed -n 's/^name=//p' "$1/module.prop" 2>/dev/null | head -n 1 | tr -cd 'A-Za-z0-9 ._()-' | cut -c1-32)
  # MeowZygisk keeps ReZygisk's id (rezygisk); its name or update URL tells it apart.
  grep -qiE '^(name=meow ?zygisk|updatejson=.*/meowzygisk/)' "$1/module.prop" 2>/dev/null && krz_n=MeowZygisk
  echo "${krz_n:-${1##*/}} (${1##*/})"
}
krz_sec "🧭" "Zygisk providers" "Zygisk-провайдеры"
krz_said=0
krz_conflicts=""; krz_off=""; krz_ids=" "; krz_old=0
for krz_d in /data/adb/modules/* /data/adb/modules_update/*; do
  [ -d "$krz_d" ] || continue
  krz_b=${krz_d##*/}
  if [ "$krz_b" != "$MODID" ] && [ "$krz_b" = zygisksu ] && krz_mine "$krz_d"; then krz_old=1; continue; fi
  # A module marked for removal owns nothing: its data goes with the leftovers below.
  case "$krz_d" in /data/adb/modules/*) [ -e "$krz_d/remove" ] && [ ! -d "/data/adb/modules_update/$krz_b" ] && krz_b="" ;; esac
  [ -n "$krz_b" ] && krz_ids="$krz_ids$(printf '%s' "$krz_b" | krz_low) $(sed -n 's/^id=//p' "$krz_d/module.prop" 2>/dev/null | head -n 1 | krz_low | tr -cd 'a-z0-9._-') "
  krz_b=${krz_d##*/}
  [ "$krz_b" = "$MODID" ] && continue
  krz_l=$(krz_provider "$krz_d") || continue
  krz_m="/data/adb/modules/$krz_b"
  if [ -e "$krz_m/remove" ]; then
    krz_note "$krz_l: removal pending, gone after the reboot" "$krz_l: ждёт удаления, исчезнет после перезагрузки"; krz_said=1
  elif [ -e "$krz_m/disable" ]; then
    case "$krz_off" in *"$krz_l"*) ;; *) krz_off="$krz_off
         $krz_l" ;; esac
  else
    case "$krz_d" in /data/adb/modules_update/*) krz_l="$krz_l, $(krz_t "installed, waits for a reboot" "установлен, ждёт перезагрузки")" ;; esac
    case "$krz_conflicts" in *"(${krz_b})"*) ;; *) krz_conflicts="$krz_conflicts
         $krz_l" ;; esac
  fi
done
# Magisk's own Zygisk injects Zygote by itself; its saved setting is what the next boot uses.
if [ "$MAGISK_VER_CODE" ] && magisk --sqlite "SELECT value FROM settings WHERE key='zygisk'" 2>/dev/null | grep -q 'value=1'; then
  krz_conflicts="$krz_conflicts
         $(krz_t "Magisk's built-in Zygisk (Magisk app > Settings > Zygisk)" "встроенный Zygisk Magisk (Magisk > Настройки > Zygisk)")"
fi
# Two root managers can inject Zygote themselves. They step aside only for the module ids on their
# own list, which KriZygisk's is not on, so with the switch on both would run. The switch is a
# file; it means something only while that manager is the one installed.
krz_ksud=""; for krz_k in /data/adb/ksud /data/adb/ksu/bin/ksud; do [ -f "$krz_k" ] && { krz_ksud="$krz_k"; break; }; done
if [ -e /data/adb/ksu/.builtin_zygisk ] && [ -n "$krz_ksud" ] && grep -qa -m 1 'builtin_zygisk' "$krz_ksud" 2>/dev/null; then
  krz_conflicts="$krz_conflicts
         $(krz_t "SukiSU Ultra's built-in Zygisk (switch it off in the SukiSU app)" "встроенный Zygisk SukiSU Ultra (выключи его в приложении SukiSU)")"
fi
if grep -qE '"enabled" *: *true' /data/adb/ap/zygisk.json 2>/dev/null && grep -qa -m 1 'folkzygisk' /data/adb/apd 2>/dev/null; then
  krz_conflicts="$krz_conflicts
         $(krz_t "FolkPatch's built-in Zygisk (switch it off in the FolkPatch app)" "встроенный Zygisk FolkPatch (выключи его в приложении FolkPatch)")"
fi
if [ -n "$krz_conflicts" ]; then
  krz_stop "Another Zygisk would run next to KriZygisk:$krz_conflicts" "Рядом с KriZygisk запустился бы другой Zygisk:$krz_conflicts" \
    "Two Zygisk implementations must not run at the same time." "Два Zygisk не должны работать одновременно." \
    "Remove it in your root manager (a built-in one: switch it" "Удали его в root-менеджере (встроенный — выключи)," \
    "off), reboot, then install KriZygisk again." "перезагрузись и установи KriZygisk снова." \
    "Nothing was changed." "Ничего не изменено."
fi
if [ -n "$krz_off" ]; then
  krz_warn "Installed but disabled Zygisk implementation:$krz_off" "Установлен, но выключен другой Zygisk:$krz_off"
  krz_more "Left as it is. Remove it in your root manager: if it is" "Оставлен как есть. Удали его в root-менеджере: если его"
  krz_more "enabled again, KriZygisk does not start next to it." "снова включить, KriZygisk рядом с ним не запустится."
  krz_said=1
fi
# YukiSU stages its built-in YukiZygisk in its own directory, and with it switched on its ksud
# disables other Zygisk modules, this one included. Its on/off state is not readable here.
krz_yuki=0; [ -n "$krz_ksud" ] && grep -qa -m 1 'yukizygisk' "$krz_ksud" 2>/dev/null && krz_yuki=1
if [ "$krz_yuki" = 1 ] && { [ -d /data/adb/ksu/lib/yukizygisk ] || [ -d /data/adb/ksu/yukizygisk ]; }; then
  krz_warn "YukiSU: switch its built-in YukiZygisk off in the YukiSU" "YukiSU: выключи встроенный YukiZygisk в приложении YukiSU,"
  krz_more "app, or YukiSU disables KriZygisk at the next boot." "иначе YukiSU отключит KriZygisk при следующей загрузке."
  krz_said=1
fi
# Files a removed implementation left behind: a name with "zygisk" that no installed module
# (in any state, by directory or id) owns, in the places providers keep data and boot scripts.
# A provider that an earlier KriZygisk replaced in place never ran its own uninstall.sh, so its
# data stayed; a boot script left in service.d still runs at every boot. They are removed at
# every install without asking (owner 04.12: KriZygisk keeps the device clean), and so are the
# folders earlier versions moved them into (leftovers.d). Only paths under /data/adb and
# /data/system_de are touched; whatever cannot be removed stays listed in leftovers.
krz_left=""
for krz_dir in /data/adb /data/adb/post-fs-data.d /data/adb/service.d /data/adb/post-mount.d /data/adb/boot-completed.d /data/system_de; do
  [ -d "$krz_dir" ] || continue
  # A glob, not $(ls | grep): a name with spaces stays one path (word splitting once turned
  # "modules zygisk old" into /data/adb/modules). krz_left must outlive the loop, so no pipe.
  for krz_e in "$krz_dir"/*; do
    [ -e "$krz_e" ] || continue
    krz_p=${krz_e##*/}
    case "$krz_p" in *[Zz][Yy][Gg][Ii][Ss][Kk]*) ;; *) continue ;; esac
    krz_q=$(printf '%s' "$krz_p" | krz_low)
    # Our own paths, and the pre-v4.5 work directory, whose settings are moved across below
    # before it is removed: this sweep must not take it first.
    case "$krz_dir/$krz_q" in /data/adb/krizygisk|/data/system_de/nyazygisk|"@WORK_DIRECTORY@") continue ;; esac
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
rm -f /data/adb/krizygisk/leftovers
[ -d /data/adb/krizygisk/leftovers.d ] && rm -rf /data/adb/krizygisk/leftovers.d
if [ -n "$krz_left" ]; then
  ui_print "      🧹  $(krz_t "Removed, left by a removed Zygisk implementation:" "Удалены хвосты от удалённого Zygisk:")"; krz_said=1
  printf '%s' "$krz_left" | while IFS= read -r krz_p; do
    case "$krz_p" in /data/adb/?*|/data/system_de/?*) ;; *) continue ;; esac
    if rm -rf "$krz_p" 2>/dev/null && [ ! -e "$krz_p" ]; then
      ui_print "         $krz_p"
    else
      echo "$krz_p" >> /data/adb/krizygisk/leftovers; ui_print "         $(krz_t kept: оставлено:) $krz_p"
    fi
  done
fi
krz_self=0; krz_mine "/data/adb/modules/$MODID" && krz_self=1
[ "$krz_said" = 1 ] || krz_ok "no other Zygisk implementation" "других Zygisk нет"

# check android and architecture
if [ "$API" -lt 25 ]; then
  krz_stop "Unsupported Android: SDK $API" "Android не поддерживается: SDK $API" "The minimum is SDK 25 (Android 7.1)." "Минимум: SDK 25 (Android 7.1)."
fi
if [ "$ARCH" != "arm" ] && [ "$ARCH" != "arm64" ] && [ "$ARCH" != "x64" ] && [ "$ARCH" != "riscv64" ]; then
  krz_stop "Unsupported platform: $ARCH" "Платформа не поддерживается: $ARCH"
fi
krz_sec "📱" "Device" "Устройство"
krz_ok "Android SDK $API · $ARCH" "Android SDK $API · $ARCH"

krz_sec "📦" "Install" "Установка"
unzip -o "$ZIPFILE" 'verify.sh' -d "$TMPDIR" >&2
if [ ! -f "$TMPDIR/verify.sh" ]; then
  krz_stop "Unable to extract verify.sh" "Не удалось распаковать verify.sh" "The ZIP may be corrupted: download it again." "ZIP может быть повреждён: скачай его заново."
fi
. "$TMPDIR/verify.sh"
extract "$ZIPFILE" 'customize.sh'  "$TMPDIR/.vunzip"
extract "$ZIPFILE" 'verify.sh'     "$TMPDIR/.vunzip"
extract "$ZIPFILE" 'sepolicy.rule' "$TMPDIR"

if [ "$KSU" ]; then
  if ! check_sepolicy "$TMPDIR/sepolicy.rule"; then
    krz_stop "ksud rejected KriZygisk's SELinux rules" "ksud отклонил правила SELinux KriZygisk" \
      "Please report this with your ksud version." "Сообщи об этом, указав версию ksud."
  fi
  krz_ok "SELinux rules accepted by ksud" "правила SELinux приняты ksud"
fi

extract "$ZIPFILE" 'module.prop'               "$MODPATH"
extract "$ZIPFILE" 'safe-resetprop.sh'         "$MODPATH"
extract "$ZIPFILE" 'spoof-props.sh'            "$MODPATH"
extract "$ZIPFILE" 'post-fs-data.sh'           "$MODPATH"
extract "$ZIPFILE" 'late-load.sh'              "$MODPATH"
extract "$ZIPFILE" 'post-mount.sh'             "$MODPATH"
extract "$ZIPFILE" 'hotinstall.sh'            "$MODPATH"
extract "$ZIPFILE" 'service.sh'                "$MODPATH"
extract "$ZIPFILE" 'uninstall.sh'              "$MODPATH"
extract "$ZIPFILE" 'emulated-soft-reboot.sh'   "$MODPATH"
extract "$ZIPFILE" 'diagnostics.sh'            "$MODPATH"
extract "$ZIPFILE" 'bootlib.sh'                "$MODPATH"
extract "$ZIPFILE" 'krilikd_stack.sh'          "$MODPATH"
extract "$ZIPFILE" 'boot-completed.sh'         "$MODPATH"
extract "$ZIPFILE" 'action.sh'                 "$MODPATH"
# Debug builds only: the automatic detector log collector (module/src/autodiag.sh).
[ "$DEBUG" = true ] && extract "$ZIPFILE" 'autodiag.sh' "$MODPATH"  # @debug
unzip -o "$ZIPFILE" "webroot/*" -x "*.sha256" -d "$MODPATH" >&2 ||
  krz_stop "The WebUI could not be unpacked: the ZIP is damaged" "WebUI не распаковался: ZIP повреждён" \
    "Download KriZygisk again. Nothing was changed." "Скачай KriZygisk заново. Ничего не изменено."
mv "$TMPDIR/sepolicy.rule" "$MODPATH"
krz_ok "module scripts and WebUI" "скрипты модуля и WebUI"
# FinaSU: an update that runs already gets its buttons back now, a first install at its first boot.
[ -d "/data/adb/modules/$MODID" ] && ( . "$MODPATH/bootlib.sh"; safe_now || finasu_mark on )

WORK_DIR="@WORK_DIRECTORY@"

# v4.5: the work directory no longer carries the upstream project's name. An install over an
# older KriZygisk moves the settings across and removes the old directory, so the string stops
# existing on disk and in the daemon's and monitor's arguments; a detector that matches it no
# longer has anything to match. A left-over new directory from a failed install is replaced.
KRZ_OLD_WORK_DIR="/data/system_de/nyazygisk"
if [ "$KRZ_OLD_WORK_DIR" != "$WORK_DIR" ] && [ -d "$KRZ_OLD_WORK_DIR" ]; then
  if [ -f "$KRZ_OLD_WORK_DIR/config.prop" ] && [ ! -f "$WORK_DIR/config.prop" ]; then
    mkdir -p "$WORK_DIR"
    for krz_f in "$KRZ_OLD_WORK_DIR"/*; do
      [ -e "$krz_f" ] || continue
      cp -a "$krz_f" "$WORK_DIR/" 2>/dev/null
    done
    krz_note "settings moved to the new work directory" "настройки перенесены в новый рабочий каталог"
  fi
  rm -rf "$KRZ_OLD_WORK_DIR"
fi

mkdir -p "$WORK_DIR"
chmod 0550 "$WORK_DIR"
chcon u:object_r:system_file:s0 "$WORK_DIR"
chown system:system "$WORK_DIR"
# Files that earlier versions left writable for everyone (the boot scripts run with umask 0).
for krz_f in "$WORK_DIR"/*; do
  [ -f "$krz_f" ] && [ ! -L "$krz_f" ] && chmod go-w "$krz_f"
done

# First install only (no earlier KriZygisk and no saved settings): every concealment switch is
# written out rather than left implicit, so the WebUI shows the full set and the shipped default
# is pinned even if a daemon's implicit default changes later. These are the maintainer's tuned
# defaults for maximum concealment on a KernelSU + SUSFS stack:
#   custom_linker=1, detach_init_after_boot=1                      - the injector concealment pair.
#   anonymous_memory=0                                             - off since v4.8 (owner, 22.12.2026):
#                                                                    apps that must not see the injection
#                                                                    go on the exclusion list, where no
#                                                                    module loads and there is nothing to
#                                                                    anonymize; where modules do run it
#                                                                    costs each process a private copy of
#                                                                    every module instead of the shared
#                                                                    memfd pages.
#   crash_protection=1                                             - a module that crashes Zygote is
#                                                                    held off until the next reboot.
#   plt_engine=yukiplt                                             - the YukiPLT hook engine (also the
#                                                                    daemon's own default; pinned here).
#   denylist_mode=2                                                - DenyList apps unmount AND keep
#                                                                    modules (what zygisk-detach-style
#                                                                    modules need in a reverted app).
#   exclude_unmount=1                                              - an excluded app's mounts are
#                                                                    reverted (safer concealment default;
#                                                                    inert until apps are excluded).
#   spoof_props=1                                                  - spoof.prop applied once per boot
#                                                                    from the template placed below.
# The DenyList itself (which apps) lives in the root manager, not here, so it is never shipped: each
# user picks their own apps. An update or a reinstall over saved settings keeps config.prop untouched.
if [ ! -f "$WORK_DIR/config.prop" ] && [ ! -f "/data/adb/modules/$MODID/module.prop" ] && [ "$krz_old" = 0 ]; then
  krz_note "first install: default settings" "первая установка: настройки по умолчанию"
  printf 'anonymous_memory=0\ncustom_linker=1\ndetach_init_after_boot=1\ncrash_protection=1\nplt_engine=yukiplt\ndenylist_mode=2\nexclude_unmount=1\nspoof_props=1\n' > "$WORK_DIR/config.prop"
fi

if [ -f "$WORK_DIR/config.prop" ]; then
  chmod 0644 "$WORK_DIR/config.prop"
  chcon u:object_r:system_file:s0 "$WORK_DIR/config.prop"
  chown system:system "$WORK_DIR/config.prop"
fi

# spoof.prop (inherited from NyaZygisk) is the user's list: a template is placed in the work
# directory when there is none, an existing one is kept. It is applied only with spoof_props=1
# in config.prop (spoof-props.sh), which a first install writes and an update leaves as it is;
# the template is not kept in the module.
if [ ! -f "$WORK_DIR/spoof.prop" ]; then
  extract "$ZIPFILE" 'spoof.prop' "$TMPDIR"
  [ -f "$TMPDIR/spoof.prop" ] && mv "$TMPDIR/spoof.prop" "$WORK_DIR/spoof.prop"
elif ! grep -qx 'spoof_props=1' "$WORK_DIR/config.prop" 2>/dev/null; then
  krz_note "spoof.prop is kept; applied only with spoof_props=1" "spoof.prop сохранён; применяется только при spoof_props=1"
fi
if [ -f "$WORK_DIR/spoof.prop" ]; then
  chmod 0600 "$WORK_DIR/spoof.prop"
  chcon u:object_r:system_file:s0 "$WORK_DIR/spoof.prop"
  chown root:root "$WORK_DIR/spoof.prop"
fi

# Only the directories this ABI fills: a 64-bit install used to carry an empty lib/ (one more
# directory entry in the manager's size and in the module tree, nothing in it).
mkdir "$MODPATH/bin"
if [ "$ARCH" = "arm" ]; then mkdir "$MODPATH/lib"; else mkdir "$MODPATH/lib64"; fi

if [ "$ARCH" = "x64" ]; then
  extract "$ZIPFILE" 'bin/x86_64/kzd' "$MODPATH/bin" true
  mv "$MODPATH/bin/kzd" "$MODPATH/bin/kzd64"
  extract "$ZIPFILE" 'lib/x86_64/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/x86_64/libsys_bridge.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/x86_64/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/kzmon64"
elif [ "$ARCH" = "arm" ]; then
  extract "$ZIPFILE" 'bin/armeabi-v7a/kzd' "$MODPATH/bin" true
  mv "$MODPATH/bin/kzd" "$MODPATH/bin/kzd32"
  extract "$ZIPFILE" 'lib/armeabi-v7a/libzygisk.so' "$MODPATH/lib" true
  extract "$ZIPFILE" 'lib/armeabi-v7a/libsys_bridge.so' "$MODPATH/lib" true
  extract "$ZIPFILE" 'lib/armeabi-v7a/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/kzmon32"
elif [ "$ARCH" = "arm64" ]; then
  extract "$ZIPFILE" 'bin/arm64-v8a/kzd' "$MODPATH/bin" true
  mv "$MODPATH/bin/kzd" "$MODPATH/bin/kzd64"
  extract "$ZIPFILE" 'lib/arm64-v8a/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/arm64-v8a/libsys_bridge.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/arm64-v8a/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/kzmon64"
elif [ "$ARCH" = "riscv64" ]; then
  extract "$ZIPFILE" 'bin/riscv64/kzd' "$MODPATH/bin" true
  mv "$MODPATH/bin/kzd" "$MODPATH/bin/kzd64"
  extract "$ZIPFILE" 'lib/riscv64/libzygisk.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/riscv64/libsys_bridge.so' "$MODPATH/lib64" true
  extract "$ZIPFILE" 'lib/riscv64/libzygisk_ptrace.so' "$MODPATH/bin" true
  mv "$MODPATH/bin/libzygisk_ptrace.so" "$MODPATH/bin/kzmon64"
fi

krz_ok "$ARCH binaries: kzd, libzygisk.so, ptrace injector" "бинарники $ARCH: kzd, libzygisk.so, ptrace-инжектор"

# A new install is a new attempt: leave the boot guard's safe mode and forget earlier failed
# boots (the evidence of them stays in /data/adb/krizygisk/diag/prev_boot).
if [ -f /data/adb/krizygisk/safe_mode ]; then
  rm -f /data/adb/krizygisk/safe_mode
  krz_note "safe mode after earlier failed boots cleared" "безопасный режим после неудачных загрузок сброшен"
fi
if [ -f /data/adb/krizygisk/diag/boot.state ]; then
  sed -i 's/^failed=.*/failed=0/' /data/adb/krizygisk/diag/boot.state 2>/dev/null
fi

set_perm_recursive "$MODPATH/bin" 0 0 0755 0755
[ -d "$MODPATH/lib" ] && set_perm_recursive "$MODPATH/lib" 0 0 0755 0644 u:object_r:system_lib_file:s0
[ -d "$MODPATH/lib64" ] && set_perm_recursive "$MODPATH/lib64" 0 0 0755 0644 u:object_r:system_lib_file:s0
set_perm_recursive "$MODPATH/webroot" 0 0 0755 0644
set_perm "$MODPATH/late-load.sh" 0 0 0755
krz_ok "permissions and SELinux contexts" "права и контексты SELinux"

# If Huawei's Maple is enabled, system_server is created with a special way which is out of Zygisk's control
HUAWEI_MAPLE_ENABLED=$(grep_prop ro.maple.enable)
if [ "$HUAWEI_MAPLE_ENABLED" = "1" ]; then
  krz_note "Huawei Maple: ro.maple.enable=0 added" "Huawei Maple: добавлено ro.maple.enable=0"
  echo "ro.maple.enable=0" >>"$MODPATH/system.prop"
fi

# An earlier KriZygisk under its old id (zygisksu) goes at the next boot, and never runs next to
# this one: "remove" has the root manager delete it before module scripts start, and "disable"
# keeps it off if that removal is cancelled. Its uninstall.sh is taken out first, because that
# script wipes the settings and the diagnostics, which now belong to this module. Last step on
# purpose: an install that stopped earlier has changed nothing. An update of the old id that
# still waits for its reboot is retired the same way.
krz_retire() {  # module dir
  [ -d "$1" ] && krz_mine "$1" || return 0
  rm -f "$1/uninstall.sh"
  # Written only where there is no mark yet: one the user set stays the user's.
  [ -e "$1/disable" ] || echo krizygisk > "$1/disable"
  [ -e "$1/uninstall.sh" ] || [ -e "$1/remove" ] || echo krizygisk > "$1/remove"
}
if [ "$krz_old" = 1 ]; then
  krz_retire /data/adb/modules/zygisksu
  krz_retire /data/adb/modules_update/zygisksu
  krz_note "module id is now $MODID; settings are kept" "id модуля теперь $MODID; настройки сохранены"
  krz_more "The old KriZygisk card (zygisksu) goes after the reboot." "Старая карточка KriZygisk (zygisksu) исчезнет после перезагрузки."
fi

krz_done=""
# Only hot-install on a temp-root (KSU_LATE_LOAD=1) fresh install where no previous
# KriZygisk session is running and no system.prop needs a boot stage. Any in-place
# upgrade or persistent-root install requires a reboot so a fresh zygote maps the new
# libzygisk.so cleanly alongside the new monitor and daemon.
if [ "$KSU" ] && [ "$KSU_LATE_LOAD" = "1" ] && [ ! -d "/data/adb/modules/$MODID" ] && [ "$krz_old" = 0 ] && [ ! -f "$MODPATH/system.prop" ]; then
  krz_done="⚡  $(krz_t "Temp root: applied now, no reboot needed" "Временный root: применено сразу, без перезагрузки")"
  export MODULE_HOT_INSTALL_REQUEST=true
  export MODULE_HOT_RUN_SCRIPT=hotinstall.sh
elif [ "$KSU" ] && [ -d "/data/adb/modules/$MODID" ] && [ "$krz_self" = 1 ]; then
  # Update without a full reboot (KernelSU family with ksud hot install): the new files go live
  # now, the running monitor, daemon and the injector inside Zygote stay the old ones - nothing
  # mixes versions. A userspace restart ("soft reboot", ~20 s, no kernel reboot) then starts
  # the new ones: KriZygisk's WebUI offers it, or enable "Soft reboot after module flash" in
  # KernelSU Next's developer settings. A manager without hot install installs as before.
  krz_done="🔄  $(krz_t "Update installed. The new version starts after a quick Android restart: button in the WebUI, no full reboot" "Обновление установлено. Новая версия включится после быстрого перезапуска Android: кнопка в WebUI, полная перезагрузка не нужна")"
  touch "$MODPATH/.hot_upgrade"
  # The running (old) monitor leaves a newer module.prop alone, so the card says it here. The
  # block names Monitor: the new monitor's parser strips it at its first start.
  sed -i "s/^description=.*/description=[🟢 KriZygisk · 🛰️ Monitor ⏳ · $(krz_t 'active (previous build) — restart Android to apply the update' 'активно (прошлая сборка) — перезапусти Android, чтобы применить обновление')]/" "$MODPATH/module.prop"
  export MODULE_HOT_INSTALL_REQUEST=true
  export MODULE_HOT_RUN_SCRIPT=hotinstall.sh
fi

ui_print " "
ui_print "$KRZ_SEP"
ui_print "  ✅  $(krz_t "KriZygisk $VERSION installed" "KriZygisk $VERSION установлен")"
ui_print "  ${krz_done:-🔄  $(krz_t "Reboot to activate" "Перезагрузи телефон, чтобы включить")}"
ui_print "  🌐  $(krz_t "Settings: the KriZygisk WebUI in your root manager" "Настройки: WebUI KriZygisk в root-менеджере")"
ui_print "$KRZ_SEP"
