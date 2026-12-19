// Which module traces make Zygote keep its mounts (abort_zygote_unmount in module.cpp); the
// process then falls back to the per-process Clean namespace. Header-only, host-tested in
// loader/test/zygote_unmount_host.
#pragma once

#include <cstring>
#include <string>

// True when `target` is `prefix` itself or a path under it, with a '/' boundary - so /product
// never matches a longer name such as /productfoo.
inline bool zku_path_within(const std::string &target, const char *prefix) {
    size_t n = std::strlen(prefix);
    return target.compare(0, n, prefix) == 0 && (target.size() == n || target[n] == '/');
}

// Why the trace at `target` (mountinfo optional fields in `vfs_options`) must stay mounted in
// Zygote, or nullptr when Zygote may detach it. The protection no longer depends on the root
// implementation: /product and the overlays are kept for every root now (NyaZygisk 463d62b).
inline const char *zygote_keeps_mount(const std::string &target, const std::string &vfs_options) {
    // A shared mount propagates an unmount to its peers in other namespaces - including a slave
    // that is also shared (it carries both master:N and shared:M), whose detach can travel
    // sideways into already-forked siblings. Keep anything whose optional fields name a shared
    // peer group at all (NyaZygisk 463d62b, broadening 0840a99).
    if (vfs_options.find("shared:") != std::string::npos) return "shared trace";
    // Font overlay modules may mount files that the framework needs during early boot;
    // detaching them from Zygote can cause crashes.
    if (target.find("/font") != std::string::npos) return "font overlay";
    // /product/bin is system binaries, not resource overlays, so it alone stays detachable.
    if (zku_path_within(target, "/product/bin")) return nullptr;
    // Whole partitions the framework resolves resources from at runtime (NUL-separated, as in
    // daemon/mount.c, so there is no pointer array on 32-bit).
    for (const char *o = "/product\0/my_product"; *o; o += std::strlen(o) + 1)
        if (zku_path_within(target, o)) return "overlay";
    // An "/overlay" path component marks a resource-overlay mount on any partition: NyaZygisk
    // 463d62b names /system, /system_ext, /vendor and /odm; matching the component covers those
    // and any other, and detaching one leaves an inconsistent mount the app can observe.
    size_t p = target.find("/overlay");
    if (p != std::string::npos && (p + 8 == target.size() || target[p + 8] == '/')) return "overlay";
    return nullptr;
}
