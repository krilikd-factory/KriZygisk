#!/system/bin/sh
MODDIR=${0%/*}
# A boot or a userspace restart starts the installed version: nothing is pending any more.
rm -f "$MODDIR/.apply_pending" "$MODDIR/.hot_upgrade" 2>/dev/null
# Keep evidence of a previous boot that ended badly (bounded, local, see diagnostics.sh).
sh "$MODDIR/diagnostics.sh" capture >/dev/null 2>&1
# Boot guard: after boots in a row that did not complete, this one runs without Zygisk.
# In a boot that runs Zygisk it also loads the exec gate kernel module, only if the user put
# one in place (diagnostics.sh lkm, KRILIKD-kernel docs/EXEC_GATE_LKM.md).
sh "$MODDIR/diagnostics.sh" guard >/dev/null 2>&1 && exit 0
for b in 64 32; do [ -x "$MODDIR/bin/zygisk-ptrace$b" ] && exec "$MODDIR/bin/zygisk-ptrace$b" stage post-fs-data "$@"; done
exit 0
