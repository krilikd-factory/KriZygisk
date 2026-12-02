// The daemon's fixed paths under $ZD_ROOT in host builds (zd.h, ZD_HOST_TEST).
#include <stdlib.h>

#include "zd.h"

const char *zd_path_config = "/nonexistent-kz/data/system_de/nyazygisk/config.prop";
const char *zd_path_config_dir = "/nonexistent-kz/data/system_de/nyazygisk";
const char *zd_path_packages = "/nonexistent-kz/data/system/packages.list";
const char *zd_path_modules = "/nonexistent-kz/data/adb/modules";
const char *zd_path_tombstones = "/nonexistent-kz/data/tombstones";

__attribute__((constructor)) static void host_paths(void) {
    const char *root = getenv("ZD_ROOT");
    if (root == NULL) return;
    zd_path_config = xasprintf("%s/data/system_de/nyazygisk/config.prop", root);
    zd_path_config_dir = xasprintf("%s/data/system_de/nyazygisk", root);
    zd_path_packages = xasprintf("%s/data/system/packages.list", root);
    zd_path_modules = xasprintf("%s/data/adb/modules", root);
    zd_path_tombstones = xasprintf("%s/data/tombstones", root);
}
