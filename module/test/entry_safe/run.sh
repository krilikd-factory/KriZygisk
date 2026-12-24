#!/usr/bin/env bash
# Host test: every late/hot entry point honours Safe mode (the boot guard), and still reaches
# the stage on a normal boot.
# Stubs kzmon64; diagnostics.sh is the real one with KZ_* overrides (as in
# module/test/diagnostics/run.sh). Usage: run.sh [module/src dir]
set -uo pipefail
SRC="${1:-$(cd "$(dirname "$0")/../../src" && pwd)}"
SH="${SH:-busybox ash}"
T="$(mktemp -d "${TMPDIR:-/tmp}/kz_safe.XXXXXX")"; trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if eval "$2"; then pass=$((pass+1)); echo "ok:   $1"; else fail=$((fail+1)); echo "FAIL: $1"; fi; }
M="$T/mod"; mkdir -p "$M/bin" "$T/work" "$T/kz/diag"
for f in late-load.sh hotinstall.sh post-mount.sh service.sh emulated-soft-reboot.sh post-fs-data.sh diagnostics.sh bootlib.sh; do cp "$SRC/$f" "$M/"; done
printf '#!/bin/sh\necho "$*" >> "%s/calls"\n' "$T" > "$M/bin/kzmon64"; chmod +x "$M/bin/kzmon64"
echo "boot-A" > "$T/boot_id"
export KZ_WORK_DIR="$T/work" KZ_DIAG_ROOT="$T/kz" KZ_BOOT_ID_FILE="$T/boot_id" KZ_MODULE_PROP="$M/module.prop"
export KSU=1   # keep service.sh from forking its Magisk-only resetprop waiter
# Safe mode for this boot, written by the function diagnostics.sh guard writes it with.
$SH -c '. "$0"; write_state boot-A 0 2 0' "$M/bootlib.sh"
ok "the state says who switched this boot off" 'grep -qx "active=0" "$T/kz/diag/boot.state" && grep -qx "owner=krizygisk" "$T/kz/diag/boot.state"'
ok "precondition: safe-now is true" '$SH "$M/diagnostics.sh" safe-now'
for s in late-load.sh post-mount.sh service.sh emulated-soft-reboot.sh hotinstall.sh; do
  rm -f "$T/calls"; $SH "$M/$s" >/dev/null 2>&1
  ok "$s does not start KriZygisk in Safe mode" '[ ! -s "$T/calls" ]'
done
# The verdict of a KriZygisk up to v4.8 (its own id, no owner line) is not this module's.
printf 'boot_id=boot-A\ncompleted=0\nfailed=0\nactive=0\n' > "$T/kz/diag/boot.state"
rm -f "$T/calls"; $SH "$M/service.sh" >/dev/null 2>&1
ok "service.sh runs its stage after an old version's verdict" 'grep -q "^stage service" "$T/calls"'
# Normal boot: every entry point does reach the binary.
printf 'boot_id=boot-A\ncompleted=0\nfailed=0\nactive=1\n' > "$T/kz/diag/boot.state"
for s in late-load.sh hotinstall.sh; do
  rm -f "$T/calls"; $SH "$M/$s" >/dev/null 2>&1
  ok "$s runs the stage on a normal boot" 'grep -q "^stage " "$T/calls"'
done
# An in-place update: only the pending mark, no stage and no output (the installer said it all).
: > "$M/.hot_upgrade"; rm -f "$T/calls"; o=$($SH "$M/hotinstall.sh" 2>&1)
ok "hotinstall.sh after an update: .apply_pending, silent, no stage" '[ -z "$o" ] && [ -f "$M/.apply_pending" ] && [ ! -e "$M/.hot_upgrade" ] && [ ! -e "$T/calls" ]'
rm -f "$M/.apply_pending"
# Each stage goes to kzmon64, else kzmon32 (a 32-bit only install), else nowhere.
for e in late-load.sh:late-load hotinstall.sh:hotinstall post-mount.sh:post-mount service.sh:service emulated-soft-reboot.sh:soft-reboot post-fs-data.sh:post-fs-data; do
  rm -f "$T/calls"; $SH "$M/${e%%:*}" a1 >/dev/null 2>&1
  ok "${e%%:*} runs stage ${e#*:} with its arguments" '[ "$(cat "$T/calls")" = "stage ${e#*:} a1" ]'
done
mv "$M/bin/kzmon64" "$M/bin/kzmon32"
rm -f "$T/calls"; $SH "$M/late-load.sh" >/dev/null 2>&1
ok "kzmon32 when there is no 64-bit one" '[ "$(cat "$T/calls")" = "stage late-load" ]'
rm -f "$M/bin/kzmon32" "$T/calls"; $SH "$M/post-mount.sh"; rc=$?
ok "no monitor binary: nothing runs, exit 0" '[ "$rc" = 0 ] && [ ! -e "$T/calls" ]'
echo "entry_safe: $pass passed, $fail failed"; [ "$fail" -eq 0 ]
