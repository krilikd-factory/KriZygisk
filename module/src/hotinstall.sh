#!/system/bin/sh
MODDIR=${0%/*}
# Safe mode (the boot guard) wins over a hot install, as in every other entry point.
{ command . "$MODDIR/bootlib.sh" && safe_now; } >/dev/null 2>&1 && exit 0
# An in-place update (customize.sh): the files are live, the running stack is kept as it is until
# a userspace restart or a reboot starts the new one (post-fs-data clears the mark).
if [ -f "$MODDIR/.hot_upgrade" ]; then
  rm -f "$MODDIR/.hot_upgrade"
  touch "$MODDIR/.apply_pending"
  exit 0
fi
for b in 64 32; do [ -x "$MODDIR/bin/zygisk-ptrace$b" ] && exec "$MODDIR/bin/zygisk-ptrace$b" stage hotinstall "$@"; done
exit 0
