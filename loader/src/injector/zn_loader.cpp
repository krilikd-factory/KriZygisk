#include "zn_loader.hpp"
#include "zn_api.hpp"
#include "zn_hook.hpp"
#include "logging.hpp"
#include "module_boundary.hpp"
#include "daemon.hpp"
#include "dl.hpp"
#include "module_loader.hpp"
#include "solist.hpp"
#include "zygisk.hpp"
#include "zygisk_next_api.h"
#include "zkd_socket.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <vector>

namespace zn {

namespace {

std::atomic<bool> g_zn_resident{false};

std::string getProcessPath() {
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    std::string p(buf, static_cast<size_t>(n));
    // Strip the " (deleted)" suffix that the kernel appends when the
    // on-disk binary has been replaced (e.g. during system updates).
    constexpr std::string_view kDeleted = " (deleted)";
    if (p.size() > kDeleted.size() &&
        p.compare(p.size() - kDeleted.size(), kDeleted.size(), kDeleted) == 0) {
        p.resize(p.size() - kDeleted.size());
    }
    return p;
}

std::string getProcessName() {
    const std::string p = getProcessPath();
    const auto pos = p.rfind('/');
    return pos == std::string::npos ? p : p.substr(pos + 1);
}

// report_to_daemon: false in a native service (ZN_OTHER), which reports over its bootstrap socket
// instead; precreated_broker: the companion broker the injector registered for that service.
bool loadEntry(const zygiskd::ZnPlanEntry& entry, bool* via_system, bool* unloaded_on_fail,
               bool report_to_daemon = true, int precreated_broker = -1) {
    auto report = [&](bool ok) {
        if (report_to_daemon) zygiskd::ReportZnModule(entry.lib_path, ok);
    };
    *via_system = false;
    *unloaded_on_fail = false;
    void* lib = modloader::Dlopen(entry.lib_fd.get(), kZnModuleMemfdName, via_system,
                                  entry.lib_path.c_str());
    if (!lib) {
        LOGE("ZN: load %s (fd %d) failed", entry.lib_path.c_str(), entry.lib_fd.get());
        report(false);
        return false;
    }

    auto* m = reinterpret_cast<ZygiskNextModule*>(modloader::Dlsym(lib, "zn_module"));
    if (!m || !m->onModuleLoaded) {
        LOGE("ZN: %s does not export zn_module", entry.lib_path.c_str());
        *unloaded_on_fail = modloader::Dlclose(lib);
        report(false);
        return false;
    }

    if (m->target_api_version < 1 || m->target_api_version > ZYGISK_NEXT_API_VERSION) {
        LOGW("ZN: %s requires API version %d, supported 1..%d", entry.lib_path.c_str(),
             m->target_api_version, ZYGISK_NEXT_API_VERSION);
        *unloaded_on_fail = modloader::Dlclose(lib);
        report(false);
        return false;
    }

    auto* handle = new ZnModuleHandle();
    handle->lib_path = entry.lib_path;
    handle->companion = entry.companion;
    handle->target_api_version = m->target_api_version;

    if (entry.companion && m->target_api_version < 3) {
        LOGW("ZN: %s targets API %d (< 3), so no companion",
             entry.lib_path.c_str(), m->target_api_version);
    } else if (entry.companion && precreated_broker >= 0) {
        // A native service cannot reach cp64.sock: the injector made a socketpair in the
        // service's context and registered the other end with the daemon (NyaZygisk b0e1477).
        int raw = fcntl(precreated_broker, F_DUPFD_CLOEXEC, 0);
        if (raw >= 0) {
            handle->companion_broker_fd = raw;
            LOGD("ZN: pre-registered companion broker fd=%d for %s", raw, entry.lib_path.c_str());
        }
    } else if (entry.companion && m->target_api_version >= 3 && zn::isHyosRuntime()) {
        // Specialized hyos_spawner children drop to an app UID and appdomain SELinux
        // context, where neither DAC nor SEPolicy allows connecting to cp64.sock.
        // Pre-create a zygote-labeled SOCK_DGRAM socketpair while still root/zygote
        // and inherit the client end across fork: stock AOSP appdomain policy allows
        // zygote:fd use + zygote:unix_dgram_socket write with zero extra sepolicy rules.
        int sv[2] = {-1, -1};
        if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv) == 0) {
            struct timeval tv{
                .tv_sec = 3,
                .tv_usec = 0,
            };
            setsockopt(sv[0], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            if (zygiskd::RegisterZnCompanionBroker(entry.lib_path, sv[1])) {
                handle->companion_broker_fd = sv[0];
                LOGD("ZN: registered HYOS companion broker fd=%d for %s", sv[0],
                     entry.lib_path.c_str());
            } else {
                LOGW("ZN: failed to register HYOS companion broker for %s",
                     entry.lib_path.c_str());
                close(sv[0]);
            }
            close(sv[1]);
        } else {
            PLOGE("ZN: socketpair for HYOS companion broker");
        }
    }

    const ZygiskNextAPI* api = getApiForVersion(m->target_api_version);
    g_zn_resident.store(true, std::memory_order_release);

    LOGD("ZN: loading module %s (companion=%s, api=%d)", entry.lib_path.c_str(),
         entry.companion ? "yes" : "no", m->target_api_version);
    // Loaded either way: a module that threw stays resident, its hooks may point into it.
    const bool ok = kz_call_module(reinterpret_cast<void (*)(void*, void*)>(m->onModuleLoaded),
                                   handle, const_cast<ZygiskNextAPI*>(api));
    if (!ok) LOGE("ZN: a C++ exception escaped onModuleLoaded of %s", entry.lib_path.c_str());
    report(ok);
    return true;
}

}  // namespace

bool hasResidentState() {
    return g_zn_resident.load(std::memory_order_acquire) || zn::hook::hasActiveHooks();
}

void loadAllModules(unsigned char connect_retry) {
    const std::string proc_name = getProcessName();
    const std::string proc_path = getProcessPath();
    LOGD("ZN: requesting boot plan for pid %d (name=%s, path=%s)", getpid(),
         proc_name.c_str(), proc_path.c_str());

    auto plan = zygiskd::GetZnPlan(proc_name, proc_path, connect_retry);
    LOGD("ZN: received %zu module(s) from daemon", plan.size());

    size_t system_loaded = 0;
    size_t system_unloaded = 0;
    const bool anon_mem = config_anonymous_memory();
    for (const auto& entry : plan) {
        if (entry.lib_fd.get() < 0) continue;
        bool via_system = false;
        bool unloaded_on_fail = false;
        if (loadEntry(entry, &via_system, &unloaded_on_fail)) {
            if (via_system) {
                system_loaded++;
                if (anon_mem) {
                    spoof_fd_maps(entry.lib_fd.get(), /*private_only=*/true);
                }
            }
        } else if (via_system) {
            system_loaded++;
            if (unloaded_on_fail) system_unloaded++;
        }
    }

    // Batch the cleanup after the whole plan is processed, same as the regular Zygisk
    // module path does once for every module instead of per-module. Custom-linker
    // modules leave no memfd mapping and no solist entry, so only scrub when at least
    // one module fell back to the system loader.
    if (system_loaded > 0) {
        clean_linker_trace(kZnModuleMemfdName, system_loaded, system_unloaded, /*unload_soinfo=*/true);
    }
}

bool loadModulesFromBootstrapFd(int boot_fd) {
    if (boot_fd < 0) return false;
    struct timeval tv{.tv_sec = 5, .tv_usec = 0};
    setsockopt(boot_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(boot_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    // Header: anonymous_memory, custom_linker, PLT engine (0 YukiPLT, 1 ByteHook, 2 LSPlt),
    // memfd_cover. A native service usually may not read config.prop at all, so the monitor
    // sends every switch the injected code needs; loader and monitor always ship together.
    uint8_t header[4] = {};
    if (zkd_xread(boot_fd, header, sizeof(header)) != static_cast<ssize_t>(sizeof(header))) {
        LOGE("ZN bootstrap: failed to read config header");
        return false;
    }
    set_config_snapshot(header[0] != 0, header[1] != 0, header[3] != 0);
#ifndef __riscv
    zn::hook::setPltEngine(header[2] == 2   ? zn::hook::PltEngine::kLsplt
                           : header[2] == 1 ? zn::hook::PltEngine::kByteHook
                                            : zn::hook::PltEngine::kYukiPlt);
#else
    zn::hook::setPltEngine(zn::hook::PltEngine::kLsplt);
#endif

    size_t count = zkd_read_usize(boot_fd);
    if (count == 0 || count > 256) {
        LOGW("ZN bootstrap: invalid/empty module count %zu", count);
        return false;
    }
    struct BootItem {
        zygiskd::ZnPlanEntry entry;
        UniqueFd broker_fd;
    };
    std::vector<BootItem> items;
    items.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        char* raw_path = zkd_read_string(boot_fd, nullptr);
        uint8_t companion = zkd_read_u8(boot_fd);
        int lib_fd = zkd_recv_fd(boot_fd);
        int broker_fd = -1;
        if (companion && zkd_read_u8(boot_fd) != 0) broker_fd = zkd_recv_fd(boot_fd);
        std::string lib_path = raw_path ? raw_path : "";
        free(raw_path);
        if (lib_path.empty() || lib_fd < 0) {
            if (lib_fd >= 0) close(lib_fd);
            if (broker_fd >= 0) close(broker_fd);
            continue;
        }
        items.push_back(BootItem{zygiskd::ZnPlanEntry(std::move(lib_path), companion != 0, lib_fd),
                                 UniqueFd(broker_fd)});
    }

    size_t system_loaded = 0, system_unloaded = 0;
    const bool anon_mem = config_anonymous_memory();
    std::vector<std::pair<std::string, bool>> reports;
    reports.reserve(items.size());
    for (auto& item : items) {
        bool via_system = false, unloaded_on_fail = false;
        bool loaded = loadEntry(item.entry, &via_system, &unloaded_on_fail, false, item.broker_fd.get());
        reports.emplace_back(item.entry.lib_path, loaded);
        if (loaded) {
            if (via_system) {
                system_loaded++;
                if (anon_mem) spoof_fd_maps(item.entry.lib_fd.get(), /*private_only=*/true);
            }
        } else if (via_system) {
            system_loaded++;
            if (unloaded_on_fail) system_unloaded++;
        }
    }
    // The injector reports each result to the daemon (zn_modules_state, WebUI).
    for (const auto& [path, loaded] : reports) {
        if (!zkd_write_string(boot_fd, path.data(), path.size()) || !zkd_write_u8(boot_fd, loaded ? 1 : 0))
            break;
    }
    if (system_loaded > 0) {
        // A staged file records ".../zn_libs/..." as its path, a memfd the memfd name; a set can
        // hold both.
        bool dropped = Linker::dropSoPath(kZnModuleMemfdName, true, nullptr, nullptr);
        dropped |= Linker::dropSoPath("/zn_libs/", true, nullptr, nullptr);
        Linker::resetCounters(system_loaded, dropped ? system_loaded : system_unloaded);
    }
    return true;
}

}  // namespace zn
