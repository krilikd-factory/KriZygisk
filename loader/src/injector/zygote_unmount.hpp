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
    // daemon/mount.c, so there is no pointer array on 32-bit). The explicit trailing "\0" is
    // the list terminator: without it the step past "/my_product" lands one byte beyond the
    // literal (UBSan caught that read).
    for (const char *o = "/product\0/my_product\0"; *o; o += std::strlen(o) + 1)
        if (zku_path_within(target, o)) return "overlay";
    // An "/overlay" path component marks a resource-overlay mount on any partition: NyaZygisk
    // 463d62b names /system, /system_ext, /vendor and /odm; matching the component covers those
    // and any other, and detaching one leaves an inconsistent mount the app can observe.
    size_t p = target.find("/overlay");
    if (p != std::string::npos && (p + 8 == target.size() || target[p + 8] == '/')) return "overlay";
    return nullptr;
}

// Whether an fd a child zygote holds open (its /proc/self/fd link text) lives under a mount
// that Clean would detach. A child zygote (webview_zygote, an app_zygote) runs ForkCommon() ->
// FileDescriptorTable::ReopenOrDetach() again on every later fork: an inherited fd whose
// backing mount Clean detached makes each of those forks abort with ENOENT (NyaZygisk 6db1ec7).
// Only absolute paths are files; /dev nodes, " (deleted)" links and sockets/pipes/anon inodes
// ("socket:[...]", "anon_inode:...") are skipped, as upstream does.
inline bool zku_fd_under_trace(const std::string &fd_path, const std::string &trace_target) {
    if (fd_path.empty() || fd_path[0] != '/') return false;
    if (zku_path_within(fd_path, "/dev")) return false;
    static constexpr char kDeleted[] = " (deleted)";
    constexpr size_t kDel = sizeof(kDeleted) - 1;
    if (fd_path.size() >= kDel && fd_path.compare(fd_path.size() - kDel, kDel, kDeleted) == 0)
        return false;
    return zku_path_within(fd_path, trace_target.c_str());
}
