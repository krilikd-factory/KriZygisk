#!/system/bin/sh
MODDIR=${0%/*}
# The boot-state helpers, in this shell (no shell that parses all of diagnostics.sh).
command . "$MODDIR/bootlib.sh" >/dev/null 2>&1
# KernelSU and APatch run boot-completed.sh; Magisk has no such stage, so wait for the
# property change there (resetprop -w blocks on the property, no polling).
if [ -z "$KSU" ] && [ -z "$APATCH" ] && command -v resetprop >/dev/null 2>&1; then
  (resetprop -w sys.boot_completed 0 && boot_completed && sh "$MODDIR/safe-resetprop.sh" boot && sh "$MODDIR/spoof-props.sh" boot) >/dev/null 2>&1 &
fi
# Debug builds only (a release ZIP has no autodiag.sh): the automatic detector log collector,
# also in a boot without Zygisk (the B run of its A/B comparison).
[ -f "$MODDIR/autodiag.sh" ] && { sh "$MODDIR/autodiag.sh" daemon </dev/null >/dev/null 2>&1 & }  # @debug
# Safe mode (boot guard): this boot runs without Zygisk.
{ tl service_start; safe_now; } >/dev/null 2>&1 && exit 0
for b in 64 32; do [ -x "$MODDIR/bin/kzmon$b" ] && exec "$MODDIR/bin/kzmon$b" stage service "$@"; done
exit 0
