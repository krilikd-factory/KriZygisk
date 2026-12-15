#!/system/bin/sh
MODDIR=${0%/*}
# Safe mode (boot guard): this boot runs without Zygisk.
{ command . "$MODDIR/bootlib.sh" && safe_now; } >/dev/null 2>&1 && exit 0
for b in 64 32; do [ -x "$MODDIR/bin/zygisk-ptrace$b" ] && exec "$MODDIR/bin/zygisk-ptrace$b" stage soft-reboot "$@"; done
exit 0
