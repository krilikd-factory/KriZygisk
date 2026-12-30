#!/system/bin/sh
# The directory FinaSU knows KriZygisk by (bootlib.sh, finasu_mark).
m=/data/adb/modules/nekozygisk
[ -e "$m/module.prop" ] || { rm -f "$m/disable" "$m/remove"; rmdir "$m"; } 2>/dev/null

# KriZygisk up to v4.8 has the module id zygisksu and uses the same directories. Where that
# version stays (the update was cancelled, or the older one was flashed again), they stay too.
for d in /data/adb/modules/zygisksu /data/adb/modules_update/zygisksu; do
  [ -e "$d/remove" ] && continue
  grep -qE '^(name=(KriZygisk|-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸)|updateJson=.*/KriZygisk/)' "$d/module.prop" 2>/dev/null && exit 0
done

export TMP_PATH="@WORK_DIRECTORY@"

[ -n "$TMP_PATH" ] && rm -rf -- "$TMP_PATH"

# The pre-v4.5 work directory, in case an install never moved it across.
[ "$TMP_PATH" = /data/system_de/nyazygisk ] || rm -rf -- /data/system_de/nyazygisk

# Diagnostics kept by diagnostics.sh (previous-boot evidence, boot state).
rm -rf -- /data/adb/krizygisk
