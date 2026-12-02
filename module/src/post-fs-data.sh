#!/system/bin/sh
MODDIR=${0%/*}
# A boot or a userspace restart starts the installed version: nothing is pending any more.
rm -f "$MODDIR/.apply_pending" "$MODDIR/.hot_upgrade" 2>/dev/null
# Keep evidence of a previous boot that ended badly (bounded, local, see diagnostics.sh).
sh "$MODDIR/diagnostics.sh" capture >/dev/null 2>&1
# Boot guard: after boots in a row that did not complete, this one runs without Zygisk.
sh "$MODDIR/diagnostics.sh" guard >/dev/null 2>&1 && exit 0
if [ -x "$MODDIR/bin/zygisk-ptrace64" ]; then
  exec "$MODDIR/bin/zygisk-ptrace64" stage post-fs-data "$@"
elif [ -x "$MODDIR/bin/zygisk-ptrace32" ]; then
  exec "$MODDIR/bin/zygisk-ptrace32" stage post-fs-data "$@"
fi
exit 0
