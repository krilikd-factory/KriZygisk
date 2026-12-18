#!/system/bin/sh

export TMP_PATH="@WORK_DIRECTORY@"

[ -n "$TMP_PATH" ] && rm -rf -- "$TMP_PATH"

# The pre-v4.5 work directory, in case an install never moved it across.
[ "$TMP_PATH" = /data/system_de/nyazygisk ] || rm -rf -- /data/system_de/nyazygisk

# Diagnostics kept by diagnostics.sh (previous-boot evidence, boot state).
rm -rf -- /data/adb/krizygisk
