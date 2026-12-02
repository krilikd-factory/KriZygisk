#!/system/bin/sh
MODDIR=${0%/*}
# Safe mode (the boot guard) wins over a hot install, as in every other entry point.
sh "$MODDIR/diagnostics.sh" safe-now >/dev/null 2>&1 && exit 0
# An in-place update (customize.sh): the files are live, the running stack is kept as it is until
# a userspace restart or a reboot starts the new one (post-fs-data clears the mark).
if [ -f "$MODDIR/.hot_upgrade" ]; then
  rm -f "$MODDIR/.hot_upgrade"
  touch "$MODDIR/.apply_pending"
  echo "- Files updated. The running KriZygisk keeps working until Android restarts."
  echo "- Apply now: KriZygisk WebUI -> Apply (quick userspace restart), or the manager's soft reboot."
  exit 0
fi
if [ -x "$MODDIR/bin/zygisk-ptrace64" ]; then
  exec "$MODDIR/bin/zygisk-ptrace64" stage hotinstall "$@"
elif [ -x "$MODDIR/bin/zygisk-ptrace32" ]; then
  exec "$MODDIR/bin/zygisk-ptrace32" stage hotinstall "$@"
fi
exit 0
