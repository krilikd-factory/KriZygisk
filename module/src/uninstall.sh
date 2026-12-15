#!/system/bin/sh

export TMP_PATH="@WORK_DIRECTORY@"

[ -n "$TMP_PATH" ] && rm -rf -- "$TMP_PATH"

# Diagnostics kept by diagnostics.sh (previous-boot evidence, boot state).
rm -rf -- /data/adb/krizygisk
