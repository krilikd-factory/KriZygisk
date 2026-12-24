// The daemon's fixed paths under $ZD_ROOT in host builds (zd.h, ZD_HOST_TEST).
#include <stdlib.h>

#include "zd.h"

const char *zd_path_config = "/nonexistent-kz/data/system_de/kzd/config.prop";
const char *zd_path_config_dir = "/nonexistent-kz/data/system_de/kzd";
const char *zd_path_packages = "/nonexistent-kz/data/system/packages.list";
const char *zd_path_modules = "/nonexistent-kz/data/adb/modules";
const char *zd_path_tombstones = "/nonexistent-kz/data/tombstones";
const char *zd_path_magisk_db = "/nonexistent-kz/data/adb/magisk.db";
const char *zd_path_magisk_wal = "/nonexistent-kz/data/adb/magisk.db-wal";
const char *zd_path_ksu_allowlist = "/nonexistent-kz/data/adb/ksu/.allowlist";
const char *zd_path_apatch_config = "/nonexistent-kz/data/adb/ap/package_config";
const char *zd_path_apd = "/nonexistent-kz/data/adb/apd";
const char *zd_path_user_de = "/nonexistent-kz/data/user_de/0";
int zd_init_pid = 1;

__attribute__((constructor)) static void host_paths(void) {
    if (getenv("ZD_INIT_PID")) zd_init_pid = atoi(getenv("ZD_INIT_PID"));
    const char *root = getenv("ZD_ROOT");
    if (root == NULL) return;
    zd_path_config = xasprintf("%s/data/system_de/kzd/config.prop", root);
    zd_path_config_dir = xasprintf("%s/data/system_de/kzd", root);
    zd_path_packages = xasprintf("%s/data/system/packages.list", root);
    zd_path_modules = xasprintf("%s/data/adb/modules", root);
    zd_path_tombstones = xasprintf("%s/data/tombstones", root);
    zd_path_magisk_db = xasprintf("%s/data/adb/magisk.db", root);
    zd_path_magisk_wal = xasprintf("%s-wal", zd_path_magisk_db);
    zd_path_ksu_allowlist = xasprintf("%s/data/adb/ksu/.allowlist", root);
    zd_path_apatch_config = xasprintf("%s/data/adb/ap/package_config", root);
    zd_path_apd = xasprintf("%s/data/adb/apd", root);
    zd_path_user_de = xasprintf("%s/data/user_de/0", root);
}
