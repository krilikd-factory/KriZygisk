#!/usr/bin/env bash
# Host test for customize.sh's provider check: other Zygisk implementations (enabled, pending
# install, disabled, removal pending), Magisk's built-in Zygisk, YukiSU's built-in YukiZygisk,
# and files a removed implementation left behind. The block is cut out of customize.sh and run
# against a fake /data under busybox ash, with ui_print/abort stubbed.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../src/customize.sh"
SH="${SH:-busybox ash}"
T="$(mktemp -d "${TMPDIR:-/tmp}/kz_prov.XXXXXX")"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if eval "$2"; then pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL: $1"; printf '%s\n' "$out" | sed 's/^/    /'; fi; }

# The block under test, with /data pointed at the fake tree.
{ awk '/^# Installer output in the style of the ASB installer/{p=1} p; /^# End of the installer output helpers\./{p=0}' "$SRC"
  awk '/^# Exactly one Zygisk implementation may run/{p=1} /^# check android and architecture/{p=0} p' "$SRC"
  # The last step of the install: an earlier KriZygisk under its old id.
  awk '/^# An earlier KriZygisk under its old id/{p=1} /^krz_done=""$/{p=0} p' "$SRC"; } \
  | sed -e "s#/data/adb#\$KZ_ADB#g" -e "s#/data/system_de#\$KZ_SDE#g" -e 's#@WORK_DIRECTORY@#$KZ_SDE/kzd#g' > "$T/block.sh"
# The update path (hot install or reboot), run on its own with krz_self given.
{ awk '/^# Installer output in the style of the ASB installer/{p=1} p; /^# End of the installer output helpers\./{p=0}' "$SRC"
  awk '/^krz_done=""$/{p=1} p; p&&/^fi$/{exit}' "$SRC"; } | sed -e "s#/data/adb#\$KZ_ADB#g" > "$T/hot.sh"
grep -q 'MODULE_HOT_INSTALL_REQUEST' "$T/hot.sh" || { echo "FAIL: hot install block not found in customize.sh"; exit 1; }
grep -q 'krz_provider' "$T/block.sh" && grep -q '^krz_retire' "$T/block.sh" || { echo "FAIL: block not found in customize.sh"; exit 1; }
mkdir -p "$T/bin"
printf '#!/bin/sh\n[ -f "%s/magisk_zygisk" ] && echo value=1 || echo value=0\n' "$T" > "$T/bin/magisk"; chmod +x "$T/bin/magisk"

fresh() {
  rm -rf "$T/adb" "$T/sde" "$T/magisk_zygisk"
  mkdir -p "$T/adb/modules/krizygisk" "$T/adb/modules_update/krizygisk" "$T/sde/kzd"
  printf 'id=krizygisk\nname=KriZygisk\n' > "$T/adb/modules_update/krizygisk/module.prop"
}
mod() {  # dir id name [files...]
  d="$T/adb/modules/$1"; mkdir -p "$d"; printf 'id=%s\nname=%s\n' "$2" "$3" > "$d/module.prop"; shift 3
  for f in "$@"; do mkdir -p "$(dirname "$d/$f")"; : > "$d/$f"; done
}
inst() {  # runs the block; prints output, then RC=<code>
  out=$(cd "$T" && PATH="$T/bin:$PATH" KZ_ADB="$T/adb" KZ_SDE="$T/sde" MODID=krizygisk MAGISK_VER_CODE="${MVC:-}" $SH -c '
    ui_print() { echo "$1"; }; abort() { echo "$1"; echo ABORTED; exit 1; }
    . ./block.sh; echo "DONE self=$krz_self old=$krz_old"' 2>&1) || true
}

fresh; inst
ok "clean device installs" 'grep -q DONE <<<"$out" && ! grep -q "^!" <<<"$out" && [ ! -f "$T/adb/krizygisk/leftovers" ]'

fresh; mod rezygisk rezygisk ReZygisk; inst
ok "enabled ReZygisk stops the install" 'grep -q ABORTED <<<"$out" && grep -q "ReZygisk (rezygisk)" <<<"$out" && grep -q "Nothing was changed" <<<"$out"'
ok "the other module is untouched" '[ ! -e "$T/adb/modules/rezygisk/disable" ] && [ ! -e "$T/adb/modules/rezygisk/remove" ]'

ok "plain ReZygisk is not taken for MeowZygisk" '! grep -q "MeowZygisk" <<<"$out"'
# MeowZygisk keeps the id rezygisk; its name or update URL names it. It marks the module zygisksu
# for removal when it installs, which KriZygisk no longer is.
meow() {  # dir name updateJson
  mod "$1" rezygisk "$2"; printf 'updateJson=%s\n' "$3" >> "$T/adb/modules/$1/module.prop"
}
MJ=https://raw.githubusercontent.com/someone/MeowZygisk/refs/heads/main/release.json
fresh; meow rezygisk "Meow Zygisk" "$MJ"; inst
ok "enabled MeowZygisk stops the install, named" 'grep -q ABORTED <<<"$out" && grep -q "MeowZygisk (rezygisk)" <<<"$out" && ! grep -q "removes KriZygisk" <<<"$out" && grep -q "Nothing was changed" <<<"$out"'
ok "MeowZygisk is untouched" '[ ! -e "$T/adb/modules/rezygisk/disable" ] && [ ! -e "$T/adb/modules/rezygisk/remove" ] && [ "$(sed -n 2p "$T/adb/modules/rezygisk/module.prop")" = "name=Meow Zygisk" ]'
fresh; meow rz ReZygisk "$MJ"; inst
ok "MeowZygisk known by its update URL" 'grep -q ABORTED <<<"$out" && grep -q "MeowZygisk (rz)" <<<"$out"'
fresh; meow rezygisk "MeowZygisk" "$MJ"; : > "$T/adb/modules/rezygisk/disable"; inst
ok "a disabled MeowZygisk only warns" 'grep -q DONE <<<"$out" && grep -q "MeowZygisk (rezygisk)" <<<"$out" && grep -q "disabled Zygisk implementation" <<<"$out" && [ ! -e "$T/adb/modules/rezygisk/remove" ]'
fresh; meow rezygisk "Meow Zygisk" "$MJ"; printf '#!/bin/sh\necho ru-RU\n' > "$T/bin/getprop"; chmod +x "$T/bin/getprop"; inst; rm -f "$T/bin/getprop"
ok "a provider stop in Russian" 'grep -q ABORTED <<<"$out" && grep -q "запустился бы другой Zygisk" <<<"$out" && grep -q "Ничего не изменено" <<<"$out"'

fresh; mod weird some.id "Some Zygisk" bin/zygiskd64; inst
ok "unknown id with a Zygisk daemon is a provider" 'grep -q ABORTED <<<"$out" && grep -q "(weird)" <<<"$out"'

fresh; mod weird2 some.id "Some Zygisk" bin/kzd64; inst
ok "unknown id with a KriZygisk daemon is a provider" 'grep -q ABORTED <<<"$out" && grep -q "(weird2)" <<<"$out"'

fresh; mod weird3 some.id "Some Zygisk" bin/kzmon64; inst
ok "unknown id with a KriZygisk monitor is a provider" 'grep -q ABORTED <<<"$out" && grep -q "(weird3)" <<<"$out"'

fresh; mod odd2 other "Odd" lib64/libzygisk.so; inst
ok "libzygisk.so marks a provider" 'grep -q ABORTED <<<"$out" && grep -q "(odd2)" <<<"$out"'

fresh; mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mod shamiko zygisk_shamiko Shamiko zygisk/arm64-v8a.so; inst
ok "Zygisk modules are not providers" 'grep -q DONE <<<"$out" && ! grep -q "^!" <<<"$out"'

fresh; mkdir -p "$T/adb/modules_update/yukizygisk"; printf 'id=yukizygisk\nname=YukiZygisk\n' > "$T/adb/modules_update/yukizygisk/module.prop"; inst
ok "a provider waiting for a reboot stops the install" 'grep -q ABORTED <<<"$out" && grep -q "waits for a reboot" <<<"$out"'

fresh; mod znn zygisknextsu ZNNext; inst
ok "enabled ZNNext stops the install" 'grep -q ABORTED <<<"$out" && grep -q "ZNNext (znn)" <<<"$out" && [ ! -e "$T/adb/modules/znn/disable" ]'

fresh; mod onyx onyxzygisk OnyxZygisk; : > "$T/adb/modules/onyx/disable"; inst
ok "a disabled provider only warns" 'grep -q DONE <<<"$out" && grep -q "disabled Zygisk implementation" <<<"$out" && grep -q "OnyxZygisk (onyx)" <<<"$out" && [ -e "$T/adb/modules/onyx/disable" ]'

fresh; mod rz rezygisk ReZygisk; : > "$T/adb/modules/rz/remove"; mkdir -p "$T/adb/rezygisk"; inst
ok "a provider being removed passes with a note" 'grep -q DONE <<<"$out" && grep -q "removal pending" <<<"$out"'
ok "the data of a provider being removed is cleaned" '[ ! -e "$T/adb/rezygisk" ] && [ -d "$T/adb/modules/rz" ]'
fresh; mkdir -p "$T/adb/rezygisk/bin"; : > "$T/adb/rezygisk/bin/zygiskd"; inst
ok "/data/adb/rezygisk without its module is cleaned" '[ ! -e "$T/adb/rezygisk" ] && grep -q "    $T/adb/rezygisk" <<<"$out"'
fresh; mod rz rezygisk ReZygisk; : > "$T/adb/modules/rz/disable"; mkdir -p "$T/adb/rezygisk"; inst
ok "the data of an installed (disabled) ReZygisk is kept" '[ -d "$T/adb/rezygisk" ]'

fresh; : > "$T/magisk_zygisk"; MVC=28000 inst
ok "Magisk's own Zygisk on stops the install" 'grep -q ABORTED <<<"$out" && grep -q "built-in Zygisk" <<<"$out"'
fresh; MVC=28000 inst
ok "Magisk's own Zygisk off passes" 'grep -q DONE <<<"$out"'

fresh; mkdir -p "$T/adb/ksu/lib/yukizygisk"; printf 'xx yukizygisk xx' > "$T/adb/ksud"; inst
ok "YukiSU built-in YukiZygisk warns" 'grep -q DONE <<<"$out" && grep -q "YukiSU: switch its built-in YukiZygisk off" <<<"$out" && ! grep -q "ksu/lib/yukizygisk" <<<"$out"'
fresh; mkdir -p "$T/adb/ksu/lib/yukizygisk"; printf 'KernelSU Next' > "$T/adb/ksud"; inst
ok "a YukiSU payload under another KernelSU is a leftover, removed" 'grep -q DONE <<<"$out" && ! grep -q "YukiSU: switch" <<<"$out" && [ ! -e "$T/adb/ksu/lib/yukizygisk" ] && grep -q "    $T/adb/ksu/lib/yukizygisk" <<<"$out" && [ -f "$T/adb/ksud" ]'

fresh; mkdir -p "$T/adb/rezygisk" "$T/adb/service.d" "$T/sde/NeoZygisk" "$T/adb/krizygisk"; : > "$T/adb/service.d/zygisk_fix.sh"
mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mkdir -p "$T/adb/zygisk_lsposed_cache" "$T/adb/krizygisk/leftovers.d/20261204-120000/x"; : > "$T/adb/keep_me"; inst
# No question: they are removed; owned paths, the module's own data and other files stay.
ok "leftovers are removed without asking" 'grep -q DONE <<<"$out" && grep -q "Removed, left by" <<<"$out" && ! grep -q "Vol" <<<"$out" && [ ! -e "$T/adb/rezygisk" ] && [ ! -e "$T/adb/service.d/zygisk_fix.sh" ] && [ ! -e "$T/sde/NeoZygisk" ] && [ ! -f "$T/adb/krizygisk/leftovers" ]'
ok "earlier moved-aside folders are removed too" '[ ! -e "$T/adb/krizygisk/leftovers.d" ] && [ -d "$T/adb/krizygisk" ]'
ok "own and owned paths are kept" '[ -d "$T/adb/zygisk_lsposed_cache" ] && [ -d "$T/adb/modules/lsposed" ] && [ -d "$T/sde/kzd" ] && [ -d "$T/adb/modules_update/krizygisk" ] && [ -f "$T/adb/keep_me" ] && [ -d "$T/adb/service.d" ]'
ok "removed items are not found again" 'inst; ! grep -q "Removed, left by" <<<"$out" && [ ! -f "$T/adb/krizygisk/leftovers" ]'
# An item that cannot be removed stays listed in leftovers for ASB and the diagnostics.
mkdir -p "$T/adb/rezygisk"; printf '#!/bin/sh\ncase "$2" in *rezygisk) exit 1;; esac\nexec busybox rm "$@"\n' > "$T/bin/rm"; chmod +x "$T/bin/rm"; inst
ok "an unremovable item is kept and listed" 'grep -q "kept: $T/adb/rezygisk" <<<"$out" && [ -d "$T/adb/rezygisk" ] && grep -qx "$T/adb/rezygisk" "$T/adb/krizygisk/leftovers"'
busybox rm -f "$T/bin/rm"; rm -rf "$T/adb/rezygisk"; inst
ok "no leftovers: the list is removed" '[ ! -f "$T/adb/krizygisk/leftovers" ]'

# Names with spaces stay one path: "modules zygisk old" never becomes /data/adb/modules.
fresh; mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mkdir -p "$T/adb/modules zygisk old" "$T/adb/zygisk" "$T/adb/old"; : > "$T/adb/old/keep"; inst
ok "a leftover name with spaces is one path; modules, zygisk and old are not touched" 'grep -q DONE <<<"$out" && [ -d "$T/adb/modules/lsposed" ] && [ -d "$T/adb/modules_update/krizygisk" ] && [ -f "$T/adb/old/keep" ] && [ ! -e "$T/adb/modules zygisk old" ] && grep -q "    $T/adb/modules zygisk old$" <<<"$out"'

# An earlier KriZygisk in place (styled name, update URL) is itself, not another module.
KJ=https://raw.githubusercontent.com/krilikd-factory/KriZygisk/master/update.json
prop() { mkdir -p "$1"; shift; printf '%s\n' "$@" > "$d/module.prop"; }
selfprop() { d="$T/adb/modules/$1"; shift; prop "$d" "$@"; }
fresh; selfprop krizygisk id=krizygisk 'name=-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸' "updateJson=$KJ"; inst
ok "KriZygisk over itself: no other Zygisk, nothing retired" 'grep -q "DONE self=1 old=0" <<<"$out" && grep -q "no other Zygisk implementation" <<<"$out" && ! grep -q "module id is now" <<<"$out"'
rm -rf "$T/adb/modules/krizygisk"

# Another project under zygisksu is another Zygisk like any other: KriZygisk no longer takes its
# place, and never touches it.
for n in "Zygisk Next" NeoZygisk; do
  fresh; mod zygisksu zygisksu "$n" uninstall.sh; inst
  ok "enabled $n stops the install" 'grep -q ABORTED <<<"$out" && grep -q "$n (zygisksu)" <<<"$out" && [ ! -e "$T/adb/modules/zygisksu/disable" ] && [ ! -e "$T/adb/modules/zygisksu/remove" ] && [ -e "$T/adb/modules/zygisksu/uninstall.sh" ]'
done
fresh; mod zygisksu zygisksu "Zygisk Next" uninstall.sh; : > "$T/adb/modules/zygisksu/disable"; mkdir -p "$T/adb/zygisksu"; inst
ok "a disabled Zygisk Next only warns, its data stays" 'grep -q "DONE self=0 old=0" <<<"$out" && grep -q "Zygisk Next (zygisksu)" <<<"$out" && [ -d "$T/adb/zygisksu" ] && [ -e "$T/adb/modules/zygisksu/uninstall.sh" ] && [ ! -e "$T/adb/modules/zygisksu/remove" ]'

# An earlier KriZygisk under its old id (zygisksu): the same module, retired as the last step.
# The settings and the diagnostics outlive it, so its uninstall.sh must not run any more.
oldkz() {  # modules|modules_update, then module.prop lines
  d="$T/adb/$1/zygisksu"; shift; prop "$d" "$@"; mkdir -p "$d/bin" "$d/lib64"
  : > "$d/bin/kzd64"; : > "$d/bin/kzmon64"; : > "$d/lib64/libzygisk.so"
  sed -e "s#/data/adb#$T/adb#g" -e "s#/data/system_de#$T/sde#g" -e "s#@WORK_DIRECTORY@#$T/sde/kzd#g" "$HERE/../../src/uninstall.sh" > "$d/uninstall.sh"
  printf 'denylist_mode=1\n' > "$T/sde/kzd/config.prop"; mkdir -p "$T/adb/krizygisk/diag"; : > "$T/adb/krizygisk/diag/boot.state"
}
# What a root manager does at the next boot: pending installs move into modules, then modules
# marked for removal run their uninstall.sh and go (KernelSU, APatch and Magisk alike).
reboot() {
  for d in "$T"/adb/modules_update/*; do
    [ -d "$d" ] || continue
    rm -rf "$T/adb/modules/${d##*/}"; mv "$d" "$T/adb/modules/"
  done
  for d in "$T"/adb/modules/*; do
    [ -e "$d/remove" ] || continue
    [ -f "$d/uninstall.sh" ] && $SH "$d/uninstall.sh"
    rm -rf "$d"
  done
}
kept='[ "$(cat "$T/sde/kzd/config.prop")" = denylist_mode=1 ] && [ -f "$T/adb/krizygisk/diag/boot.state" ]'
fresh; oldkz modules id=zygisksu name=KriZygisk; : > "$T/adb/modules/zygisksu/remove"; reboot
ok "control: the old uninstall.sh would have wiped the settings" '[ ! -e "$T/sde/kzd" ] && [ ! -e "$T/adb/krizygisk" ]'
for n in 'name=KriZygisk' 'name=-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸' "updateJson=$KJ"; do
  fresh; oldkz modules id=zygisksu "$n"; inst
  ok "an earlier KriZygisk ($n) is no conflict" 'grep -q "DONE self=0 old=1" <<<"$out" && grep -q "no other Zygisk implementation" <<<"$out"'
  ok "... it is marked for removal and switched off" '[ -e "$T/adb/modules/zygisksu/remove" ] && [ -e "$T/adb/modules/zygisksu/disable" ] && [ ! -e "$T/adb/modules/zygisksu/uninstall.sh" ]'
  ok "... and the installer says so" 'grep -q "module id is now krizygisk; settings are kept" <<<"$out" && grep -q "old KriZygisk card (zygisksu) goes" <<<"$out"'
  reboot
  ok "... after the reboot only krizygisk is left, with the settings" "[ ! -e '$T/adb/modules/zygisksu' ] && [ -d '$T/adb/modules/krizygisk' ] && $kept"
done
# An update of the old version still waiting for its reboot would come back over the mark.
fresh; oldkz modules id=zygisksu name=KriZygisk; oldkz modules_update id=zygisksu name=KriZygisk; inst; reboot
ok "a waiting update of the old id goes too" "[ ! -e '$T/adb/modules/zygisksu' ] && [ -d '$T/adb/modules/krizygisk' ] && $kept"
fresh; oldkz modules_update id=zygisksu name=KriZygisk; inst; reboot
ok "the old id installed but never booted goes too" "grep -q 'old=1' <<<\"\$out\" && [ ! -e '$T/adb/modules/zygisksu' ] && $kept"
# A stop for another provider comes before anything is touched.
fresh; oldkz modules id=zygisksu name=KriZygisk; mod rezygisk rezygisk ReZygisk; inst
ok "a stop leaves the earlier KriZygisk as it was" 'grep -q ABORTED <<<"$out" && [ ! -e "$T/adb/modules/zygisksu/remove" ] && [ ! -e "$T/adb/modules/zygisksu/disable" ] && [ -e "$T/adb/modules/zygisksu/uninstall.sh" ]'
# Flashed again before the reboot, and that install stops: the root manager has dropped the first
# one, so the earlier version runs again. Marks the user set stay.
fresh; oldkz modules id=zygisksu name=KriZygisk; inst; mod rezygisk rezygisk ReZygisk; inst
ok "a second install that stops gives the earlier KriZygisk back" 'grep -q ABORTED <<<"$out" && [ -d "$T/adb/modules/zygisksu" ] && [ ! -e "$T/adb/modules/zygisksu/remove" ] && [ ! -e "$T/adb/modules/zygisksu/disable" ]'
rm -rf "$T/adb/modules/rezygisk"; inst; reboot
ok "... and a third one that works retires it" "grep -q 'old=1' <<<\"\$out\" && [ ! -e '$T/adb/modules/zygisksu' ] && $kept"
fresh; oldkz modules id=zygisksu name=KriZygisk; : > "$T/adb/modules/zygisksu/disable"; inst; mod rezygisk rezygisk ReZygisk; inst
ok "... but an earlier one the user had switched off stays off" 'grep -q ABORTED <<<"$out" && [ -e "$T/adb/modules/zygisksu/disable" ] && [ ! -e "$T/adb/modules/zygisksu/remove" ]'
fresh; oldkz modules id=zygisksu name=KriZygisk; inst; : > "$T/adb/modules/krizygisk/post-fs-data.sh"; mod rezygisk rezygisk ReZygisk; inst
ok "... and nothing is given back next to a KriZygisk that is in place" 'grep -q ABORTED <<<"$out" && [ -e "$T/adb/modules/zygisksu/remove" ]'
# uninstall.sh of this module: the shared settings go only when no earlier KriZygisk stays.
uninst() { sed -e "s#/data/adb#$T/adb#g" -e "s#/data/system_de#$T/sde#g" -e "s#@WORK_DIRECTORY@#$T/sde/kzd#g" "$HERE/../../src/uninstall.sh" > "$T/uninstall.sh"; $SH "$T/uninstall.sh"; }
gone='[ ! -e "$T/sde/kzd" ] && [ ! -e "$T/adb/krizygisk" ]'
fresh; oldkz modules id=zygisksu "updateJson=$KJ"; uninst
ok "going back to an earlier KriZygisk keeps its settings" "$kept"
fresh; oldkz modules_update id=zygisksu name=KriZygisk; uninst
ok "... also when that one still waits for its reboot" "$kept"
fresh; oldkz modules id=zygisksu name=KriZygisk; : > "$T/adb/modules/zygisksu/remove"; uninst
ok "both removed: the settings go" "$gone"
fresh; oldkz modules id=zygisksu "name=Zygisk Next"; uninst
ok "another project under that id does not keep them" "$gone"
# The directory FinaSU knows KriZygisk by goes with it; a real NekoZygisk stays.
N="$T/adb/modules/nekozygisk"
fresh; mkdir -p "$N"; ln -s ../krizygisk/disable ../krizygisk/remove "$N/"; inst
ok "the FinaSU mark does not stop an update" 'grep -q DONE <<<"$out"'
uninst; ok "the FinaSU mark goes with the module" '[ ! -e "$N" ]'
fresh; mod nekozygisk nekozygisk NekoZygisk; uninst
ok "a real NekoZygisk stays" '[ -e "$N/module.prop" ]'
# uninstall.sh that cannot be taken out: switched off, never removed (that would run it).
fresh; oldkz modules id=zygisksu name=KriZygisk; printf '#!/bin/sh\ncase "$2" in */uninstall.sh) exit 1;; esac\nexec busybox rm "$@"\n' > "$T/bin/rm"; chmod +x "$T/bin/rm"; inst
ok "with an unremovable uninstall.sh the old one is only switched off" '[ -e "$T/adb/modules/zygisksu/disable" ] && [ ! -e "$T/adb/modules/zygisksu/remove" ]'
busybox rm -f "$T/bin/rm"

# The built-in Zygisk of SukiSU Ultra and of FolkPatch step aside for a fixed list of ids only.
fresh; mkdir -p "$T/adb/ksu"; : > "$T/adb/ksu/.builtin_zygisk"; printf 'xx/data/adb/ksu/.builtin_zygiskxx' > "$T/adb/ksud"; inst
ok "SukiSU Ultra's built-in Zygisk on stops the install" 'grep -q ABORTED <<<"$out" && grep -q "SukiSU Ultra.s built-in Zygisk" <<<"$out"'
printf 'KernelSU Next' > "$T/adb/ksud"; inst
ok "... its switch left under another KernelSU does not" 'grep -q DONE <<<"$out"'
fresh; mkdir -p "$T/adb/ap"; printf '{"enabled":true}\n' > "$T/adb/ap/zygisk.json"; printf 'xx folkzygisk xx' > "$T/adb/apd"; inst
ok "FolkPatch's built-in Zygisk on stops the install" 'grep -q ABORTED <<<"$out" && grep -q "FolkPatch.s built-in Zygisk" <<<"$out"'
printf '{"enabled":false}\n' > "$T/adb/ap/zygisk.json"; inst
ok "... switched off does not" 'grep -q DONE <<<"$out"'

hot() {  # krz_self -> output and the variables the manager reads
  rm -rf "$T/mp"; mkdir -p "$T/mp"; printf 'id=krizygisk\ndescription=\nversionCode=9\n' > "$T/mp/module.prop"
  out=$(cd "$T" && KZ_ADB="$T/adb" KSU=true MODID=krizygisk MODPATH="$T/mp" krz_self="$1" krz_old="${2:-0}" KSU_LATE_LOAD="${LL:-}" $SH -c '
    ui_print() { echo "$1"; }; . ./hot.sh; echo "req=${MODULE_HOT_INSTALL_REQUEST:-} done=$krz_done"' 2>&1) || true
}
fresh; hot 1
ok "hot update over KriZygisk: requested, marked, card says so" 'grep -q "^req=true" <<<"$out" && [ -f "$T/mp/.hot_upgrade" ] && grep -qx "description=\[🟢 KriZygisk · 🛰️ Monitor ⏳ · active (previous build) — restart Android to apply the update\]" "$T/mp/module.prop" && grep -qx versionCode=9 "$T/mp/module.prop"'
hot 0
ok "over another module with the same id: no hot install, card untouched" 'grep -q "^req= done=$" <<<"$out" && [ ! -e "$T/mp/.hot_upgrade" ] && grep -qx "description=" "$T/mp/module.prop"'

rm -rf "$T/adb/modules/krizygisk"; LL=1 hot 0 0
ok "temp root, first install: applied now" 'grep -q "^req=true" <<<"$out" && [ ! -e "$T/mp/.hot_upgrade" ]'
LL=1 hot 0 1
ok "temp root over the old id: waits for the reboot, the old one still runs" 'grep -q "^req= done=$" <<<"$out"'

echo "providers: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
