// Which module traces make Zygote keep its mounts (abort_zygote_unmount in module.cpp); the
// process then falls back to the per-process Clean namespace. Header-only, host-tested in
// loader/test/zygote_unmount_host.
#pragma once

#include <string>

// Why the trace at `target` (mountinfo optional fields in `vfs_options`) must stay mounted in
// Zygote, or nullptr when Zygote may detach it.
inline const char *zygote_keeps_mount(const std::string &target, const std::string &vfs_options,
                                      bool is_magisk) {
    // A shared mount that is not a slave has peers in other namespaces, and the unmount would
    // reach them too (NyaZygisk 0840a99).
    if (vfs_options.find("shared:") != std::string::npos &&
        vfs_options.find("master:") == std::string::npos)
        return "shared trace without a master";
    // Font overlay modules may mount files that the framework needs during early boot;
    // detaching them from Zygote can cause crashes.
    if (target.find("/font") != std::string::npos) return "font overlay";
    // Only /product/bin is safe to unmount (system binaries, not resource overlays); with
    // other roots only /product itself is kept.
    if (target.starts_with("/product") && !target.starts_with("/product/bin") &&
        (is_magisk || target == "/product"))
        return "/product overlay";
    return nullptr;
}
