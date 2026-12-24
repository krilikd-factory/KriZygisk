// Client side of the zygiskd protocol (C API). daemon.hpp wraps it for C++ callers.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__LP64__)
#define ZKD_CP_SOCKET_NAME "/cp64.sock"
#else
#define ZKD_CP_SOCKET_NAME "/cp32.sock"
#endif

/// Request codes; the order is the daemon's `DaemonSocketAction`.
enum zkd_action {
    ZKD_PING_HEARTBEAT,
    ZKD_GET_PROCESS_FLAGS,
    ZKD_CACHE_MOUNT_NAMESPACE,
    ZKD_UPDATE_MOUNT_NAMESPACE,
    ZKD_READ_MODULES,
    ZKD_REQUEST_COMPANION_SOCKET,
    ZKD_GET_MODULE_DIR,
    ZKD_ZYGOTE_RESTART,
    ZKD_SYSTEM_SERVER_STARTED,
    ZKD_GET_SHARED_MEMORY_FD,
    ZKD_REQUEST_ZN_COMPANION_SOCKET,
    ZKD_GET_ZN_PLAN,
    ZKD_REPORT_ZN_MODULE,
    ZKD_REFRESH_MODULES,
    ZKD_REGISTER_ZN_COMPANION_BROKER,
    ZKD_REPORT_MODULE_LOADS,
    ZKD_REPORT_LAUNCH_TIME,
    ZKD_READ_MODULES_UID,
    ZKD_REPORT_MODULE_LOADS2,
    ZKD_GET_ZN_FILE_PLAN,
};

/// Per-module result codes for zkd_report_module_loads (zd.h LOAD_*). 5-7 name why a module was
/// refused (zkd_module_verdict.h); 4 now means a C++ exception escaped its entry (v3.9).
enum zkd_load_result {
    ZKD_LOAD_LOADED = 1,
    ZKD_LOAD_DLOPEN_FAILED = 2,
    ZKD_LOAD_NO_ENTRY = 3,
    ZKD_LOAD_REJECTED = 4,
    ZKD_LOAD_REJECTED_API = 5,
    ZKD_LOAD_REJECTED_UNREGISTERED = 6,
    ZKD_LOAD_REJECTED_INCOMPLETE = 7,
    ZKD_LOAD_SKIPPED = 8,
};

enum zkd_mount_namespace { ZKD_NS_CLEAN, ZKD_NS_ROOT };

/// A Zygisk module: its name and a memfd with the library, -1 if not served to this uid. `name` is malloc'd.
struct zkd_module {
    char *name;
    int memfd;
};

/// A ZN module planned for this process. `lib_path` is malloc'd.
struct zkd_zn_plan_entry {
    char *lib_path;
    bool companion;
    int lib_fd;
};

/// Sets the daemon's work directory. Stored XOR-folded, never as plaintext: the injected
/// library lives in zygote and is inherited by every forked app, so a resident plaintext
/// copy of "/data/..." would be a trivial memory-scan fingerprint.
void zkd_init(const char *path);

/// Decodes the work directory into the caller's buffer (NUL-terminated, truncated to `cap`)
/// and returns its length. The caller should wipe `out` after use. "" before zkd_init.
size_t zkd_tmp_path_copy(char *out, size_t cap);

/// Length of the work directory set by zkd_init, without decoding it (0 before zkd_init).
size_t zkd_tmp_path_len(void);

/// Connects to the daemon's socket. `retry` 1 tries once; a higher value waits for a daemon that
/// has not bound yet, up to `retry` - 1 seconds in steps that grow from 10 to 250 ms. Returns a
/// CLOEXEC socket with 3 s I/O timeouts, or -1.
int zkd_connect(uint8_t retry);

bool zkd_ping_heartbeat(void);

/// Process flags for `uid`: from the daemon's shared-memory cache when it holds a consistent
/// entry, otherwise asked over the socket. 0 on failure.
uint32_t zkd_get_process_flags(uid_t uid);

/// true once the daemon answered that both snapshots (Root, then Clean) are cached.
bool zkd_cache_mount_namespace(pid_t pid);

/// A descriptor of the cached namespace, or -1.
int zkd_update_mount_namespace(enum zkd_mount_namespace type);

/// Reads the module list into a malloc'd array (`*out`, NULL when empty). Returns the count.
/// Every module is listed (its index names it for companions); one disabled or out of scope
/// for `uid` has memfd -1. Stops at the first descriptor that does not arrive. Free with zkd_free_modules.
size_t zkd_read_modules(uint32_t uid, struct zkd_module **out);
void zkd_free_modules(struct zkd_module *mods, size_t count, bool close_fds);

int zkd_connect_companion(size_t index);
int zkd_connect_zn_companion(const char *lib_path, size_t len);
bool zkd_register_zn_companion_broker(const char *lib_path, size_t len, int broker_fd);
int zkd_connect_zn_companion_via_broker(int broker_fd);

/// Reads this process's ZN plan into a malloc'd array (`*out`, NULL when empty). Entries whose
/// descriptor does not arrive are skipped. Free with zkd_free_zn_plan.
size_t zkd_get_zn_plan(const char *process_name, size_t name_len, const char *process_path,
                       size_t path_len, uint8_t retry, struct zkd_zn_plan_entry **out);
void zkd_free_zn_plan(struct zkd_zn_plan_entry *plan, size_t count, bool close_fds);

/// The same for a native service (ZN_OTHER, root only, zn_services=1): the descriptors are of
/// read-only system_file copies in <work dir>/zn_libs instead of memfds.
size_t zkd_get_zn_file_plan(const char *process_name, size_t name_len, const char *process_path,
                            size_t path_len, uint8_t retry, struct zkd_zn_plan_entry **out);

/// Tells the daemon whether a ZN module's onModuleLoaded ran in this process; waits for the ack.
void zkd_report_zn_module(const char *lib_path, size_t len, bool injected);

int zkd_get_module_dir(size_t index);
void zkd_zygote_restart(void);

/// K13: how long this app start spent in KriZygisk before specializing, in µs. Fire and
/// forget: no answer is read, so the app never waits for the daemon here.
void zkd_report_launch_time(uint32_t us);
void zkd_system_server_started(void);
int zkd_get_shared_memory_fd(void);
void zkd_unmap_shared_memory(void);

/// Zygote, before each fork: when the daemon's socket file is not the one the shared memory came
/// from (the daemon restarted), maps the new daemon's memory instead of reading a dead one's.
void zkd_shm_revalidate(void);

struct zkd_scope_key;
/// The skip map in a mapping of `size` bytes: true only when it is complete and consistent, says
/// no module is served to `uid`'s app id, and `now` (the scope files' keys at this moment; false:
/// unknown) matches the keys it was computed for. Anything else: false, ask the daemon.
bool zkd_skip_lookup(const void *map, size_t size, uint32_t uid, bool (*now)(void *, struct zkd_scope_key *), void *ctx);
/// zkd_skip_lookup on this process's mapping, with the scope files of the work directory, and only
/// while the daemon that published it still owns the socket.
bool zkd_no_module_for(uint32_t uid);

/// Reports what each module did in this process (`reporter` is "app" or "system_server").
/// Sent only when the daemon asked for it (PROCESS_WANT_MODULE_REPORT); waits for the ack.
/// `costs` (µs per module, may be NULL) selects ReportModuleLoads2.
bool zkd_report_module_loads(const char *reporter, const char *const *names,
                             const uint8_t *codes, const uint32_t *costs, size_t count);

/// Asks the daemon to rebuild its module snapshot from disk, and waits for the result.
/// Synchronous on purpose: the rearm path must not inject against a stale snapshot.
bool zkd_refresh_modules(void);

#ifdef __cplusplus
}
#endif
