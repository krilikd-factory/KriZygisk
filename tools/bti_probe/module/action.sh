#!/system/bin/sh
# Runs the probe once and prints its report. Nothing runs at boot; nothing is written.
D=${0%/*}
case "$(getprop ro.product.cpu.abi)" in
arm64-v8a) ;;
*) echo "arm64 only"; exit 0 ;;
esac
chmod 0755 "$D/kz_bti_probe" 2>/dev/null
"$D/kz_bti_probe" 2>&1
echo
echo "Send this text to the developer, then remove the module."
