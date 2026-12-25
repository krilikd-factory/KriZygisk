#!/system/bin/sh
MODDIR=${0%/*}
command . "$MODDIR/bootlib.sh" >/dev/null 2>&1; boot_completed >/dev/null 2>&1
# Safe resetprop for OnePlus: one pass for this boot (it checks Safe mode and the device itself).
sh "$MODDIR/safe-resetprop.sh" boot >/dev/null 2>&1
# spoof.prop: only with spoof_props=1 in config.prop (off by default).
sh "$MODDIR/spoof-props.sh" boot >/dev/null 2>&1
exit 0
