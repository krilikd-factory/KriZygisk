// zygiskd in C (KriZygisk size plan, stage 2): shared declarations.
//
// One header for the whole daemon. Every module mirrors one file of the former Rust daemon
// (zygiskd/src/*.rs, last at ac79dd9) and keeps its behaviour, wire format, file formats, log tags
// and levels. The portable modules (util, ipc, settings, zn_targets, mountinfo, exclude,
// config_watch, crash_guard, kernel_hiding, pool) also build on a Linux host for
// loader/test/zygiskd_host.
#pragma once

#include <android/log.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// ---------------------------------------------------------------------------------------------
// Paths (constants of the Rust daemon; the host test build points them at a temp tree)

#ifdef ZD_HOST_TEST
// Host test builds: the same paths under $ZD_ROOT (loader/test/zygiskd_host/host_shim.c).
extern const char *zd_path_config, *zd_path_config_dir, *zd_path_packages, *zd_path_modules,
        *zd_path_tombstones, *zd_path_magisk_db, *zd_path_magisk_wal, *zd_path_user_de,
        *zd_path_ksu_allowlist, *zd_path_apatch_config, *zd_path_apd;
#define ZD_CONFIG_PATH zd_path_config
#define ZD_CONFIG_DIR zd_path_config_dir
#define ZD_PACKAGES_LIST_PATH zd_path_packages
#define ZD_MODULES_DIR zd_path_modules
#define ZD_TOMBSTONE_DIR zd_path_tombstones
#define ZD_MAGISK_DB zd_path_magisk_db
#define ZD_MAGISK_WAL zd_path_magisk_wal
#define ZD_USER_DE zd_path_user_de
#define ZD_KSU_ALLOWLIST zd_path_ksu_allowlist
#define ZD_APATCH_CONFIG zd_path_apatch_config
#define ZD_APD_BIN zd_path_apd
extern int zd_init_pid; // $ZD_INIT_PID, else 1
#define ZD_INIT_PID zd_init_pid
#else
#define ZD_CONFIG_PATH "/data/system_de/kzd/config.prop"
#define ZD_CONFIG_DIR "/data/system_de/kzd"
#define ZD_PACKAGES_LIST_PATH "/data/system/packages.list"
#define ZD_MODULES_DIR "/data/adb/modules"
#define ZD_TOMBSTONE_DIR "/data/tombstones"
#define ZD_MAGISK_DB "/data/adb/magisk.db"
#define ZD_MAGISK_WAL ZD_MAGISK_DB "-wal"
#define ZD_USER_DE "/data/user_de/0"
#define ZD_KSU_ALLOWLIST "/data/adb/ksu/.allowlist"
#define ZD_APATCH_CONFIG "/data/adb/ap/package_config"
#define ZD_APD_BIN "/data/adb/apd"
#define ZD_INIT_PID 1
#endif

#if defined(__LP64__)
#define ZD_LP(lp32, lp64) lp64
#else
#define ZD_LP(lp32, lp64) lp32
#endif

// ---------------------------------------------------------------------------------------------
// Logging: the tag is the basename of argv[0] (kzd64 for the daemon, kzc-<module> and kzc-zn
// for companions). Release builds log Info and above, debug builds everything.

extern const char *zd_log_tag;
#define ZLOG(prio, ...) __android_log_print(prio, zd_log_tag, __VA_ARGS__)
#define LOGI(...) ZLOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGW(...) ZLOG(ANDROID_LOG_WARN, __VA_ARGS__)
#define LOGE(...) ZLOG(ANDROID_LOG_ERROR, __VA_ARGS__)
#ifdef ZYGISK_DEBUG
#define LOGD(...) ZLOG(ANDROID_LOG_DEBUG, __VA_ARGS__)
#define LOGV(...) ZLOG(ANDROID_LOG_VERBOSE, __VA_ARGS__)
#else
#define LOGD(...) ((void) 0)
#define LOGV(...) ((void) 0)
#endif

// ---------------------------------------------------------------------------------------------
// util.c: strings, text (Rust str semantics), files, paths, processes

struct sb {
    char *p;
    size_t len, cap;
};
void sb_add(struct sb *b, const void *s, size_t n);
void sb_adds(struct sb *b, const char *s);
void sb_addc(struct sb *b, char c);
void sb_addf(struct sb *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/// The NUL-terminated contents ("" when empty); the buffer stays owned by `b`.
const char *sb_str(struct sb *b);
/// Hands the buffer over (malloc'd, NUL-terminated, never NULL).
char *sb_take(struct sb *b);
void sb_free(struct sb *b);

struct strv {
    char **v;
    size_t n, cap;
};
void strv_push(struct strv *s, const char *str);
void strv_push_n(struct strv *s, const char *str, size_t n);
void strv_remove0(struct strv *s);
size_t strv_find(const struct strv *s, const char *str); // index, or s->n when absent
#define strv_has(s, str) (strv_find((s), (str)) < (s)->n)
void strv_free(struct strv *s);
void strv_sort(struct strv *s);

char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/// Strict UTF-8 (what Rust's str::from_utf8 accepts).
bool utf8_valid(const char *s, size_t n);
/// Length of the Unicode White_Space character at `p` (0 if none), for Rust's trim and
/// split_whitespace. Invalid bytes are not whitespace.
size_t ws_at(const char *p, const char *end);
void trim_start(const char **s, size_t *n);
void trim_end(const char **s, size_t *n);
void trim(const char **s, size_t *n);
/// `trim_end_matches(['\r', ' ', '\t'])`
void trim_end_crst(const char **s, size_t *n);
/// Rust `str::lines()`: split at '\n', one "\r" before it dropped, no final empty line.
bool next_line(const char **cur, const char *end, const char **line, size_t *len);
/// Rust `split_whitespace()`.
bool next_token(const char **cur, const char *end, const char **tok, size_t *len);
bool eq_lit(const char *s, size_t n, const char *lit);
bool starts_lit(const char *s, size_t n, const char *lit);
/// Rust integer FromStr: optional sign ('-' only when min < 0), at least one digit, no
/// overflow, nothing else.
bool parse_int(const char *s, size_t n, int64_t min, uint64_t max, int64_t *out);
/// Appends `s` in Rust Debug form ("..." with \" \\ \n \r \t \0 and \u{..} escapes).
void sb_add_debug_str(struct sb *b, const char *s);
/// Appends a Rust `{:?}` of a string list: ["a", "b"].
void sb_add_debug_list(struct sb *b, char *const *v, size_t n);

/// Reads a whole file. NULL on error (errno set). With `limit`, at most limit+1 bytes are read
/// and `*too_large` tells whether there were more than `limit`.
char *read_file(const char *path, size_t *len, size_t limit, bool *too_large);
/// `fs::read_to_string`: NULL on error or invalid UTF-8.
char *read_text(const char *path, size_t *len);
/// `fs::write`: create/truncate (0644: init leaves umask 0) and write everything.
bool write_file(const char *path, const char *data, size_t len);
/// `fs::write(dir/name.tmp)` then rename to dir/name; on a failed write the rename is skipped.
bool write_replace(const char *dir, const char *name, const char *data, size_t len);
/// Files write_replace wrote since start (status_writes in launch.status).
extern atomic_uint zd_status_writes;
bool path_exists(const char *p);
bool path_is_dir(const char *p);
bool path_is_file(const char *p);
/// PathBuf::join: an absolute `b` replaces `a`.
char *path_join(const char *a, const char *b);
/// Path::parent (NULL for "/" and ""), malloc'd.
char *path_parent(const char *p);
/// Path::file_name of a clean path (pointer into `p`).
const char *path_file_name(const char *p);
/// Path::starts_with, component-wise.
bool path_starts_with(const char *p, const char *base);
/// fs::canonicalize of a received string: fails on an interior NUL. malloc'd or NULL.
char *canonicalize_n(const char *p, size_t n);

uint64_t mono_ns(void);
void sleep_ms(int ms);

/// Starts a detached thread with the given stack size (0 = 2 MiB, Rust's default) and name.
bool zd_thread(void *(*fn)(void *), void *arg, size_t stack, const char *name);

enum { STDIO_INHERIT, STDIO_NULL, STDIO_PIPE };
struct zd_spawn {
    const char *path;     // execvp semantics, as Command::new
    char *const *argv;    // argv[0] is arg0
    int keep_fd;          // its CLOEXEC flag is cleared in the child (-1: none)
    uint8_t in, out, err; // STDIO_*
};
/// fork+exec as std::process::Command::spawn: signal mask cleared and SIGPIPE default in
/// the child, exec failures reported back. Returns the pid (and the stdout pipe in *out_fd
/// for STDIO_PIPE), or -1 with errno.
pid_t zd_spawn(const struct zd_spawn *s, int *out_fd);
/// Command::output with stdout piped (stdin inherited, stderr per `err`); NULL if the spawn
/// failed, the tool did not exit with 0 or the output is not UTF-8.
char *zd_run_capture(const char *prog, char *const *argv, uint8_t err, size_t *len);

/// Hands freed heap back to the kernel (bionic mallopt M_PURGE_ALL / M_PURGE, looked up at
/// run time).
void release_free_memory(void);
/// On a 16 KB page kernel bionic refuses a library aligned for 4 KB pages unless its app
/// compat mode is on (__loader_android_set_16kb_appcompat_mode, Android 16+), which this
/// turns on when the symbol exists; true if it did. Any other page size: nothing, false.
bool zd_16kb_appcompat(long page_size);

// ---------------------------------------------------------------------------------------------
// ipc.c: the daemon's side of the wire format, descriptor passing, sockets

#define ZD_MAX_IPC_STRING_LEN (64 * 1024)

/// read_exact: false on EOF (errno 0) or an error.
bool zd_read_exact(int fd, void *buf, size_t n);
bool zd_read_u8(int fd, uint8_t *v);
bool zd_read_u32(int fd, uint32_t *v);
bool zd_read_usize(int fd, size_t *v);
/// A usize-prefixed UTF-8 string (Rust read_string): NULL on a short read, a length over
/// 64 KiB or invalid UTF-8. May contain NUL bytes; `*len` is the real length.
char *zd_read_string(int fd, size_t *len);
bool zd_write_all(int fd, const void *buf, size_t n);
bool zd_write_u8(int fd, uint8_t v);
bool zd_write_u32(int fd, uint32_t v);
bool zd_write_usize(int fd, size_t v);
bool zd_write_string(int fd, const char *s, size_t n);
/// passfd send_fd: one descriptor with a 4-byte zero payload.
bool zd_send_fd(int sock, int fd);
/// passfd recv_fd (companion side): -1 with errno, or -2 at EOF.
int zd_recv_fd_passfd(int sock);
/// fdpass.rs recv_fd_cloexec: exactly one descriptor with a 1-byte payload, CLOEXEC; every
/// other descriptor that arrived is closed. -1 (errno), -2 (EOF), -3 (no or extra fds,
/// truncated control data).
int zd_recv_fd_cloexec(int sock);
/// SO_PEERCRED uid, or -1.
int64_t zd_peer_uid(int fd);
/// SO_RCVTIMEO and SO_SNDTIMEO; 0 clears them.
void zd_set_timeouts(int fd, int ms);
bool zd_is_socket_alive(int fd);
bool zd_set_socket_create_context(const char *ctx, size_t len);
/// AF_UNIX stream listener (CLOEXEC) at `path`, labelled zygote_socket and mode 0777.
int zd_unix_listener(const char *path);
bool zd_unix_datagram_sendto(const char *path, const void *buf, size_t n);
/// __system_property_get; "" when unset.
void zd_get_property(const char *name, char out[92]);

// ---------------------------------------------------------------------------------------------
// settings.c

enum { DENYLIST_IGNORE = 0, DENYLIST_UNMOUNT_SKIP = 1, DENYLIST_UNMOUNT_LOAD = 2 };
int zd_cfg_pick(const char *cfg, size_t n, const char *alts);
// The i-th of the NUL-separated strings in s ("a\0b\0c" -> 1 is "b"); i must be in range. Name
// tables are written this way instead of arrays of pointers: each pointer costs 8 bytes plus a
// relocation in every 64-bit binary, the string bytes are the same either way.
const char *zd_nth(const char *s, unsigned i);
uint8_t zd_parse_denylist_mode(const char *cfg, size_t n);
bool zd_parse_dmesg_log(const char *cfg, size_t n);
bool zd_parse_zygisk_only(const char *cfg, size_t n);
bool zd_parse_zn_services(const char *cfg, size_t n);
/// Launch-time samples kept for launch.status (a ring; the oldest is replaced).
#define ZD_LAUNCH_WINDOW 64
char *zd_launch_status_text(const uint32_t *ring, uint32_t total);
// The loader's ZKD_LOAD_* codes. 4 is what loaders before v3.5 sent (no cause) and, from v3.9,
// a C++ exception that escaped the module's entry; 5-7 say why
// the module was refused after its entry ran (zkd_module_verdict.h): an API version outside
// 1..5, an entry that returned without registerModule, a NULL impl or specialize callback.
enum {
    LOAD_LOADED = 1,
    LOAD_DLOPEN_FAILED = 2,
    LOAD_NO_ENTRY = 3,
    LOAD_REJECTED = 4,
    LOAD_REJECTED_API = 5,
    LOAD_REJECTED_UNREGISTERED = 6,
    LOAD_REJECTED_INCOMPLETE = 7,
    LOAD_SKIPPED = 8, // not served to that process (disabled, or outside the module's scope)
};
/// "loaded", ... or NULL for an unknown code (the entry is then left out of modules.status).
const char *zd_load_result_str(uint8_t code);
struct zd_load_entry {
    char *name;
    uint8_t code;
    uint32_t us; // averaged load cost in µs, 0 = not measured
    uint32_t kb; // the module's writable pages (zd_elf_dirty_kb), 0 = unknown
};
/// Estimated private memory of a loaded module in KB: its writable PT_LOAD segments (data,
/// GOT, bss), page-rounded; every PT_LOAD when `whole` (anonymous_memory=1 copies the image).
/// 0 for anything but a sane ELF64.
uint32_t zd_elf_dirty_kb(int fd, size_t page, bool whole);
/// Running average of a module's load cost: the first sample as is, then (old*3 + new)/4.
static inline uint32_t zd_ema(uint32_t old, uint32_t sample) {
    return old ? (uint32_t) (((uint64_t) old * 3 + sample) / 4) : sample;
}
/// scope.prop / scope.auto text: may module `id` load in app id `app`? Lines `<id>=<tokens>`,
/// tokens `+N` (only the listed app ids may load it) and `-N` (never in app id N).
bool zd_scope_allows(const char *text, size_t n, const char *id, uint32_t app);
/// The "no module loads here" map for the injector (zkd_shm.h): bit app (0..99999) of `bits`
/// (12500 bytes) is set when no module of `names` passes both scope texts there (sc[i] NULL: that
/// file is missing), the same answer zd_scope_allows gives READ_MODULES_UID. false (bits
/// unspecified) when the files mention so many app ids that it would take too long.
bool zd_scope_skip_bits(const char *const *names, size_t n, char *const sc[2], const size_t scn[2], uint8_t *bits);
/// A scope file changed less than this ago publishes no map (zygiskd.c, the racy timestamp rule).
#define ZD_SCOPE_RACY_NS 50000000LL
/// Appends "<now> <line>" to dir/events.log, trimmed to its last ~16 KB past 32 KB.
void zd_event_append(const char *dir, const char *line, uint64_t now);
/// `dormant`: modules that asked, with zygisk/dormant, not to be loaded into apps (dormant.<id>=1).
// "server.<id>=<result>" lines of modules.status: what each module did in system_server.
char *zd_server_status_text(const struct zd_load_entry *r, size_t nr);
char *zd_modules_status_text(const char *process, const struct zd_load_entry *r, size_t nr,
                             const struct strv *suspended, const struct strv *dormant);
void zd_json_str(struct sb *b, const char *s);
void zd_module_json(struct sb *b, const char *name, const char *kind, const char *target,
                    bool companion);

// zn_targets.c
enum { ZN_TARGET_ZYGOTE, ZN_TARGET_HYOS, ZN_TARGET_UNSUPPORTED };
int zd_zn_classify(const char *t, size_t n);
/// The WebUI's target text (malloc'd); unsupported targets are added to `unsupported`.
char *zd_zn_describe(const char *content, size_t n, struct strv *unsupported);
// As zd_zn_describe; with services (zn_services=1) other programs are native services, init is not.
char *zd_zn_describe_ex(const char *content, size_t n, bool services, struct strv *unsupported);
bool zd_zn_is_init_target(const char *t, size_t n);

// mountinfo.c
struct zd_mount {
    int32_t mnt_id;
    char *root, *mount_point, *source; // source NULL for "none" or ""
    bool adb_overlay;                  // overlayfs with a layer under /data/adb
};
/// Every line, or false when one is malformed.
bool zd_mountinfo_parse(const char *text, size_t n, struct zd_mount **out, size_t *count);
void zd_mountinfo_free(struct zd_mount *m, size_t count);

// ---------------------------------------------------------------------------------------------
// exclude.c: the transactional exclusion store

#define ZD_MAX_CONFIG_BYTES (512 * 1024)
enum {
    LE_NONE,
    LE_IO,
    LE_PERMISSION,
    LE_TOO_LARGE,
    LE_NOT_UTF8,
    LE_NUL,
    LE_MALFORMED,
    LE_BAD_PACKAGE,
    LE_BAD_VALUE,
    LE_PACKAGES_LIST,
};
const char *zd_load_error_code(uint8_t e);
enum { RC_INITIAL, RC_APPLIED, RC_UNCHANGED, RC_ERROR, RC_SKIPPED };
struct zd_rc {
    uint8_t kind, err; // err for RC_ERROR
};
const char *zd_rc_code(struct zd_rc r);
static inline bool zd_rc_changed(struct zd_rc r) {
    return r.kind == RC_INITIAL || r.kind == RC_APPLIED;
}

struct zd_excl_config {
    struct strv pkgs; // sorted, unique
    bool unmount;
};
uint8_t zd_parse_config(const char *bytes, size_t n, struct zd_excl_config *out);
void zd_excl_config_free(struct zd_excl_config *c);

struct zd_fp {
    bool some;
    uint64_t dev, ino, size;
    int64_t mtime_s, mtime_ns, ctime_s, ctime_ns;
};

/// Inode, size and both times of `path` (all zero, padding included, when it cannot be stat'ed),
/// so two fingerprints compare with memcmp.
struct zd_fp zd_fingerprint(const char *path);
/// The app ids of `pkgs` (sorted) in packages.list at `list`, as ZD_APP_ID_BITS bits from
/// 10000; a shared uid needs all its packages listed, or one with `any`. LE_* on failure.
uint8_t zd_resolve_app_ids(const struct strv *pkgs, const char *list, uint8_t *bits, bool any);

struct zd_excl_stats {
    uint64_t reload_total, reload_success, reload_unchanged, reload_error;
    bool has_last_result;
    struct zd_rc last_result;
    uint8_t last_error; // LE_NONE = none
    bool has_last_reload_ms;
    uint64_t last_reload_ms;
};

#define ZD_APP_ID_BITS 10000
struct zd_store {
    char *config, *list;
    pthread_mutex_t lock;
    bool initialized;
    struct zd_excl_config active;
    uint8_t app_ids[ZD_APP_ID_BITS / 8];
    struct zd_fp config_fp, list_fp;
    bool has_failed;
    struct zd_fp failed_fp;
    struct zd_excl_stats stats;
    _Atomic uint64_t generation;
    atomic_bool degraded;
};
struct zd_lookup {
    int8_t unmount; // -1: not excluded, else the exclude_unmount switch
    uint64_t generation;
    struct zd_rc result;
};
struct zd_store *zd_store_new(const char *config, const char *list);
void zd_store_free(struct zd_store *s);
uint64_t zd_store_generation(struct zd_store *s);
struct zd_excl_stats zd_store_stats(struct zd_store *s);
void zd_store_set_degraded(struct zd_store *s, bool on);
bool zd_store_degraded(struct zd_store *s);
struct zd_rc zd_store_reconcile(struct zd_store *s);
struct zd_lookup zd_store_lookup(struct zd_store *s, uint32_t uid);
/// The daemon's store for the real paths.
struct zd_store *zd_excl(void);

// cache_guard: insert under `lock` only while `computed` is current and caching is allowed.
bool zd_cache_insert_if_current(pthread_mutex_t *lock, uint64_t computed,
                                uint64_t (*current)(void *), bool (*allowed)(void *),
                                void (*insert)(void *), void *ctx);
void zd_cache_invalidate(pthread_mutex_t *lock, void (*clear)(void *), void *ctx);

// ---------------------------------------------------------------------------------------------
// config_watch.c

#define ZD_DEBOUNCE_MS 150
#define ZD_MAX_DELAY_MS 1000
enum { WM_STARTING, WM_INOTIFY, WM_DEGRADED, WM_ERROR, WM_STOPPED };
enum { WS_ACTIVE, WS_ANCESTOR, WS_LOST };
enum { LW_OFF, LW_ACTIVE, LW_UNAVAILABLE };
enum { TRIG_INITIAL, TRIG_EVENTS, TRIG_FULL };
struct zd_watch_status {
    atomic_uchar mode, watch_state, list_watch, last_error, db_watch;
    bool db_is_magisk; // set before the thread starts
    _Atomic uint64_t coalesced_events_total, overflow_total, rewatch_total, batches_total,
            wakeups_total, ignored_events_total, interrupted_total;
};
const char *zd_wm_code(uint8_t m);
const char *zd_ws_code(uint8_t w);
const char *zd_lw_code(uint8_t l);
/// "inotify_init", "watch_add", "poll", "read" or NULL.
const char *zd_watch_last_error(const struct zd_watch_status *s);
struct zd_watch_hooks {
    void (*on_batch)(void *ctx, int trigger);
    void (*on_failure)(void *ctx);
    void *ctx;
};
typedef int (*zd_inotify_init_fn)(void);
int zd_inotify_init(void);
struct zd_watcher;
/// Starts the watcher thread; NULL (status degraded, on_failure run) when inotify is
/// unavailable. `list` and `db` (files named with that prefix in its directory) are optional.
struct zd_watcher *zd_watch_spawn(const char *config, const char *list, const char *db,
                                  const struct zd_watch_hooks *hooks,
                                  struct zd_watch_status *status, zd_inotify_init_fn init);
/// Wakes and joins the thread within `timeout_ms`; frees the handle when it did.
bool zd_watch_stop_and_join(struct zd_watcher *w, int timeout_ms);
#ifdef ZD_HOST_TEST
pthread_t zd_watch_pthread(struct zd_watcher *w);
void zd_watch_inject(struct zd_watcher *w, const void *bytes, size_t n);
#endif
struct zd_actions {
    uint64_t relevant, ignored;
    bool overflow, rewatch;
};
struct zd_actions zd_watch_classify(const uint8_t *buf, size_t n, int dir_wd, int anc_wd,
                                    const char *config_name, const char *anc_next);
struct zd_actions zd_watch_classify_list(const uint8_t *buf, size_t n, int list_wd,
                                         const char *list_name, int db_wd);
char *zd_watch_render_status(const struct zd_watch_status *w, const struct zd_excl_stats *s,
                             uint64_t generation);

// ---------------------------------------------------------------------------------------------
// crash_guard.c

#define ZD_CG_STATUS_NAME "crash_protection.status"
struct zd_frame {
    size_t index;
    char *path;
    bool has_bid;
    char bid[129];
};
struct zd_tombstone {
    int32_t pid, tid;
    bool has_uid, has_signal;
    uint32_t uid;
    int32_t signal;
    char *process;
    struct zd_frame *frames;
    size_t nframes;
};
bool zd_cg_parse_tombstone(const char *text, size_t n, struct zd_tombstone *t);
void zd_cg_tombstone_free(struct zd_tombstone *t);
struct zd_bid_map {
    struct strv bid, module; // parallel; first build id wins
};
/// The module to suspend (a pointer into `map`), or NULL.
const char *zd_cg_attribute(const struct zd_tombstone *t, const struct zd_bid_map *map);
bool zd_cg_elf_build_id(const uint8_t *data, size_t n, char out[129]);
struct zd_cg_state {
    char *boot_id;
    struct strv suspended, events, seen;
};
void zd_cg_state_free(struct zd_cg_state *s);
char *zd_cg_status_text(bool enabled, const struct zd_cg_state *s);
void zd_cg_parse_status(const char *text, size_t n, const char *boot_id, struct zd_cg_state *s);
bool zd_cg_mark_seen(struct zd_cg_state *s, const char *key);
bool zd_cg_suspend(struct zd_cg_state *s, const char *module, const char *event);
bool zd_cg_parse_enabled(const char *cfg, size_t n);
void zd_cg_write_status(const char *dir, bool enabled, const struct zd_cg_state *s);
char *zd_cg_read_boot_id(void);
bool zd_cg_parse_uptime_secs(const char *s, size_t n, uint64_t *out);
bool zd_cg_boot_epoch(uint64_t *out);
struct zd_libs {
    struct strv id, path; // parallel
};
void zd_cg_module_libraries(const char *modules_dir, struct zd_libs *out);
void zd_libs_free(struct zd_libs *l);
struct zd_bid_cache {
    char *path;
    uint64_t size;
    int64_t mtime;
    bool has_bid;
    char bid[129];
};
struct zd_bid_index {
    struct zd_bid_cache *v;
    size_t n, cap;
};
void zd_cg_index_map(struct zd_bid_index *idx, const struct zd_libs *libs, struct zd_bid_map *out);
void zd_bid_map_free(struct zd_bid_map *m);
void zd_bid_index_free(struct zd_bid_index *idx);
/// Reads the pending tombstones; appends the modules newly suspended to `newly`. `libs` is
/// called at most once, and only when a Zygote or system_server tombstone was read.
void zd_cg_scan(const char *dir, bool has_since, uint64_t since, struct zd_cg_state *s,
                void (*libs)(void *ctx, struct zd_libs *out), void *ctx,
                struct zd_bid_index *idx, struct strv *newly);
int zd_cg_watch_dir(const char *dir);
/// Blocks until an event arrives; false (errno, 0 at EOF) when the watch failed.
bool zd_cg_wait_events(int fd);

// ---------------------------------------------------------------------------------------------
// kernel_hiding.c

enum { KH_AUTO, KH_ON, KH_OFF };
enum { SUSFS_DETECTED, SUSFS_ABSENT, SUSFS_NO_ANSWER, SUSFS_NOT_PROBED };
struct zd_kh {
    uint8_t mode, susfs;
    bool kernel_owns;
    char version[33];
};
uint8_t zd_kh_parse_mode(const char *cfg, size_t n);
bool zd_kh_parse_susfs_version(const char *out, size_t n, char version[33]);
bool zd_kh_decide(uint8_t mode, bool is_ksu, uint8_t susfs);
/// Fills susfs and version.
void zd_kh_probe_susfs(const char *const *bins, size_t n, struct zd_kh *d);
const struct zd_kh *zd_kh_init(const char *config_path, bool is_ksu);
bool zd_kh_kernel_owns(void);
char *zd_kh_status_text(const struct zd_kh *d);
void zd_kh_write_status(const char *dir, const struct zd_kh *d);
/// Debug form of the SUSFS answer for the log: Detected("v1.5.9"), Absent, ...
void zd_kh_susfs_debug(struct sb *b, const struct zd_kh *d);

// ---------------------------------------------------------------------------------------------
// pool.c

struct zd_pool;
struct zd_pool *zd_pool_new(const char *name, size_t min, size_t max, size_t queue,
                            int idle_timeout_ms, size_t stack, void (*on_retire)(void),
                            void (*handler)(void *ctx, intptr_t job), void *ctx);
/// Queues a job; false when the queue is full (the job stays the caller's).
bool zd_pool_submit(struct zd_pool *p, intptr_t job);
size_t zd_pool_workers(struct zd_pool *p);

// ---------------------------------------------------------------------------------------------
// magisk.c: Magisk's answers from one snapshot of magisk.db and packages.list

enum { ZD_V_NONE, ZD_V_SUPPORTED, ZD_V_TOO_OLD };
enum { ZD_MG_GRANTED, ZD_MG_DENIED, ZD_MG_MANAGER, ZD_MG_TIMED };
int zd_mg_detect(void);
/// Reads magisk.db (`magisk --sqlite`) and packages.list again if their files changed; true
/// when an answer may have changed (the generation rose).
bool zd_mg_refresh(void);
/// Whether magisk.db was read at least once.
bool zd_mg_loaded(void);
uint64_t zd_mg_generation(void);
/// ZD_MG_*: granted root, on the DenyList (by app id), the manager, granted for a limited time.
bool zd_mg_query(int what, int32_t uid);

// ---------------------------------------------------------------------------------------------
// Android-only parts: root_impl.c, mount.c, companion.c, zygiskd.c, main.c

enum { ROOT_NONE, ROOT_TOO_OLD, ROOT_MULTIPLE, ROOT_APATCH, ROOT_KERNELSU, ROOT_MAGISK };
void zd_root_setup(void);
int zd_root_get(void);
const char *zd_root_name(int r);
bool zd_root_uid_granted_root(int32_t uid);
/// A root grant that ends by itself: no file changes then, so the answer must not be cached.
bool zd_root_uid_grant_is_timed(int32_t uid);
bool zd_root_uid_should_umount(int32_t uid);
bool zd_root_uid_is_manager(int32_t uid);
void zd_root_take_over_umount(void);
void zd_root_reassert_umount(void);
/// Magisk: re-reads magisk.db and packages.list if their files changed; true when an answer
/// may have changed (the shared cache is stale). Other roots: false.
bool zd_root_refresh(void);
/// The file whose change makes cached root answers stale; NULL without a root manager.
const char *zd_root_policy_file(void);
/// After a batch of watch events: true when cached answers must go (the generation rose first).
bool zd_root_policy_event(void);
/// Rises whenever zd_root_refresh or zd_root_policy_event reports a change.
uint64_t zd_root_generation(void);
/// Whether answers may go into the shared cache: Magisk's once magisk.db was read.
bool zd_root_cacheable(void);
void zd_root_hand_umount_to_kernel(void);

enum { NS_CLEAN = 0, NS_ROOT = 1 };
bool zd_switch_mount_namespace(int pid);
void zd_ns_reset(void);
/// A new reference to the cached namespace descriptor (release with zd_ns_put), or -1.
int zd_ns_get(int type, void **ref);
void zd_ns_put(void *ref);
bool zd_ns_save(int pid, int type);
/// When init's mount table changed: detaches the root mounts init gained since from Clean.
void zd_ns_clean_refresh(void);

void zd_companion_entry(int fd);
void zd_zn_companion_entry(const char *lib_path, int fd);

int zd_daemon_main(const char *tmp_path, const char *self_exe);
