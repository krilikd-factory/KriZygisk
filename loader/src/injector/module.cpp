#include "module.hpp"

#include <android/dlext.h>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <lsplt.hpp>
#include <algorithm>
#include <string_view>

#include "daemon.hpp"
#include "dl.hpp"
#include "files.hpp"
#include "logging.hpp"
#include "module_boundary.hpp"
#include "module_loader.hpp"
#include "solist.hpp"
#include "misc.hpp"
#include "fwd_config.hpp"
#include "zygisk.hpp"
#include "zygote_unmount.hpp"
#include "zn_api.hpp"
#include "zn_hook.hpp"

// Structure for the getdents64 syscall
struct linux_dirent64 {
    uint64_t         d_ino;
    int64_t          d_off;
    unsigned short   d_reclen;
    unsigned char    d_type;
    char             d_name[];
};

// Extremely fast inline string-to-int parser (avoids atoi overhead)
static inline int fast_atoi(const char* str) {
    int val = 0;
    while (*str >= '0' && *str <= '9') {
        val = val * 10 + (*str++ - '0');
    }
    return val;
}

using namespace std;

ZygiskModule::ZygiskModule(int id, void *handle, void *entry)
    : id(id), handle(handle), entry{entry}, api{}, mod{nullptr} {
    // Make sure all pointers are null
    memset(&api, 0, sizeof(api));
    api.base.impl = this;
    api.base.registerModule = &ZygiskModule::RegisterModuleImpl;
}

bool ZygiskModule::RegisterModuleImpl(ApiTable *api, long *module) {
    if (api == nullptr || module == nullptr) return false;

    long api_version = *module;
    // Unsupported version: reported as rejected_api if the module ends up unregistered.
    if (api_version < 1 || api_version > ZYGISK_API_VERSION) {
        if (api->base.impl) api->base.impl->api_refused = true;
        return false;
    }

    // Set the actual module_abi*
    api->base.impl->mod = {module};

    // Fill in API accordingly with module API version
    if (api_version >= 1) {
        api->v1.hookJniNativeMethods = hookJniNativeMethods;
        api->v1.pltHookRegister = [](auto a, auto b, auto c, auto d) {
            if (g_ctx) g_ctx->plt_hook_register(a, b, c, d);
        };
        api->v1.pltHookExclude = [](auto a, auto b) {
            if (g_ctx) g_ctx->plt_hook_exclude(a, b);
        };
        api->v1.pltHookCommit = []() { return g_ctx && g_ctx->plt_hook_commit(); };
        api->v1.connectCompanion = [](ZygiskModule *m) { return m->connectCompanion(); };
        api->v1.setOption = [](ZygiskModule *m, auto opt) { m->setOption(opt); };
    }
    if (api_version >= 2) {
        api->v2.getModuleDir = [](ZygiskModule *m) { return m->getModuleDir(); };
        api->v2.getFlags = [](auto) { return ZygiskModule::getFlags(); };
    }
    if (api_version >= 4) {
        api->v4.pltHookCommit = []() {
            auto maps = scan_map_infos();
            return lsplt::CommitHook(maps);
        };
        api->v4.pltHookRegister = [](dev_t dev, ino_t inode, const char *symbol, void *fn,
                                     void **backup) {
            if (dev == 0 || inode == 0 || symbol == nullptr || fn == nullptr) return;
            lsplt::RegisterHook(dev, inode, symbol, fn, backup);
        };
        api->v4.exemptFd = [](int fd) { return g_ctx && g_ctx->exempt_fd(fd); };
    }

    return true;
}

uint8_t ZygiskModule::verdict() const {
    if (threw) return ZKD_LOAD_REJECTED;
    return zkd_module_verdict(mod.v1, api_refused, ZYGISK_API_VERSION);
}

void ZygiskModule::guarded(const char *what, void (*fn)(void *, void *), void *a,
                           const void *b) const {
    if (threw) return;
    if (!kz_call_module(fn, a, const_cast<void *>(b))) {
        threw = true;
        LOGE("module %d: a C++ exception escaped %s, no more callbacks for it here", id, what);
    }
}

/* Zygisksu changed: Use own zygiskd */
int ZygiskModule::connectCompanion() const { return zygiskd::ConnectCompanion(id); }

#ifdef ZYGISK_DEBUG
// FD attribution, debug builds only (release builds compile none of it): every module-dir
// descriptor handed to a module is recorded with the module, the phase and the directory's
// identity, and run_modules_post() reports which of them the module still holds. The module
// owns these descriptors (a new one per call); this only says who kept one.
namespace {
struct HandedDir {
    int fd;
    int module;
    uint64_t dev;
    uint64_t ino;
};
HandedDir g_handed_dirs[16];
size_t g_handed_count = 0;
}  // namespace

static void report_module_dir_fds(const char *process) {
    for (size_t i = 0; i < g_handed_count; ++i) {
        const HandedDir &h = g_handed_dirs[i];
        struct stat st {};
        const bool held = fstat(h.fd, &st) == 0 && static_cast<uint64_t>(st.st_dev) == h.dev &&
                          static_cast<uint64_t>(st.st_ino) == h.ino;
        LOGD("fd-trace [%s]: module %d %s module-dir fd %d after post-specialize", process ? process : "?",
             h.module, held ? "STILL HOLDS" : "closed", h.fd);
    }
    g_handed_count = 0;
}
#endif

/* Zygisksu changed: Use own zygiskd. Each call opens a new descriptor (O_CLOEXEC) that the
 * calling module owns and must close; the loader keeps no reference to it. */
int ZygiskModule::getModuleDir() const {
    const int fd = zygiskd::GetModuleDir(id);
#ifdef ZYGISK_DEBUG
    if (fd >= 0) {
        struct stat st {};
        const int fdflags = fcntl(fd, F_GETFD);
        LOGD("fd-trace: module %d getModuleDir -> fd %d (cloexec=%d, %s)", id, fd,
             fdflags >= 0 && (fdflags & FD_CLOEXEC) ? 1 : 0,
             g_ctx && (g_ctx->flags & POST_SPECIALIZE) ? "post" : "pre");
        if (fstat(fd, &st) == 0 && g_handed_count < sizeof(g_handed_dirs) / sizeof(g_handed_dirs[0])) {
            g_handed_dirs[g_handed_count++] = {fd, id, static_cast<uint64_t>(st.st_dev),
                                               static_cast<uint64_t>(st.st_ino)};
        }
    }
#endif
    return fd;
}

void ZygiskModule::setOption(zygisk::Option opt) {
    if (g_ctx == nullptr) return;
    switch (opt) {
    case zygisk::FORCE_DENYLIST_UNMOUNT:
        g_ctx->flags |= DO_REVERT_UNMOUNT;
        break;
    case zygisk::DLCLOSE_MODULE_LIBRARY:
        unload = true;
        break;
    }
}

uint32_t ZygiskModule::getFlags() { return g_ctx ? (g_ctx->info_flags & ~PRIVATE_MASK) : 0; }

bool ZygiskModule::tryUnload() const { return unload && !threw && modloader::Dlclose(handle); }

bool ZygiskModule::loadedBySystem() const { return !modloader::IsCustom(handle); }

// -----------------------------------------------------------------

// The post callbacks take a const argument; the boundary passes it through unchanged.
#define MODULE_FN(method) reinterpret_cast<void (*)(void *, void *)>(mod.v1->method)

#define call_app(method)                                                                           \
    switch (*mod.api_version) {                                                                    \
    case 1:                                                                                        \
    case 2: {                                                                                      \
        AppSpecializeArgs_v1 a(args);                                                              \
        guarded(#method, MODULE_FN(method), mod.v1->impl, &a);                                     \
        break;                                                                                     \
    }                                                                                              \
    case 3:                                                                                        \
    case 4:                                                                                        \
    case 5:                                                                                        \
        guarded(#method, MODULE_FN(method), mod.v1->impl, args);                                   \
        break;                                                                                     \
    }

void ZygiskModule::preAppSpecialize(AppSpecializeArgs_v5 *args) const { call_app(preAppSpecialize) }

void ZygiskModule::postAppSpecialize(const AppSpecializeArgs_v5 *args) const {
    call_app(postAppSpecialize)
}

void ZygiskModule::preServerSpecialize(ServerSpecializeArgs_v1 *args) const {
    guarded("preServerSpecialize", MODULE_FN(preServerSpecialize), mod.v1->impl, args);
}

void ZygiskModule::postServerSpecialize(const ServerSpecializeArgs_v1 *args) const {
    guarded("postServerSpecialize", MODULE_FN(postServerSpecialize), mod.v1->impl, args);
}

// -----------------------------------------------------------------

void ZygiskContext::plt_hook_register(const char *regex, const char *symbol, void *fn,
                                      void **backup) {
    if (regex == nullptr || symbol == nullptr || fn == nullptr) return;
    regex_t re;
    if (regcomp(&re, regex, REG_NOSUB) != 0) return;
    mutex_guard lock(hook_info_lock);
    register_info.emplace_back(RegisterInfo{re, symbol, fn, backup});
}

void ZygiskContext::plt_hook_exclude(const char *regex, const char *symbol) {
    if (!regex) return;
    regex_t re;
    if (regcomp(&re, regex, REG_NOSUB) != 0) return;
    mutex_guard lock(hook_info_lock);
    ignore_info.emplace_back(IgnoreInfo{re, symbol ?: ""});
}

void ZygiskContext::plt_hook_process_regex(const std::vector<lsplt::MapInfo> &maps) {
    if (register_info.empty()) return;
    for (const auto &map : maps) {
        if (map.offset != 0 || !map.is_private || !(map.perms & PROT_READ)) continue;
        for (auto &reg : register_info) {
            if (regexec(&reg.regex, map.path.data(), 0, nullptr, 0) != 0) continue;
            bool ignored = false;
            for (auto &ign : ignore_info) {
                if (!ign.symbol.empty() && ign.symbol != reg.symbol) continue;
                if (regexec(&ign.regex, map.path.data(), 0, nullptr, 0) == 0) {
                    ignored = true;
                    break;
                }
            }
            if (!ignored) {
                lsplt::RegisterHook(map.dev, map.inode, reg.symbol, reg.callback, reg.backup);
            }
        }
    }
}

bool ZygiskContext::plt_hook_commit() {
    auto maps = scan_map_infos();
    {
        mutex_guard lock(hook_info_lock);
        plt_hook_process_regex(maps);
        for (auto &reg : register_info) regfree(&reg.regex);
        for (auto &ign : ignore_info) regfree(&ign.regex);
        register_info.clear();
        ignore_info.clear();
    }
    return lsplt::CommitHook(maps);
}

// -----------------------------------------------------------------

// Targets that a process forked from zygote is allowed to carry, in the order of
// the kPathAllowlist that AOSP's own descriptor check walks in
// frameworks/base/core/jni/fd_utils.cpp, so keeping the two in sync stays a
// plain diff. Its /dev/socket entries are left out: a socket reads back from
// /proc/self/fd as socket:[inode] rather than as a path, so no readlink can
// match one, and the framework replaces the sockets it allows with /dev/null in
// place rather than carrying them into the child.
//
// FileDescriptorAllowlist::IsAllowed() accepts more than this list through
// prefix and suffix rules: framework and APEX jars, resource overlays, their
// idmaps and ART's boot image memfd. Zygote opens those before our snapshot, so
// they never reach this check, and the list mirrors the static allowlist alone
// rather than growing a second copy of those rules.
//
// One string of NUL-separated paths, ended by an empty one: an array of pointers would add a
// pointer and a relocation per entry to every libzygisk.so.
static constexpr char kAllowedFdTargets[] =
    "/dev/null\0"
    "/sys/kernel/debug/tracing/trace_marker\0"
    "/sys/kernel/tracing/trace_marker\0"
    "/system/framework/framework-res.apk\0"
    "/dev/urandom\0"
    "/dev/ion\0"
    "/dev/dri/renderD129\0"
    "/dev/stune/foreground/tasks\0"
    "/dev/blkio/tasks\0"
    "/metadata/aconfig/maps/system.package.map\0"
    "/metadata/aconfig/maps/system.flag.map\0"
    "/metadata/aconfig/boot/system.val\0";

static constexpr size_t kFdTargetMax = 256;

static bool is_allowed_fd_target(const char *target) {
    for (const char *allowed = kAllowedFdTargets; *allowed; allowed += strlen(allowed) + 1) {
        if (strcmp(target, allowed) == 0) return true;
    }
    return false;
}

// Bionic fdsan (API 29+, weak so older releases load us): a close() of a descriptor a FILE or
// unique_fd still owns warns or aborts, by the process's level. bionic's fork() switches it off in
// the child, which suits fork_pre and sanitize_fds: every descriptor they close is a stray. Zygote
// puts the level back after its own fork(), but reads it after ours, when it is off already. So the
// level is read before our fork and set again once sanitize_fds is done; without that every app
// ran with fdsan off, which an app can see.
extern "C" [[gnu::weak]] int android_fdsan_get_error_level();
extern "C" [[gnu::weak]] int android_fdsan_set_error_level(int new_level);
static int g_fdsan_level = 0;

// The descriptor table to walk in an app child. /proc/self/fd is the process-level entry: the
// first open creates its procfs inode, whose times then date from this fork, before the app ran
// any code. debug_bisect F walks the main thread's own /proc/self/task/<tid>/fd instead (the same
// table), which leaves the process-level inode untouched.
static int open_fd_dir() {
    if (debug_bisect(fwd_config::kBisectFdTask)) {
        char path[48];
        snprintf(path, sizeof(path), "/proc/self/task/%ld/fd", static_cast<long>(gettid()));
        int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    return open("/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

void ZygiskContext::sanitize_fds() {
    if (!is_child()) {
        return;
    }

    if (can_exempt_fd() && !exempted_fds.empty()) {
        auto update_fd_array = [&](int old_len) -> jintArray {
            jintArray array = env->NewIntArray(static_cast<int>(old_len + exempted_fds.size()));
            if (array == nullptr) return nullptr;

            env->SetIntArrayRegion(array, old_len, static_cast<int>(exempted_fds.size()),
                                   exempted_fds.data());
            for (int fd : exempted_fds) {
                if (fd >= 0 && static_cast<size_t>(fd) < allowed_fds.size()) {
                    allowed_fds[fd] = true;
                }
            }
            *args.app->fds_to_ignore = array;
            return array;
        };

        if (jintArray fdsToIgnore = *args.app->fds_to_ignore) {
            int *arr = env->GetIntArrayElements(fdsToIgnore, nullptr);
            // Out of memory, exception pending: let the platform fail the fork, not a SIGSEGV here.
            if (arr == nullptr) return;
            int len = env->GetArrayLength(fdsToIgnore);
            for (int i = 0; i < len; ++i) {
                int fd = arr[i];
                if (fd >= 0 && static_cast<size_t>(fd) < allowed_fds.size()) {
                    allowed_fds[fd] = true;
                }
            }
            if (jintArray newFdList = update_fd_array(len)) {
                env->SetIntArrayRegion(newFdList, 0, len, arr);
            }
            env->ReleaseIntArrayElements(fdsToIgnore, arr, JNI_ABORT);
        } else {
            update_fd_array(0);
        }
    }

    // Close all forbidden fds using direct syscall
    int fd_dir = open_fd_dir();
    if (fd_dir >= 0) {
        char buf[4096];
        int nread;
        [[maybe_unused]] int closed = 0, kept = 0;
        while ((nread = syscall(__NR_getdents64, fd_dir, buf, sizeof(buf))) > 0) {
            for (int bpos = 0; bpos < nread;) {
                auto d = reinterpret_cast<struct linux_dirent64*>(buf + bpos);
                if (d->d_name[0] >= '0' && d->d_name[0] <= '9') {
                    int fd = fast_atoi(d->d_name);
                    if (fd >= 0 && fd != fd_dir && (static_cast<size_t>(fd) >= allowed_fds.size() || !allowed_fds[fd])) {
                        char target[kFdTargetMax] = "<unreadable>";
                        if (ssize_t len = readlinkat(fd_dir, d->d_name, target, sizeof(target) - 1); len >= 0) {
                            target[len] = '\0';
                        }
                        if (is_allowed_fd_target(target)) {
                            LOGD("keeping fd %d, opened after snapshot: %s", fd, target);
                            ++kept;
                        } else {
                            LOGD("closing fd %d: %s", fd, target);
                            close(fd);
                            ++closed;
                        }
                    }
                }
                bpos += d->d_reclen;
            }
        }
        close(fd_dir);
        LOGD("sanitized fds of [%s]: %d closed, %d kept", process ? process : "system_server", closed, kept);
    }
    if (android_fdsan_set_error_level != nullptr) android_fdsan_set_error_level(g_fdsan_level);
}

bool ZygiskContext::exempt_fd(int fd) {
    if ((flags & POST_SPECIALIZE) || (flags & SKIP_CLOSE_LOG_PIPE)) return true;
    if (!can_exempt_fd()) return false;
    exempted_fds.push_back(fd);
    LOGV("exempt fd %d", fd);
    return true;
}

bool ZygiskContext::can_exempt_fd() const {
    return (flags & APP_FORK_AND_SPECIALIZE) && args.app->fds_to_ignore;
}

static int sigmask(int how, int signum) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, signum);
    return sigprocmask(how, &set, nullptr);
}

void ZygiskContext::fork_pre() {
    // Do our own fork before loading any 3rd party code
    // First block SIGCHLD, unblock after original fork is done
    sigmask(SIG_BLOCK, SIGCHLD);
    fork_attempted = true;
    const bool yuki_fork = zn::hook::prepareFork();
    if (android_fdsan_get_error_level != nullptr) g_fdsan_level = android_fdsan_get_error_level();
    pid = old_fork();
    const int saved_errno = errno;
    if (yuki_fork) {
        if (pid == 0) {
            zn::hook::afterForkChild();
        } else {
            zn::hook::afterForkParent();
        }
    }
    if (pid < 0) {
        fork_errno = saved_errno;
        errno = saved_errno;
        return;
    }
    child_process = (pid == 0);

    if (!is_child()) return;

    // Record all open fds using direct syscall to avoid heap allocations
    int fd_dir = open_fd_dir();
    if (fd_dir >= 0) {
        char buf[4096];
        int nread;
        while ((nread = syscall(__NR_getdents64, fd_dir, buf, sizeof(buf))) > 0) {
            for (int bpos = 0; bpos < nread;) {
                auto d = reinterpret_cast<struct linux_dirent64*>(buf + bpos);

                // Only parse if it starts with a number (valid FD)
                if (d->d_name[0] >= '0' && d->d_name[0] <= '9') {
                    int fd = fast_atoi(d->d_name);
                    if (fd >= 0 && static_cast<size_t>(fd) < allowed_fds.size()) {
                        allowed_fds[fd] = true;
                    } else if (fd > static_cast<int>(allowed_fds.size()) - 1 && fd < 65536) {
                        allowed_fds.resize(static_cast<size_t>(fd) + 1, false);
                        allowed_fds[fd] = true;
                    } else if (fd != fd_dir) {
                        close(fd);
                    }
                }
                bpos += d->d_reclen;
            }
        }
        if (static_cast<size_t>(fd_dir) < allowed_fds.size()) {
            allowed_fds[fd_dir] = false;
        }
        close(fd_dir);
    }
}

void ZygiskContext::fork_post() {
    // Unblock SIGCHLD in case the original method didn't
    sigmask(SIG_UNBLOCK, SIGCHLD);
}

/* Zygisksu changed: Load module fds */
void ZygiskContext::run_modules_pre(uid_t uid) {
    auto ms = zygiskd::ReadModules(uid);
    auto size = ms.size();
    // What each module did here and what it cost (µs); sent only when the daemon asked (see below).
    std::vector<uint8_t> results(size, ZKD_LOAD_LOADED);
    std::vector<uint32_t> costs(size, 0);
    auto now_us = [] {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return static_cast<uint32_t>(t.tv_sec * 1000000 + t.tv_nsec / 1000);
    };
    for (size_t i = 0; i < size; i++) {
        auto &m = ms[i];
        if (m.memfd < 0) {
            results[i] = ZKD_LOAD_SKIPPED;
            continue;
        }
        uint32_t t0 = now_us();
        bool via_system = false;
        void *handle = modloader::Dlopen(m.memfd, kZygiskModuleMemfdName, &via_system);
        if (!handle) {
            results[i] = ZKD_LOAD_DLOPEN_FAILED;
            continue;
        }
        // Record this memfd's dev:inode while the descriptor is still open: the mapping keeps
        // it in /proc/self/maps after the fd closes, so spoof_module_maps anonymizes exactly
        // this mapping by identity and the daemon's memfd name can be per-boot (zygiskd.c).
        if (g_hook != nullptr) {
            struct stat memfd_st{};
            if (fstat(m.memfd, &memfd_st) == 0)
                g_hook->module_map_identity.push_back(
                    {static_cast<dev_t>(memfd_st.st_dev), static_cast<ino_t>(memfd_st.st_ino)});
        }
        void *entry = modloader::Dlsym(handle, "zygisk_module_entry");
        if (!entry) {
            results[i] = ZKD_LOAD_NO_ENTRY;
            bool closed = modloader::Dlclose(handle);
            if (via_system) {
                extra_system_loaded++;
                if (closed) extra_system_unloaded++;
            }
            continue;
        }
        modules.emplace_back(i, handle, entry);
        costs[i] = now_us() - t0;
    }

    for (auto it = modules.begin(); it != modules.end();) {
        uint32_t t0 = now_us();
        size_t id = static_cast<size_t>(it->getId());
        it->onLoad(env);
        if (uint8_t why = it->verdict()) {
            if (it->getId() >= 0 && static_cast<size_t>(it->getId()) < results.size())
                results[static_cast<size_t>(it->getId())] = why;
            bool by_system = it->loadedBySystem();
            it->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            bool closed = it->tryUnload();
            if (by_system) {
                extra_system_loaded++;
                if (closed) extra_system_unloaded++;
            }
            it = modules.erase(it);
            continue;
        }
        if (flags & APP_SPECIALIZE) {
            it->preAppSpecialize(args.app);
        } else if (flags & SERVER_FORK_AND_SPECIALIZE) {
            it->preServerSpecialize(args.server);
        }
        if (id < size) costs[id] += now_us() - t0;
        ++it;
    }

    // Report once per daemon start or module refresh: the daemon sets the private flag
    // until a report arrives. system_server has no app flags of its own here, so it asks
    // (from the shared-memory cache). Besides that, one app start in 64 (by pid) reports on
    // its own to keep the per-module cost current; a daemon that did not ask takes it without
    // clearing its flag cache. pid & 63 == 1 never meets the launch sample (pid & 15 == 0),
    // so this round trip and its status write stay out of launch.status.
    if (size > 0) {
        const bool server = (flags & SERVER_FORK_AND_SPECIALIZE) != 0;
        const uint32_t want = server ? zygiskd::GetProcessFlags(1000) : info_flags;
        if ((want & PROCESS_WANT_MODULE_REPORT) || (!server && (getpid() & 63) == 1)) {
            std::vector<const char *> names(size);
            for (size_t i = 0; i < size; i++) names[i] = ms[i].name.c_str();
            // post*Specialize is not in the cost: it runs under the app uid, which the daemon refuses.
            zygiskd::ReportModuleLoads(server ? "system_server" : "app", names, results, costs);
        }
    }
}

void ZygiskContext::run_modules_post() {
    flags |= POST_SPECIALIZE;
#ifndef ZYGISK_DEBUG
    // From here the app process runs under the app's uid: nothing more goes to logcat.
    if (flags & APP_SPECIALIZE) kz_log_quiet = 1;
#endif

    size_t modules_unloaded = 0;
    for (const auto &m : modules) {
        if (flags & APP_SPECIALIZE) {
            m.postAppSpecialize(args.app);
        } else if (flags & SERVER_FORK_AND_SPECIALIZE) {
            m.postServerSpecialize(args.server);
        }
    }
#ifdef ZYGISK_DEBUG
    report_module_dir_fds(process);
#endif

    // Only modules that fell back to the system linker ended up in solist and
    // bumped g_module_load_counter; custom-linker modules leave no such trace,
    // so the scrub accounting must count only the system-loaded ones.
    size_t system_loaded = extra_system_loaded;
    size_t system_unloaded = extra_system_unloaded;
    for (const auto &m : modules) {
        if (m.loadedBySystem()) system_loaded++;
    }

    // Reverse: the allocator is LIFO, so releasing back to front hands the blocks back
    // in ascending order and leaves the allocation sequence monotonic.
    for (auto it = modules.rbegin(); it != modules.rend(); ++it) {
        bool by_system = it->loadedBySystem();
        if (it->tryUnload()) {
            modules_unloaded++;
            if (by_system) system_unloaded++;
        }
    }

    if (modules.size() > 0 || extra_system_loaded > 0) {
        LOGV("modules unloaded: %zu/%zu (system-loaded: %zu)", modules_unloaded, modules.size(),
             system_loaded);
        if (modules_unloaded > 0 || extra_system_unloaded > 0) clean_libc_trace();
        // kZygiskModuleMemfdName is also the solist name the system loader gives these
        // modules (DlopenMem). Custom-linker modules are not in solist, so only scrub when
        // something went through the system loader fallback.
        if (system_loaded > 0) {
            clean_linker_trace(kZygiskModuleMemfdName, system_loaded, system_unloaded, true);
        }
        if (g_hook != nullptr) {
            g_hook->should_spoof_maps =
                (flags & APP_SPECIALIZE) && (modules.size() - modules_unloaded) > 0;
        }
    }
}

// A child zygote (webview_zygote, app_zygote) runs ForkCommon() ->
// FileDescriptorTable::ReopenOrDetach() again on every fork it makes. If Clean detached the
// mount behind an fd it inherited from Zygote, each of those forks aborts with ENOENT, so such a
// child keeps its mounts instead (NyaZygisk 6db1ec7). Reads the thread's own mountinfo, like
// clean_module_mount_traces(), so the tgid-level procfs inode is never instantiated.
static bool child_zygote_has_conflicting_fd(uint32_t info_flags, const char *process) {
    constexpr uint32_t kKnownRoots =
        PROCESS_ROOT_IS_MAGISK | PROCESS_ROOT_IS_KSU | PROCESS_ROOT_IS_APATCH;
    if ((info_flags & kKnownRoots) == 0) return false;

    char proc_target[48];
    snprintf(proc_target, sizeof(proc_target), "self/task/%ld", static_cast<long>(gettid()));
    auto traces = check_zygote_traces(info_flags, 0, proc_target);
    if (traces.empty()) return false;

    int fd_dir = open("/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd_dir < 0) return false;

    bool conflict = false;
    char buf[4096];
    char target[PATH_MAX];
    long nread;
    while (!conflict && (nread = syscall(__NR_getdents64, fd_dir, buf, sizeof(buf))) > 0) {
        for (long bpos = 0; bpos < nread && !conflict;) {
            auto d = reinterpret_cast<struct linux_dirent64 *>(buf + bpos);
            bpos += d->d_reclen;
            if (d->d_name[0] < '0' || d->d_name[0] > '9') continue;
            const int fd = fast_atoi(d->d_name);
            if (fd == fd_dir) continue;
            ssize_t len = readlinkat(fd_dir, d->d_name, target, sizeof(target) - 1);
            // A link that filled the buffer may be truncated: never judge a cut path.
            if (len <= 0 || len >= static_cast<ssize_t>(sizeof(target) - 1)) continue;
            target[len] = '\0';
            const std::string fd_path(target, static_cast<size_t>(len));
            for (const auto &trace : traces) {
                if (zku_fd_under_trace(fd_path, trace.target)) {
                    LOGW("child zygote [%s] keeps its mounts: fd %d resides under %s",
                         process ? process : "unknown", fd, trace.target.c_str());
                    conflict = true;
                    break;
                }
            }
        }
    }
    close(fd_dir);
    return conflict;
}

void ZygiskContext::app_specialize_pre() {
    // K13: launch time, from here to the end of the module pre-callbacks (README "Launch time").
    timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uid_t uid = args.app->uid;
    const uid_t app_id = uid % 100000;
    bool is_isolated_aid =
        (app_id >= AID_ISOLATED_START && app_id <= AID_ISOLATED_END) ||
        (app_id >= 90000 && app_id < AID_ISOLATED_START);
    if (is_isolated_aid && args.app->app_data_dir) {
        const char *data_dir = nullptr;
        data_dir = env->GetStringUTFChars(args.app->app_data_dir, nullptr);
        if (data_dir != nullptr) {
            struct stat st;
            if (stat(data_dir, &st) != -1) {
                // Correct uid for isolated services / app-zygotes
                uid = st.st_uid;
            }
            LOGV("Found isolated/app-zygote process [uid:%d, data_dir:%s]", uid, data_dir);
            env->ReleaseStringUTFChars(args.app->app_data_dir, data_dir);
        }
    }

    // No probe connection first: with the daemon gone both calls fail closed (no flags, no modules).
    if (info_flags == 0 || uid != static_cast<uid_t>(args.app->uid)) {
        info_flags = zygiskd::GetProcessFlags(uid);
    }

    if ((info_flags & UNMOUNT_MASK) == UNMOUNT_MASK) {
        LOGV("[%s] is on the denylist", process);
        flags |= DO_REVERT_UNMOUNT;
    }

    // Treat the WebView app-zygote as if it were on the denylist so that the isolated
    // processes it forks share the same clean mount namespace as every other isolated
    // process. The app-zygote's sandboxed children inherit its namespace directly, so
    // routing it down the revert-unmount path is what keeps the mount view uniform
    // across all isolated processes.
    if (process != nullptr && strcmp(process, "webview_zygote") == 0) {
        flags |= DO_REVERT_UNMOUNT;
    }

    // A plain isolated process (99000..99999) has no app data dir to resolve its owner's uid,
    // so neither the DenyList, Magisk's root grants nor the exclusion list can name it: give it
    // the clean view like webview_zygote's children, never the Root namespace (NyaZygisk 8a8e7bc).
    if (is_isolated_aid && uid == static_cast<uid_t>(args.app->uid)) {
        flags |= DO_REVERT_UNMOUNT;
    }

    // User apps picked in the WebUI never load any module. The daemon only ever sets this
    // flag for regular app uids, so system_server and system apps are not affected.
    bool excluded = (info_flags & PROCESS_EXCLUDED) == PROCESS_EXCLUDED;
    if (excluded) {
        LOGV("[%s] is on the exclusion list, skip loading modules", process);
    }

    flags |= APP_SPECIALIZE;
    if (!excluded) {
        // No module is scoped to this app id (the daemon's skip map, checked against the scope
        // files now): the same empty list ReadModules would give, without asking. The flags and
        // the unmount decision above do not depend on it. Unsure in any way: ask, as before.
        const bool skipped = zygiskd::NoModuleFor(uid);
        if (!skipped) run_modules_pre(uid);
        // One app start in sixteen reports (pids are sequential enough to sample evenly), so
        // fifteen in sixteen make no extra connection. Still Zygote's root child here; after
        // specializing the app could not reach the daemon. Bit 31 marks a skipped start (only a
        // daemon that published the map, so one that knows the bit, can see it).
        if ((getpid() & 15) == 0) {
            timespec t1;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            zygiskd::ReportLaunchTime(static_cast<uint32_t>((t1.tv_sec - t0.tv_sec) * 1000000 +
                                                            (t1.tv_nsec - t0.tv_nsec) / 1000) |
                                      (skipped ? 1u << 31 : 0));
        }
    }

    // After run_modules_pre(), so a module setting FORCE_DENYLIST_UNMOUNT cannot put a child
    // zygote back on the Clean path when an fd it holds would ENOENT on its later forks
    // (NyaZygisk 6db1ec7). Leaf app processes never fork again and are not affected.
    const bool is_child_zygote =
        (process != nullptr && strcmp(process, "webview_zygote") == 0) ||
        (args.app->is_child_zygote != nullptr && *args.app->is_child_zygote);
    if (is_child_zygote && (flags & DO_REVERT_UNMOUNT) &&
        child_zygote_has_conflicting_fd(info_flags, process)) {
        flags &= ~DO_REVERT_UNMOUNT;
    }
}

void ZygiskContext::app_specialize_post() {
    run_modules_post();

    if ((info_flags & PROCESS_IS_MANAGER) == PROCESS_IS_MANAGER) {
        LOGI("current uid %d is manager!", args.app->uid);
        setenv("ZYGISK_ENABLED", "1", 1);
    }

    // Cleanups
    env->ReleaseStringUTFChars(args.app->nice_name, process);
}

void ZygiskContext::server_specialize_pre() {
    run_modules_pre(1000);
    zygiskd::SystemServerStarted();
}

void ZygiskContext::server_specialize_post() { run_modules_post(); }

// -----------------------------------------------------------------

void ZygiskContext::nativeSpecializeAppProcess_pre() {
    child_process = true;
    process = env->GetStringUTFChars(args.app->nice_name, nullptr);
    LOGV("pre specialize [%s]", process);
    take_config_snapshot(/*for_child=*/false);
    g_hook->anonymous_memory_enabled = config_anonymous_memory();
    zn::initHookEngine();
    // App specialize does not check FD
    flags |= SKIP_CLOSE_LOG_PIPE;
    // USAP and app-zygote children are forked without nativeForkAndSpecialize_pre: a daemon
    // restarted since then has new memory (flags, skip map). Unmapped again in _post.
    zygiskd::ShmRevalidate();
    // A USAP whose Zygote never cached the mount namespaces asks for them here, from the
    // parent Zygote rather than this process, so the daemon never reads this app's
    // /proc/<pid>/mountinfo and its inode ctime stays as it was (NyaZygisk 8a8e7bc).
    if (!g_hook->mount_ns_cached) {
        const pid_t ppid = getppid();
        if (ppid > 1 && zygiskd::CacheMountNamespace(ppid)) g_hook->mount_ns_cached = true;
    }
    app_specialize_pre();
}

void ZygiskContext::nativeSpecializeAppProcess_post() {
    LOGV("post specialize [%s]", process);
    zygiskd::UnmapSharedMemory();
    app_specialize_post();
}

void ZygiskContext::nativeForkSystemServer_pre() {
    LOGV("pre forkSystemServer");
    take_config_snapshot(/*for_child=*/true);
    g_hook->anonymous_memory_enabled = config_snapshot_anonymous_memory();
    flags |= SERVER_FORK_AND_SPECIALIZE;

    for (auto &map : g_hook->cached_map_infos) {
        if (map.dev == 0 && map.inode == 0 && map.offset == 0 && map.is_private &&
            map.path == "[anon:stack_and_tls:main]") {
            if ((map.perms & PROT_READ) == 0) {
                LOGV("Skipping non-readable stack map at %p", reinterpret_cast<void *>(map.start));
                continue;
            }
            auto search_from = reinterpret_cast<char *>(map.start);
            auto search_to = reinterpret_cast<char *>(map.end);
            spoof_zygote_fossil(search_from, search_to, "ref_profiles");
            break;
        }
    }

    fork_pre();
    if (is_child() && !g_hook->mount_ns_cached) {
        g_hook->mount_ns_cached = zygiskd::CacheMountNamespace(getpid());
    }
    if (is_child()) server_specialize_pre();
    sanitize_fds();
}

void ZygiskContext::nativeForkSystemServer_post() {
    if (is_child()) {
        LOGV("post forkSystemServer");
        zygiskd::UnmapSharedMemory();
        server_specialize_post();
    }
    fork_post();
}

bool abort_zygote_unmount(const std::vector<mount_info> &traces) {
    if (traces.empty()) {
        LOGV("abort unmounting zygote with an empty trace list");
        return true;
    }

    return std::any_of(traces.begin(), traces.end(), [&](const mount_info &trace) {
        const char *why = zygote_keeps_mount(trace.target, trace.vfs_options);
        if (why) LOGV("abort unmounting zygote: %s (%s)", why, trace.target.c_str());
        return why != nullptr;
    });
}

void ZygiskContext::nativeForkAndSpecialize_pre() {
    process = env->GetStringUTFChars(args.app->nice_name, nullptr);
    LOGV("pre forkAndSpecialize [%s]", process);
    take_config_snapshot(/*for_child=*/true);
    g_hook->anonymous_memory_enabled = config_snapshot_anonymous_memory();
    flags |= APP_FORK_AND_SPECIALIZE;
    // A restarted daemon has new shared memory: read its flags and skip map, not the old one's.
    zygiskd::ShmRevalidate();
    // A Zygote injected after system_server started never forks it, so it caches the mount
    // namespaces here, once (NyaZygisk 8a8e7bc); still root, which the daemon requires.
    if (!g_hook->mount_ns_cached) g_hook->mount_ns_cached = zygiskd::CacheMountNamespace(getpid());

    if (!g_hook->kernel_hiding && g_hook->zygote_unmounted_times < 5 &&
        g_hook->zygote_traces.size() == 0) {
        info_flags = zygiskd::GetProcessFlags(args.app->uid);
    }
    // KernelSU + SUSFS unmounts module traces in each app at setuid, so Zygote's own mount
    // namespace is not scanned or unmounted; the daemon decides this once per boot.
    if (!g_hook->kernel_hiding && (info_flags & PROCESS_KERNEL_HIDING)) {
        g_hook->kernel_hiding = true;
        LOGI("kernel-level hiding (KernelSU + SUSFS) owns per-app unmounting");
    }

    if (!g_hook->kernel_hiding && g_hook->zygote_unmounted_times < 5 &&
        g_hook->zygote_traces.size() == 0) {
        g_hook->zygote_traces = check_zygote_traces(info_flags, g_hook->zygote_unmounted_times);

        if (!abort_zygote_unmount(g_hook->zygote_traces)) {
            auto removal_predicate = [](const mount_info &trace) {
                LOGV("unmounting %s (mnt_id: %u)", trace.target.c_str(), trace.id);
                if (umount2(trace.target.c_str(), MNT_DETACH) == 0) {
                    return true;  // Success: Mark for removal.
                } else {
                    LOGE("failed to unmount %s: %s", trace.target.c_str(), strerror(errno));
                    return false;  // Failure: Keep this trace in the vector.
                }
            };

            auto new_end = std::remove_if(g_hook->zygote_traces.begin(),
                                          g_hook->zygote_traces.end(), removal_predicate);

            g_hook->zygote_traces.erase(new_end, g_hook->zygote_traces.end());
            g_hook->zygote_unmounted_times += 1;
        }
    }

    fork_pre();
    if (is_child()) {
        app_specialize_pre();
    }

    sanitize_fds();
}

void ZygiskContext::nativeForkAndSpecialize_post() {
    if (is_child()) {
        LOGV("post forkAndSpecialize [%s]", process);
        zygiskd::UnmapSharedMemory();
        app_specialize_post();
    }
    fork_post();
}

// -----------------------------------------------------------------

bool ZygiskContext::update_mount_namespace(zygiskd::MountNamespace namespace_type) {
    const char *type_str = (namespace_type == zygiskd::MountNamespace::Clean ? "Clean" : "Root");
    LOGV("updating mount namespace to type %s", type_str);

    int ns_fd = zygiskd::UpdateMountNamespace(namespace_type);

    // Check for failure (Not cached or error)
    if (ns_fd < 0) {
        LOGW("mount namespace [%s] not available/cached", type_str);
        return false;
    }

    // Apply the namespace
    // setns works directly with the FD received from the socket.
    int ret = setns(ns_fd, CLONE_NEWNS);
    if (ret != 0) {
        PLOGE("setns failed for type %s", type_str);
        close(ns_fd);
        return false;
    }

    close(ns_fd);
    return true;
}

bool ZygiskContext::clean_module_mount_traces() {
    constexpr uint32_t kKnownRoots =
        PROCESS_ROOT_IS_MAGISK | PROCESS_ROOT_IS_KSU | PROCESS_ROOT_IS_APATCH;
    // Without a known root implementation module mounts cannot be told from system ones.
    if (g_ctx == nullptr || (g_ctx->info_flags & kKnownRoots) == 0) return false;
    // The thread's own entry (/proc/self/task/<tid>/mountinfo), not /proc/self/mountinfo: the
    // tgid-level procfs inode is never instantiated, so its ctime stays as it was. Unlike
    // /proc/thread-self this also exists before Linux 3.17 (NyaZygisk 8a8e7bc).
    char proc_target[48];
    snprintf(proc_target, sizeof(proc_target), "self/task/%ld", static_cast<long>(gettid()));
    auto traces = check_zygote_traces(g_ctx->info_flags, 0, proc_target);
    if (traces.empty()) return false;
    // unshare() keeps MS_SHARED peer groups and Android makes the tree slave only after it
    // returns: without this a detach here would propagate back to zygote's namespace.
    if (mount(nullptr, "/", nullptr, MS_SLAVE | MS_REC, nullptr) != 0) {
        PLOGE("late mount cleanup: mount(/, MS_SLAVE|MS_REC)");
        return false;
    }
    size_t removed = 0;
    for (const auto& trace : traces) {
        if (umount2(trace.target.c_str(), MNT_DETACH) == 0) {
            ++removed;
        } else {
            LOGV("late mount cleanup: %s: %s", trace.target.c_str(), strerror(errno));
        }
    }
    LOGV("late mount cleanup: removed %zu/%zu", removed, traces.size());
    return removed > 0;
}
