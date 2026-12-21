#include <dlfcn.h>
#include <unistd.h>

#include <cstdint>

#include "daemon.hpp"
#include "fwd_config.hpp"
#include "logging.hpp"
#include "obfstr.hpp"
#include "module_loader.hpp"
#include "system_server.hpp"
#include "trace.hpp"
#include "zygisk.hpp"
#include "zn_hook.hpp"
#include "zn_loader.hpp"
#include "zn_api.hpp"

using namespace std;

extern "C" [[gnu::visibility("default")]]
void entry(void* addr, size_t size, const char* path, TraceMode mode, uintptr_t config) {
    LOGI("zygisk library injected, version %s [mode: %d]", ZKSU_VERSION, mode);

    if (mode == TraceMode::ZN_OTHER) {
        // A native service (zn_services=1): `path` carries the bootstrap socket's descriptor
        // in the target instead of the work directory, which the service may not even reach.
        int boot_fd = static_cast<int>(reinterpret_cast<uintptr_t>(path));
        if (boot_fd >= 0) {
            zn::loadModulesFromBootstrapFd(boot_fd);
            close(boot_fd);
        }
        clean_linker_trace(OBF("libzygisk.so").c_str(), 1, 0, true);
        clean_libc_trace();
        if (config_anonymous_memory()) {
            modloader::WithImagesLocked(
                [](void *) {
                    spoof_virtual_maps(OBF("libzygisk.so").c_str(), /*private_only=*/true,
                                       /*clear_write_permission=*/false,
                                       /*scrub_phdrs=*/true);
                },
                nullptr);
            seal_cover();
        }
        return;
    }

    // The root ptracer parsed config.prop and forwarded the effective switches: install them so
    // this injected process and its forks answer every feature-toggle question from the forwarded
    // copy and never open config.prop themselves. A value without the sentinel (an older ptracer,
    // or the init bridge) leaves the injector reading config.prop, i.e. the previous behaviour.
    const uint32_t fwd = static_cast<uint32_t>(config);
    if (fwd_config::valid(fwd)) {
        install_forwarded_config(fwd);
        using zn::hook::PltEngine;
        const uint32_t eng = fwd_config::engine_of(fwd);
        zn::hook::setPltEngine(eng == fwd_config::kEngineLsplt     ? PltEngine::kLsplt
                               : eng == fwd_config::kEngineByteHook ? PltEngine::kByteHook
                                                                    : PltEngine::kYukiPlt);
    }

    zygiskd::Init(path);
    zn::initHookEngine();

    if (zn::isHyosSpawner()) {
        LOGI("Running inside hyos_spawner, initializing HyperOS Runtime");
        zn::initHyosRuntime();
        // The daemon may have been spawned moments ago for this very process.
        zn::loadAllModules(5);
        // The same traces the Zygote path removes (hook_entry, post-specialize): our solist
        // record, the atexit entries, and with anonymous memory the libzygisk.so path in
        // maps. libzygisk.so stays mapped here, so its pages are copied, not unmapped. ZN
        // modules loaded through the system loader were scrubbed by loadAllModules itself.
        {
            zygiskd::TmpPathBuf tp;
            clean_linker_trace(tp.c_str(), 1, 0, true);
        }
        clean_libc_trace();
        if (is_anonymous_memory_enabled()) {
            modloader::WithImagesLocked(
                [](void *) {
                    spoof_virtual_maps(OBF("libzygisk.so").c_str(), /*private_only=*/true,
                                       /*clear_write_permission=*/false,
                                       /*scrub_phdrs=*/true);
                },
                nullptr);
            seal_cover();
        }
        return;
    }

    if (!zygiskd::PingHeartbeat()) {
        LOGE("zygisk daemon is not running");
        return;
    }

    if (mode != TraceMode::SYSTEM_SERVER && debug_bisect(fwd_config::kBisectNullInject)) {
        hook_entry_null(addr, size);
        send_seccomp_event_if_needed();
        return;
    }

    switch (mode) {
    case TraceMode::SYSTEM_SERVER:
        // No zygote hooks here: system_server never forks an app, and it is already
        // specialized, so the lifecycle is driven directly instead.
        trigger_system_server_hooks();
        break;
    case TraceMode::STANDALONE:
        if (!hook_entry(addr, size)) return;
        send_seccomp_event_if_needed();
        // Load Zygisk Next modules matching current process
        zn::loadAllModules();
        // A zygote caught at its entry point runs these itself on the way up. One that
        // was already running is past that point, so drive them here.
        trigger_zygote_hooks();
        break;
    default:
        if (!hook_entry(addr, size)) return;
        send_seccomp_event_if_needed();
        // Load Zygisk Next modules matching current process
        zn::loadAllModules();
        break;
    }
}

/**
 * @brief Intercepts calls to __cxa_atexit to prevent registration of exit handlers.
 *
 * This function serves as a local replacement for the __cxa_atexit provided by libc.
 * By providing our own version, the dynamic linker resolves any calls from within our
 * injector library (and its static dependencies) to this function instead of the real one.
 *
 * @param func The function pointer (destructor) to be registered.
 * @param arg  A pointer to the argument for the function (the 'this' pointer for an object).
 * @param dso  A handle to the shared object that is registering the handler.
 * @return int Always returns 0 to indicate success, tricking the caller into thinking
 *             the handler was registered while we have actually blocked it.
 */
extern "C" int __cxa_atexit(void (*func)(void*), void* arg, void* dso) {
    // Dl_info will be filled with information about the library
    // containing the function pointer 'func'.
    Dl_info info;

    // Use dladdr() to resolve the function pointer to a library and symbol.
    if (dladdr(reinterpret_cast<const void*>(func), &info)) {
        // Successfully resolved the address.
        const char* library_path = info.dli_fname ? info.dli_fname : "<unknown library>";
        const char* symbol_name = info.dli_sname ? info.dli_sname : "<unknown symbol>";

        LOGV("atexit registration BLOCKED [func, lib, sym, obj, dso]: [%p, %s, %s, %p, %p]", func,
             library_path, symbol_name, arg, dso);

    } else {
        // dladdr() failed. We can still log the raw pointer.
        LOGV("atexit registration BLOCKED for function at %p without library information).", func);
    }

    return 0;
}
