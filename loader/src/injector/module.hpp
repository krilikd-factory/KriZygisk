#pragma once

#include <regex.h>

#include <bitset>
#include <cstddef>
#include <list>
#include <span>
#include <vector>

#include "api.hpp"
#include "daemon.hpp"
#include "lsplt.hpp"
#include "zygisk.hpp"
#include "zkd_module_verdict.h"

struct ZygiskContext;
struct HookContext;
struct ZygiskModule;

struct AppSpecializeArgs_v1;
using AppSpecializeArgs_v2 = AppSpecializeArgs_v1;
struct AppSpecializeArgs_v3;
using AppSpecializeArgs_v4 = AppSpecializeArgs_v3;
struct AppSpecializeArgs_v5;

struct module_abi_v1;
using module_abi_v2 = module_abi_v1;
using module_abi_v3 = module_abi_v1;
using module_abi_v4 = module_abi_v1;
using module_abi_v5 = module_abi_v1;

struct api_abi_v1;
struct api_abi_v2;
using api_abi_v3 = api_abi_v2;
struct api_abi_v4;
using api_abi_v5 = api_abi_v4;

union ApiTable;

struct AppSpecializeArgs_v3 {
    jint &uid;
    jint &gid;
    jintArray &gids;
    jint &runtime_flags;
    jobjectArray &rlimits;
    jint &mount_external;
    jstring &se_info;
    jstring &nice_name;
    jstring &instruction_set;
    jstring &app_data_dir;

    // Public layout (zygisk::AppSpecializeArgs, API v3-v5) from here on: modules receive this
    // struct as is, so no private field may sit between these. fds_to_close lives in v5 below.
    jintArray *fds_to_ignore = nullptr;
    jboolean *is_child_zygote = nullptr;
    jboolean *is_top_app = nullptr;
    jobjectArray *pkg_data_info_list = nullptr;
    jobjectArray *whitelisted_data_info_list = nullptr;
    jboolean *mount_data_dirs = nullptr;
    jboolean *mount_storage_dirs = nullptr;

    AppSpecializeArgs_v3(jint &uid, jint &gid, jintArray &gids, jint &runtime_flags,
                         jobjectArray &rlimits, jint &mount_external, jstring &se_info,
                         jstring &nice_name, jstring &instruction_set, jstring &app_data_dir)
        : uid(uid),
          gid(gid),
          gids(gids),
          runtime_flags(runtime_flags),
          rlimits(rlimits),
          mount_external(mount_external),
          se_info(se_info),
          nice_name(nice_name),
          instruction_set(instruction_set),
          app_data_dir(app_data_dir) {}
};

struct AppSpecializeArgs_v5 : public AppSpecializeArgs_v3 {
    jboolean *mount_sysprop_overrides = nullptr;
    // Private to the loader, after every public field: a module reading the public struct never
    // sees it. (It used to sit before fds_to_ignore and shifted every optional field by one slot:
    // modules read is_child_zygote as is_top_app, and so on.)
    jintArray *fds_to_close = nullptr;

    AppSpecializeArgs_v5(jint &uid, jint &gid, jintArray &gids, jint &runtime_flags,
                         jobjectArray &rlimits, jint &mount_external, jstring &se_info,
                         jstring &nice_name, jstring &instruction_set, jstring &app_data_dir)
        : AppSpecializeArgs_v3(uid, gid, gids, runtime_flags, rlimits, mount_external, se_info,
                               nice_name, instruction_set, app_data_dir) {}
};

// The struct handed to API v3-v5 modules must match the public layout field by field.
#define KZ_SAME_SLOT(f) \
    static_assert(offsetof(AppSpecializeArgs_v5, f) == offsetof(zygisk::AppSpecializeArgs, f), \
                  "AppSpecializeArgs_v5::" #f " is not where modules read it")
KZ_SAME_SLOT(uid); KZ_SAME_SLOT(gid); KZ_SAME_SLOT(gids); KZ_SAME_SLOT(runtime_flags);
KZ_SAME_SLOT(rlimits); KZ_SAME_SLOT(mount_external); KZ_SAME_SLOT(se_info); KZ_SAME_SLOT(nice_name);
KZ_SAME_SLOT(instruction_set); KZ_SAME_SLOT(app_data_dir); KZ_SAME_SLOT(fds_to_ignore);
KZ_SAME_SLOT(is_child_zygote); KZ_SAME_SLOT(is_top_app); KZ_SAME_SLOT(pkg_data_info_list);
KZ_SAME_SLOT(whitelisted_data_info_list); KZ_SAME_SLOT(mount_data_dirs);
KZ_SAME_SLOT(mount_storage_dirs); KZ_SAME_SLOT(mount_sysprop_overrides);
static_assert(offsetof(AppSpecializeArgs_v5, fds_to_close) >= sizeof(zygisk::AppSpecializeArgs),
              "loader-private fields must follow the public ones");
#undef KZ_SAME_SLOT

struct AppSpecializeArgs_v1 {
    jint &uid;
    jint &gid;
    jintArray &gids;
    jint &runtime_flags;
    jint &mount_external;
    jstring &se_info;
    jstring &nice_name;
    jstring &instruction_set;
    jstring &app_data_dir;

    jboolean *const is_child_zygote;
    jboolean *const is_top_app;
    jobjectArray *const pkg_data_info_list;
    jobjectArray *const whitelisted_data_info_list;
    jboolean *const mount_data_dirs;
    jboolean *const mount_storage_dirs;

    AppSpecializeArgs_v1(const AppSpecializeArgs_v5 *a)
        : uid(a->uid),
          gid(a->gid),
          gids(a->gids),
          runtime_flags(a->runtime_flags),
          mount_external(a->mount_external),
          se_info(a->se_info),
          nice_name(a->nice_name),
          instruction_set(a->instruction_set),
          app_data_dir(a->app_data_dir),
          is_child_zygote(a->is_child_zygote),
          is_top_app(a->is_top_app),
          pkg_data_info_list(a->pkg_data_info_list),
          whitelisted_data_info_list(a->whitelisted_data_info_list),
          mount_data_dirs(a->mount_data_dirs),
          mount_storage_dirs(a->mount_storage_dirs) {}
};

struct ServerSpecializeArgs_v1 {
    jint &uid;
    jint &gid;
    jintArray &gids;
    jint &runtime_flags;
    jlong &permitted_capabilities;
    jlong &effective_capabilities;

    ServerSpecializeArgs_v1(jint &uid, jint &gid, jintArray &gids, jint &runtime_flags,
                            jlong &permitted_capabilities, jlong &effective_capabilities)
        : uid(uid),
          gid(gid),
          gids(gids),
          runtime_flags(runtime_flags),
          permitted_capabilities(permitted_capabilities),
          effective_capabilities(effective_capabilities) {}
};

enum : uint32_t {
    PROCESS_GRANTED_ROOT = zygisk::StateFlag::PROCESS_GRANTED_ROOT,
    PROCESS_ON_DENYLIST = zygisk::StateFlag::PROCESS_ON_DENYLIST,

    // Set by zygiskd when the kernel (KernelSU + SUSFS, e.g. KRILIKD) owns per-app unmounting:
    // Zygote's mount namespace is left alone.
    PROCESS_KERNEL_HIDING = (1u << 25),
    // ...and this app is one the kernel unmounts itself at setuid: no clean-namespace switch.
    PROCESS_KERNEL_UNMOUNTS = (1u << 24),
    // The daemon wants this process to report what each module did (once per start/refresh).
    PROCESS_WANT_MODULE_REPORT = (1u << 23),
    PROCESS_EXCLUDED = (1u << 26),
    PROCESS_IS_MANAGER = (1u << 27),
    PROCESS_ROOT_IS_APATCH = (1u << 28),
    PROCESS_ROOT_IS_KSU = (1u << 29),
    PROCESS_ROOT_IS_MAGISK = (1u << 30),

    PRIVATE_MASK = (PROCESS_WANT_MODULE_REPORT | PROCESS_KERNEL_UNMOUNTS | PROCESS_KERNEL_HIDING | PROCESS_EXCLUDED | PROCESS_IS_MANAGER | PROCESS_ROOT_IS_APATCH |
                    PROCESS_ROOT_IS_KSU | PROCESS_ROOT_IS_MAGISK),
    UNMOUNT_MASK = PROCESS_ON_DENYLIST
};

struct api_abi_base {
    ZygiskModule *impl;
    bool (*registerModule)(ApiTable *, long *);
};

struct api_abi_v1 : public api_abi_base {
    /* 0 */ void (*hookJniNativeMethods)(JNIEnv *, const char *, JNINativeMethod *, int);
    /* 1 */ void (*pltHookRegister)(const char *, const char *, void *, void **);
    /* 2 */ void (*pltHookExclude)(const char *, const char *);
    /* 3 */ bool (*pltHookCommit)();
    /* 4 */ int (*connectCompanion)(ZygiskModule *);
    /* 5 */ void (*setOption)(ZygiskModule *, zygisk::Option);
};

struct api_abi_v2 : public api_abi_v1 {
    /* 6 */ int (*getModuleDir)(ZygiskModule *);
    /* 7 */ uint32_t (*getFlags)(ZygiskModule *);
};

struct api_abi_v4 : public api_abi_base {
    /* 0 */ void (*hookJniNativeMethods)(JNIEnv *, const char *, JNINativeMethod *, int);
    /* 1 */ void (*pltHookRegister)(dev_t, ino_t, const char *, void *, void **);
    /* 2 */ bool (*exemptFd)(int);
    /* 3 */ bool (*pltHookCommit)();
    /* 4 */ int (*connectCompanion)(ZygiskModule *);
    /* 5 */ void (*setOption)(ZygiskModule *, zygisk::Option);
    /* 6 */ int (*getModuleDir)(ZygiskModule *);
    /* 7 */ uint32_t (*getFlags)(ZygiskModule *);
};

union ApiTable {
    api_abi_base base;
    api_abi_v1 v1;
    api_abi_v2 v2;
    api_abi_v4 v4;
};

struct ZygiskModule {
    void onLoad(void *env) { guarded("zygisk_module_entry", entry.fn, &api, env); }

    void preAppSpecialize(AppSpecializeArgs_v5 *args) const;
    void postAppSpecialize(const AppSpecializeArgs_v5 *args) const;
    void preServerSpecialize(ServerSpecializeArgs_v1 *args) const;
    void postServerSpecialize(const ServerSpecializeArgs_v1 *args) const;

    // 0 if the module registered completely, else why not (zkd_module_verdict.h).
    uint8_t verdict() const;
    int connectCompanion() const;
    int getModuleDir() const;
    void setOption(zygisk::Option opt);
    static uint32_t getFlags();
    bool tryUnload() const;
    // True if this module was loaded by the system linker (fallback path) and
    // therefore left a trace in solist that must be scrubbed.
    bool loadedBySystem() const;
    void clearApi() { memset(&api, 0, sizeof(api)); }
    int getId() const { return id; }

    ZygiskModule(int id, void *handle, void *entry);

    static bool RegisterModuleImpl(ApiTable *api, long *module);

private:
    // Calls one module callback behind the exception boundary (module_boundary.hpp).
    void guarded(const char *what, void (*fn)(void *, void *), void *a, const void *b) const;

    const int id;
    bool unload = false;
    // A C++ exception escaped one of its callbacks: no more callbacks and never unloaded, since
    // hooks it set up may still point into it.
    mutable bool threw = false;
    // registerModule was called with an API version this loader does not have.
    bool api_refused = false;

    void *const handle;
    union {
        void *const ptr;
        void (*const fn)(void *, void *);
    } entry;

    ApiTable api;

    union {
        long *api_version;
        module_abi_v1 *v1;
    } mod;
};

extern ZygiskContext *g_ctx;
extern HookContext *g_hook;
extern int (*old_fork)(void);

enum : uint32_t {
    POST_SPECIALIZE = (1u << 0),
    APP_FORK_AND_SPECIALIZE = (1u << 1),
    APP_SPECIALIZE = (1u << 2),
    SERVER_FORK_AND_SPECIALIZE = (1u << 3),
    DO_REVERT_UNMOUNT = (1u << 4),
    SKIP_CLOSE_LOG_PIPE = (1u << 5),
    MOUNT_NS_UPDATED = (1u << 6),
};

#define DCL_PRE_POST(name)                                                                         \
    void name##_pre();                                                                             \
    void name##_post();

struct ZygiskContext {
    JNIEnv *env;
    union {
        void *ptr;
        AppSpecializeArgs_v5 *app;
        ServerSpecializeArgs_v1 *server;
    } args;

    const char *process;
    std::list<ZygiskModule> modules;

    pid_t pid;
    bool child_process;
    bool fork_attempted;
    int fork_errno;
    uint32_t flags;
    uint32_t info_flags;
    size_t extra_system_loaded = 0;
    size_t extra_system_unloaded = 0;
    std::vector<bool> allowed_fds;
    std::vector<int> exempted_fds;

    struct RegisterInfo {
        regex_t regex;
        std::string symbol;
        void *callback;
        void **backup;
    };

    struct IgnoreInfo {
        regex_t regex;
        std::string symbol;
    };

    pthread_mutex_t hook_info_lock;
    std::vector<RegisterInfo> register_info;
    std::vector<IgnoreInfo> ignore_info;

    ZygiskContext(JNIEnv *env, void *args);
    ~ZygiskContext();

    void run_modules_pre(uid_t uid);
    void run_modules_post();
    DCL_PRE_POST(fork)
    DCL_PRE_POST(app_specialize)
    DCL_PRE_POST(server_specialize)
    DCL_PRE_POST(nativeForkAndSpecialize)
    DCL_PRE_POST(nativeSpecializeAppProcess)
    DCL_PRE_POST(nativeForkSystemServer)

    void sanitize_fds();
    bool exempt_fd(int fd);
    bool can_exempt_fd() const;
    bool is_child() const { return child_process; }

    // Compatibility shim
    void plt_hook_register(const char *regex, const char *symbol, void *fn, void **backup);
    void plt_hook_exclude(const char *regex, const char *symbol);
    void plt_hook_process_regex(const std::vector<lsplt::MapInfo> &maps);

    bool plt_hook_commit();

    static bool update_mount_namespace(zygiskd::MountNamespace namespace_type);
    static bool clean_module_mount_traces();
};

std::vector<lsplt::MapInfo> scan_map_infos();

#undef DCL_PRE_POST

using JNIMethods = std::span<JNINativeMethod>;

struct HookContext {
#include "jni_hooks.hpp"

    // std::array<JNINativeMethod> zygote_methods
    void *start_addr = nullptr;
    size_t block_size = 0;
    bool should_spoof_maps = false;
    bool anonymous_memory_enabled = false;
    bool should_unmap = false;
    // This process is to be cleaned up at its first VM thread. Apart from should_unmap ("and
    // munmap is safe"), which a failed restore clears without skipping the rest of the cleanup.
    bool teardown = false;
    // The Zygote natives could not be put back: they still point here, so this object stays.
    bool natives_stuck = false;
    bool linker_trace_cleaned = false;
    bool skip_hooking_unloader = false;
    size_t zygote_unmounted_times = 0;
    // The daemon has confirmed both mount namespaces for this Zygote (CacheMountNamespace).
    bool mount_ns_cached = false;
    // The kernel owns per-app unmounting (PROCESS_KERNEL_HIDING seen): Zygote is left as is.
    bool kernel_hiding = false;
    std::vector<lsplt::MapInfo> cached_map_infos = {};
    uint8_t map_scans_left = 2; // full rescans still to come before the cache is trimmed
    std::vector<std::tuple<dev_t, ino_t, const char *, void **>> plt_backup;
    std::vector<mount_info> zygote_traces;
    // dev:inode of each module memfd (or unlinked fallback file) this process loaded, captured
    // while the descriptor was open in run_modules_pre. spoof_module_maps anonymizes exactly
    // these mappings by identity, so the daemon's memfd name need not be a fixed, public string.
    std::vector<MapIdentity> module_map_identity;

    HookContext(void *start_addr, size_t block_size);

    bool hook_plt();
    void hook_unloader();
    void restore_plt_hook();
    void hook_zygote_jni();
    void restore_zygote_hook(JNIEnv *env);
    void hook_jni_methods(JNIEnv *env, const char *clz, JNIMethods methods);

private:
    void register_hook(dev_t dev, ino_t inode, const char *symbol, void *new_func, void **old_func);
};
