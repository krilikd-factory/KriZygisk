#pragma once

#include <sys/mman.h>
#include <tuple>
#include <vector>

#include <lsplt.hpp>

// Zygote keeps its last /proc/self/maps scan for the whole boot, and every app forks with a
// private copy of it (strings included). Once the later full scans are done, only three readers
// are left: restore_plt_hook / the property_get unhook (LSPlt matches the hooked libraries by
// dev/inode) and the system_server path ([anon:stack_and_tls:main]). Keep just that:
//   * lines of a library in plt_backup (libandroid_runtime, libart);
//   * an anonymous private rw line that starts where such a library's writable line (or an
//     earlier continuation) ends: LSPlt files it under that library (lsplt.cc, 9df80d4);
//   * the first readable [anon:stack_and_tls:main] (bionic puts a ---p guard line before it).
template <class Backup>
inline void trim_map_infos(std::vector<lsplt::MapInfo> &maps, const Backup &plt_backup) {
    auto ours = [&](const lsplt::MapInfo &m) {
        for (const auto &b : plt_backup)
            if (std::get<0>(b) == m.dev && std::get<1>(b) == m.inode) return true;
        return false;
    };
    std::vector<lsplt::MapInfo> kept;
    uintptr_t cont_end = 0;
    bool stack = false;
    for (auto &m : maps) {
        const bool anon = m.path.empty() || m.path[0] == '[';
        const bool rw = m.is_private && (m.perms & PROT_READ) && (m.perms & PROT_WRITE);
        if (!stack && (m.perms & PROT_READ) && m.path == "[anon:stack_and_tls:main]") {
            stack = true;
            cont_end = 0;
            kept.push_back(std::move(m));
        } else if (anon && rw && cont_end != 0 && m.start == cont_end) {
            cont_end = m.end;
            kept.push_back(std::move(m));
        } else if (!anon && m.inode != 0 && ours(m)) {
            cont_end = rw ? m.end : 0;
            kept.push_back(std::move(m));
        } else {
            cont_end = 0;
        }
    }
    kept.shrink_to_fit();
    maps = std::move(kept);
}
