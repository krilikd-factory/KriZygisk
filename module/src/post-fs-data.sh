#!/system/bin/sh
MODDIR=${0%/*}
# A boot or a userspace restart starts the installed version: nothing is pending any more.
rm -f "$MODDIR/.apply_pending" "$MODDIR/.hot_upgrade" 2>/dev/null
# One process: keep evidence of a previous boot that ended badly (bounded, local), then the
# boot guard: after boots in a row that did not complete, this one runs without Zygisk.
# In a boot that runs Zygisk it also loads the exec gate kernel module, only if the user put
# one in place (diagnostics.sh lkm, KRILIKD-kernel docs/EXEC_GATE_LKM.md).
# Debug builds: the B boot of autodiag's A/B comparison runs without Zygisk (autodiag.sh boot).
[ -f "$MODDIR/autodiag.sh" ] && sh "$MODDIR/autodiag.sh" boot >/dev/null 2>&1 && exit 0  # @debug
sh "$MODDIR/diagnostics.sh" boot >/dev/null 2>&1 && exit 0
for b in 64 32; do [ -x "$MODDIR/bin/kzmon$b" ] && exec "$MODDIR/bin/kzmon$b" stage post-fs-data "$@"; done
exit 0
