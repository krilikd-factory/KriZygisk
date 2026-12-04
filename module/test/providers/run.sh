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
awk '/^# Exactly one Zygisk implementation may run\./{p=1} /^if \[ -f "\/data\/adb\/modules\/\$MODID\/module.prop" \]; then$/{p=0} p' "$SRC" \
  | sed -e "s#/data/adb#\$KZ_ADB#g" -e "s#/data/system_de#\$KZ_SDE#g" -e 's#@WORK_DIRECTORY@#$KZ_SDE/nyazygisk#g' > "$T/block.sh"
grep -q 'krz_provider' "$T/block.sh" || { echo "FAIL: block not found in customize.sh"; exit 1; }
mkdir -p "$T/bin"
printf '#!/bin/sh\n[ -f "%s/magisk_zygisk" ] && echo value=1 || echo value=0\n' "$T" > "$T/bin/magisk"; chmod +x "$T/bin/magisk"

fresh() {
  rm -rf "$T/adb" "$T/sde" "$T/magisk_zygisk"
  mkdir -p "$T/adb/modules/zygisksu" "$T/adb/modules_update/zygisksu" "$T/sde/nyazygisk"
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

fresh; mod weird some.id "Some Zygisk" bin/zygiskd64; inst
ok "unknown id with a Zygisk daemon is a provider" 'grep -q ABORTED <<<"$out" && grep -q "(weird)" <<<"$out"'

fresh; mod odd2 other "Odd" lib64/libzygisk.so; inst
ok "libzygisk.so marks a provider" 'grep -q ABORTED <<<"$out" && grep -q "(odd2)" <<<"$out"'

fresh; mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mod shamiko zygisk_shamiko Shamiko zygisk/arm64-v8a.so; inst
ok "Zygisk modules are not providers" 'grep -q DONE <<<"$out" && ! grep -q "^!" <<<"$out"'

fresh; mkdir -p "$T/adb/modules_update/yukizygisk"; printf 'id=yukizygisk\nname=YukiZygisk\n' > "$T/adb/modules_update/yukizygisk/module.prop"; inst
ok "a provider waiting for a reboot stops the install" 'grep -q ABORTED <<<"$out" && grep -q "waits for a reboot" <<<"$out"'

fresh; mod onyx onyxzygisk OnyxZygisk; : > "$T/adb/modules/onyx/disable"; inst
ok "a disabled provider only warns" 'grep -q DONE <<<"$out" && grep -q "disabled Zygisk implementation" <<<"$out" && grep -q "OnyxZygisk (onyx)" <<<"$out" && [ -e "$T/adb/modules/onyx/disable" ]'

fresh; mod rz rezygisk ReZygisk; : > "$T/adb/modules/rz/remove"; inst
ok "a provider being removed passes with a note" 'grep -q DONE <<<"$out" && grep -q "removal pending" <<<"$out"'

fresh; : > "$T/magisk_zygisk"; MVC=28000 inst
ok "Magisk's own Zygisk on stops the install" 'grep -q ABORTED <<<"$out" && grep -q "built-in Zygisk" <<<"$out"'
fresh; MVC=28000 inst
ok "Magisk's own Zygisk off passes" 'grep -q DONE <<<"$out"'

fresh; mkdir -p "$T/adb/ksu/lib/yukizygisk"; printf 'xx yukizygisk xx' > "$T/adb/ksud"; inst
ok "YukiSU built-in YukiZygisk warns" 'grep -q DONE <<<"$out" && grep -q "YukiSU: switch its built-in YukiZygisk off" <<<"$out" && ! grep -q "ksu/lib/yukizygisk" <<<"$out"'
fresh; mkdir -p "$T/adb/ksu/lib/yukizygisk"; printf 'KernelSU Next' > "$T/adb/ksud"; inst
ok "a YukiSU payload under another KernelSU is a leftover, moved aside" 'grep -q DONE <<<"$out" && ! grep -q "YukiSU: switch" <<<"$out" && [ ! -e "$T/adb/ksu/lib/yukizygisk" ] && grep -qx "$T/adb/ksu/lib/yukizygisk" "$T"/adb/krizygisk/leftovers.d/*/manifest'

fresh; mkdir -p "$T/adb/rezygisk" "$T/adb/service.d" "$T/sde/NeoZygisk" "$T/adb/krizygisk"; : > "$T/adb/service.d/zygisk_fix.sh"
mod lsposed zygisk_lsposed LSPosed zygisk/arm64-v8a.so; mkdir -p "$T/adb/zygisk_lsposed_cache"; inst
# No question: they are moved aside under their full path with a manifest; nothing is deleted.
Q=$(ls -d "$T"/adb/krizygisk/leftovers.d/* 2>/dev/null | head -n 1)
ok "leftovers are moved aside without asking, reversibly" 'grep -q DONE <<<"$out" && grep -q "Moved aside" <<<"$out" && ! grep -q "Vol" <<<"$out" && [ ! -e "$T/adb/rezygisk" ] && [ -d "$Q$T/adb/rezygisk" ] && [ -f "$Q$T/adb/service.d/zygisk_fix.sh" ] && grep -qx "$T/sde/NeoZygisk" "$Q/manifest" && [ ! -f "$T/adb/krizygisk/leftovers" ]'
ok "own and owned paths are not leftovers" '! grep -q "krizygisk$\|nyazygisk\|zygisk_lsposed\|/zygisksu$" "$Q/manifest" && [ -d "$T/adb/zygisk_lsposed_cache" ] && [ -d "$T/adb/modules/lsposed" ]'
ok "moved items are not found again" 'inst; ! grep -q "Moved aside" <<<"$out" && [ ! -f "$T/adb/krizygisk/leftovers" ]'
# An item that cannot be moved stays listed in leftovers for ASB and the diagnostics.
mkdir -p "$T/adb/rezygisk"; printf '#!/bin/sh\ncase "$2" in *rezygisk) exit 1;; esac\nexec busybox mv "$@"\n' > "$T/bin/mv"; chmod +x "$T/bin/mv"; inst
ok "an unmovable item is kept and listed" 'grep -q "kept: $T/adb/rezygisk" <<<"$out" && [ -d "$T/adb/rezygisk" ] && grep -qx "$T/adb/rezygisk" "$T/adb/krizygisk/leftovers"'
rm -f "$T/bin/mv"; rm -rf "$T/adb/rezygisk"; inst
ok "no leftovers: the list is removed" '[ ! -f "$T/adb/krizygisk/leftovers" ]'

echo "providers: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
