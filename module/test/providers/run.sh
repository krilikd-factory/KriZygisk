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
  awk '/^# Exactly one Zygisk implementation may run\./{p=1} /^# check android and architecture/{p=0} p' "$SRC"; } \
  | sed -e "s#/data/adb#\$KZ_ADB#g" -e "s#/data/system_de#\$KZ_SDE#g" -e 's#@WORK_DIRECTORY@#$KZ_SDE/kzd#g' > "$T/block.sh"
# The update path (hot install or reboot), run on its own with krz_self given.
{ awk '/^# Installer output in the style of the ASB installer/{p=1} p; /^# End of the installer output helpers\./{p=0}' "$SRC"
  awk '/^krz_done=""$/{p=1} p; p&&/^fi$/{exit}' "$SRC"; } | sed -e "s#/data/adb#\$KZ_ADB#g" > "$T/hot.sh"
grep -q 'MODULE_HOT_INSTALL_REQUEST' "$T/hot.sh" || { echo "FAIL: hot install block not found in customize.sh"; exit 1; }
grep -q 'krz_provider' "$T/block.sh" || { echo "FAIL: block not found in customize.sh"; exit 1; }
mkdir -p "$T/bin"
printf '#!/bin/sh\n[ -f "%s/magisk_zygisk" ] && echo value=1 || echo value=0\n' "$T" > "$T/bin/magisk"; chmod +x "$T/bin/magisk"

fresh() {
  rm -rf "$T/adb" "$T/sde" "$T/magisk_zygisk"
  mkdir -p "$T/adb/modules/zygisksu" "$T/adb/modules_update/zygisksu" "$T/sde/kzd"
  printf 'id=zygisksu\nname=KriZygisk\n' > "$T/adb/modules_update/zygisksu/module.prop"
}
mod() {  # dir id name [files...]
  d="$T/adb/modules/$1"; mkdir -p "$d"; printf 'id=%s\nname=%s\n' "$2" "$3" > "$d/module.prop"; shift 3
  for f in "$@"; do mkdir -p "$(dirname "$d/$f")"; : > "$d/$f"; done
}
inst() {  # runs the block; prints output, then RC=<code>
  out=$(cd "$T" && PATH="$T/bin:$PATH" KZ_ADB="$T/adb" KZ_SDE="$T/sde" MODID=zygisksu MAGISK_VER_CODE="${MVC:-}" $SH -c '
    ui_print() { echo "$1"; }; abort() { echo "$1"; echo ABORTED; exit 1; }
    . ./block.sh; echo DONE' 2>&1) || true
}

fresh; inst
ok "clean device installs" 'grep -q DONE <<<"$out" && ! grep -q "^!" <<<"$out" && [ ! -f "$T/adb/krizygisk/leftovers" ]'

fresh; mod rezygisk rezygisk ReZygisk; inst
ok "enabled ReZygisk stops the install" 'grep -q ABORTED <<<"$out" && grep -q "ReZygisk (rezygisk)" <<<"$out" && grep -q "Nothing was changed" <<<"$out"'
ok "the other module is untouched" '[ ! -e "$T/adb/modules/rezygisk/disable" ] && [ ! -e "$T/adb/modules/rezygisk/remove" ]'

ok "plain ReZygisk is not taken for MeowZygisk" '! grep -q "MeowZygisk" <<<"$out"'
# MeowZygisk keeps the id rezygisk and marks zygisksu (KriZygisk) for removal when it installs:
# named, and said why; nothing of it is touched.
meow() {  # dir name updateJson
  mod "$1" rezygisk "$2"; printf 'updateJson=%s\n' "$3" >> "$T/adb/modules/$1/module.prop"
}
MJ=https://raw.githubusercontent.com/someone/MeowZygisk/refs/heads/main/release.json
fresh; meow rezygisk "Meow Zygisk" "$MJ"; inst
ok "enabled MeowZygisk stops the install, named" 'grep -q ABORTED <<<"$out" && grep -q "MeowZygisk (rezygisk)" <<<"$out" && grep -q "MeowZygisk removes KriZygisk" <<<"$out" && grep -q "marks KriZygisk (zygisksu) for" <<<"$out" && grep -q "Nothing was changed" <<<"$out"'
ok "MeowZygisk is untouched" '[ ! -e "$T/adb/modules/rezygisk/disable" ] && [ ! -e "$T/adb/modules/rezygisk/remove" ] && [ "$(sed -n 2p "$T/adb/modules/rezygisk/module.prop")" = "name=Meow Zygisk" ]'
fresh; meow rz ReZygisk "$MJ"; inst
ok "MeowZygisk known by its update URL" 'grep -q ABORTED <<<"$out" && grep -q "MeowZygisk (rz)" <<<"$out" && grep -q "MeowZygisk removes KriZygisk" <<<"$out"'
fresh; meow rezygisk "MeowZygisk" "$MJ"; : > "$T/adb/modules/rezygisk/disable"; inst
ok "a disabled MeowZygisk warns that it removes KriZygisk" 'grep -q DONE <<<"$out" && grep -q "MeowZygisk (rezygisk)" <<<"$out" && grep -q "MeowZygisk removes KriZygisk at the next reboot" <<<"$out" && [ -e "$T/adb/modules/rezygisk/disable" ] && [ ! -e "$T/adb/modules/rezygisk/remove" ]'
fresh; meow rezygisk "Meow Zygisk" "$MJ"; : > "$T/adb/modules/rezygisk/remove"; inst
ok "a MeowZygisk being removed passes without the warning" 'grep -q DONE <<<"$out" && grep -q "removal pending" <<<"$out" && ! grep -q "removes KriZygisk" <<<"$out"'
fresh; meow rezygisk "Meow Zygisk" "$MJ"; printf '#!/bin/sh\necho ru-RU\n' > "$T/bin/getprop"; chmod +x "$T/bin/getprop"; inst; rm -f "$T/bin/getprop"
ok "MeowZygisk stop in Russian" 'grep -q ABORTED <<<"$out" && grep -q "MeowZygisk удаляет KriZygisk" <<<"$out" && grep -q "Ничего не изменено" <<<"$out"'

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
ok "own and owned paths are kept" '[ -d "$T/adb/zygisk_lsposed_cache" ] && [ -d "$T/adb/modules/lsposed" ] && [ -d "$T/sde/kzd" ] && [ -d "$T/adb/modules_update/zygisksu" ] && [ -f "$T/adb/keep_me" ] && [ -d "$T/adb/service.d" ]'
ok "removed items are not found again" 'inst; ! grep -q "Removed, left by" <<<"$out" && [ ! -f "$T/adb/krizygisk/leftovers" ]'
# An item that cannot be removed stays listed in leftovers for ASB and the diagnostics.
mkdir -p "$T/adb/rezygisk"; printf '#!/bin/sh\ncase "$2" in *rezygisk) exit 1;; esac\nexec busybox rm "$@"\n' > "$T/bin/rm"; chmod +x "$T/bin/rm"; inst
ok "an unremovable item is kept and listed" 'grep -q "kept: $T/adb/rezygisk" <<<"$out" && [ -d "$T/adb/rezygisk" ] && grep -qx "$T/adb/rezygisk" "$T/adb/krizygisk/leftovers"'
busybox rm -f "$T/bin/rm"; rm -rf "$T/adb/rezygisk"; inst
ok "no leftovers: the list is removed" '[ ! -f "$T/adb/krizygisk/leftovers" ]'

# Names with spaces stay one path: "modules zygisk old" never becomes /data/adb/modules.
fresh; mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mkdir -p "$T/adb/modules zygisk old" "$T/adb/zygisk" "$T/adb/old"; : > "$T/adb/old/keep"; inst
ok "a leftover name with spaces is one path; modules, zygisk and old are not touched" 'grep -q DONE <<<"$out" && [ -d "$T/adb/modules/lsposed" ] && [ -d "$T/adb/modules_update/zygisksu" ] && [ -f "$T/adb/old/keep" ] && [ ! -e "$T/adb/modules zygisk old" ] && grep -q "    $T/adb/modules zygisk old$" <<<"$out"'

# An earlier KriZygisk in place (styled name, update URL) is itself, not another module.
selfprop() { mkdir -p "$T/adb/modules/zygisksu"; printf '%s\n' "$@" > "$T/adb/modules/zygisksu/module.prop"; }
fresh; selfprop id=zygisksu 'name=-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸' 'updateJson=https://raw.githubusercontent.com/krilikd-factory/KriZygisk/master/update.json'; inst
ok "KriZygisk over its styled-name self: no replace note, no other Zygisk" 'grep -q DONE <<<"$out" && ! grep -q "replaces the installed" <<<"$out" && grep -q "no other Zygisk implementation" <<<"$out"'
fresh; selfprop id=zygisksu 'name=Zygisk Next' 'updateJson=https://example.org/zygisksu/update.json'; inst
ok "Zygisk Next with the same id is named as replaced" 'grep -q DONE <<<"$out" && grep -q "replaces the installed Zygisk Next (zygisksu)" <<<"$out" && ! grep -q "no other Zygisk" <<<"$out"'
hot() {  # krz_self -> output and the variables the manager reads
  rm -rf "$T/mp"; mkdir -p "$T/mp"; printf 'id=zygisksu\ndescription=\nversionCode=9\n' > "$T/mp/module.prop"
  out=$(cd "$T" && KZ_ADB="$T/adb" KSU=true MODID=zygisksu MODPATH="$T/mp" krz_self="$1" $SH -c '
    ui_print() { echo "$1"; }; . ./hot.sh; echo "req=${MODULE_HOT_INSTALL_REQUEST:-} done=$krz_done"' 2>&1) || true
}
fresh; mkdir -p "$T/adb/modules/zygisksu"; hot 1
ok "hot update over KriZygisk: requested, marked, card says so" 'grep -q "^req=true" <<<"$out" && [ -f "$T/mp/.hot_upgrade" ] && grep -qx "description=\[🔄 KriZygisk · 🛰️ Monitor ⏳ · update installed, restart Android to apply\]" "$T/mp/module.prop" && grep -qx versionCode=9 "$T/mp/module.prop"'
hot 0
ok "over another module with the same id: no hot install, card untouched" 'grep -q "^req= done=$" <<<"$out" && [ ! -e "$T/mp/.hot_upgrade" ] && grep -qx "description=" "$T/mp/module.prop"'

echo "providers: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
