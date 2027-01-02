// zygiskd.rs: the daemon proper. Loads the Zygisk modules into sealed memfds, listens on
// cp32.sock / cp64.sock and serves the injector: module descriptors, process flags (with the
// shared-memory cache), mount namespaces, companions, the ZN plan and the status files.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

#include "zd.h"
#include "../include/zkd_shm.h" // shared-memory layout (loader/src/common/daemon.c reads it)
#include "../include/zkd_misc.h" // ZKD_DAEMON_BIN_BASE, the module memfd names

#define AID_SYSTEM 1000
#define WORKER_POOL_MIN 1
#define WORKER_POOL_SIZE 16
#define WORKER_IDLE_TIMEOUT_MS 30000
#define WORKER_QUEUE_CAPACITY 128
#define IPC_IO_TIMEOUT_MS 3000
#define COMPANION_HANDSHAKE_TIMEOUT_MS 5000
#define DAEMON_THREAD_STACK (256 * 1024)
// memfd names of the libraries handed to the loader. These are no longer fixed strings: the
// loader anonymizes the module mappings by dev:inode (loader/src/injector/clean.cpp,
// spoof_module_maps), not by a compiled-in "/memfd:<name>" needle, so the daemon gives each
// memfd a per-boot name built once at start (set_module_memfd_names). The repository is public,
// so a fixed name here is itself a fork-specific string a detector can read off the source and
// scan for in /proc/<pid>/maps (the 春秋 Native Check-Eros method; see UPSTREAM.md "Fingerprint
// divergence"); a per-boot name removes that equality. The ART "<x>-code-cache" family shape is
// kept, and the cover memfd stays the literal "jit-cache" (zkd_misc.h) because it must match
// ART's own JIT cache. The names only ever label the mapping; nothing matches them.
#define MODULE_MEMFD_NAME_SUFFIX "-code-cache"
#define MODULE_MEMFD_NAME_MAX 32
static char g_zygisk_module_memfd_name[MODULE_MEMFD_NAME_MAX];
static char g_zn_module_memfd_name[MODULE_MEMFD_NAME_MAX];
#define ZYGISK_MODULE_MEMFD_NAME g_zygisk_module_memfd_name
#define ZN_MODULE_MEMFD_NAME g_zn_module_memfd_name
#define SHM_MEMFD_NAME "gfxstats-shm"

// Controller (monitor) message codes.
#define ZYGOTE_INJECTED 4
#define DAEMON_SET_INFO 5
#define DAEMON_SET_ERROR_INFO 6
#define SYSTEM_SERVER_STARTED 7

enum action {
    PING_HEARTBEAT,
    GET_PROCESS_FLAGS,
    CACHE_MOUNT_NAMESPACE,
    UPDATE_MOUNT_NAMESPACE,
    READ_MODULES,
    REQUEST_COMPANION_SOCKET,
    GET_MODULE_DIR,
    ZYGOTE_RESTART,
    SYSTEM_SERVER_STARTED_ACTION,
    GET_SHARED_MEMORY_FD,
    REQUEST_ZN_COMPANION_SOCKET,
    GET_ZN_PLAN,
    REPORT_ZN_MODULE,
    REFRESH_MODULES,
    REGISTER_ZN_COMPANION_BROKER,
    REPORT_MODULE_LOADS,
    REPORT_LAUNCH_TIME,
    READ_MODULES_UID,
    REPORT_MODULE_LOADS2,
    GET_ZN_FILE_PLAN,
    ACTION_COUNT,
};

#define PROCESS_GRANTED_ROOT (1u << 0)
#define PROCESS_ON_DENYLIST (1u << 1)
#define PROCESS_WANT_MODULE_REPORT (1u << 23)
#define PROCESS_KERNEL_UNMOUNTS (1u << 24)
#define PROCESS_KERNEL_HIDING (1u << 25)
#define PROCESS_EXCLUDED (1u << 26)
#define PROCESS_IS_MANAGER (1u << 27)
#define PROCESS_ROOT_IS_APATCH (1u << 28)
#define PROCESS_ROOT_IS_KSU (1u << 29)
#define PROCESS_ROOT_IS_MAGISK (1u << 30)


// ---------------------------------------------------------------------------------------------
// State

struct module {
    char *name;
    int lib_fd;
    pthread_mutex_t lock;
    int companion; // socket to a live companion, or -1
    uint32_t kb;   // zd_elf_dirty_kb: what it costs a process that loads it (estimate)
    bool off;      // disabled when the snapshot was taken: kept for a later enable, not listed
    atomic_bool dormant; // zygisk/dormant seen at the last app request (dormant.<id> in modules.status)
};

// The live module snapshot, replaced wholesale by a refresh. Each request takes a reference,
// so in-flight work stays on the set it started with; the last reference closes the memfds
// and the companion sockets (a companion whose socket closes exits on its own).
struct snapshot {
    atomic_int refs;
    size_t n;
    struct module m[];
};

struct zn_slot {
    atomic_int refs;
    pthread_mutex_t lock;
    int sock;
    char *path;
};

static char *g_tmp, *g_self_exe, *g_controller, *g_sock_path;
static pthread_mutex_t g_snap_lock = PTHREAD_MUTEX_INITIALIZER;
static struct snapshot *g_snap;

static pthread_mutex_t g_zn_lock = PTHREAD_MUTEX_INITIALIZER;
static struct zn_slot **g_zn;
static size_t g_zn_n, g_zn_cap;

// Cancellation pipes of the hyos_spawner brokers by module path: replacing an entry closes the
// old write end, which wakes the superseded broker thread.
static pthread_mutex_t g_broker_lock = PTHREAD_MUTEX_INITIALIZER;
static struct strv g_broker_path;
static int *g_broker_fd;

struct zn_state {
    char *path;
    uint32_t injected, failed;
};
static pthread_mutex_t g_zn_state_lock = PTHREAD_MUTEX_INITIALIZER;
static struct zn_state *g_zn_states;
static size_t g_zn_states_n, g_zn_states_cap;

// Companions spawned and not yet waited for.
static pthread_mutex_t g_pending_lock = PTHREAD_MUTEX_INITIALIZER;
static pid_t *g_pending;
static size_t g_pending_n, g_pending_cap;

// Modules suspended for this boot by the crash guard.
static pthread_mutex_t g_suspended_lock = PTHREAD_MUTEX_INITIALIZER;
static struct strv g_suspended;

static atomic_bool g_want_report = true;
static atomic_uchar g_denylist_mode = DENYLIST_UNMOUNT_LOAD;
static pthread_mutex_t g_results_lock = PTHREAD_MUTEX_INITIALIZER;
static char *g_reporter;
static struct zd_load_entry *g_results;
static size_t g_nresults;
static char *g_server; // "server.<id>=<result>" lines of this Zygote's system_server (g_results_lock)
static int g_kmsg = -1;

static struct {
    int rw_fd, ro_fd;
    struct zkd_shm_flags *layout;
    pthread_mutex_t write_lock;
    bool ok;
    struct zkd_skip_region *skip;     // after the flag cache in the same memfd
    const struct snapshot *skip_snap; // the snapshot the map was computed from (under write_lock)
} g_shm = {-1, -1, NULL, PTHREAD_MUTEX_INITIALIZER, false, NULL, NULL};
static atomic_uint g_skip_publish_total; // skip_publish_total in launch.status

// Answers go into the shared cache only while the config watcher runs: zygote reads the cache
// without asking the daemon, and nothing else would clear it.
static atomic_bool g_cache_allowed;
static struct zd_watch_status g_watch_status;
static atomic_bool g_watch_status_set;
static pthread_mutex_t g_status_write_lock = PTHREAD_MUTEX_INITIALIZER;
static char *g_status_last_key;

// The calling thread's error text: fail() writes it, the caller logs it. Below API 29 a pthread
// key and not __thread: there __thread is emulated (emutls), which with the arm64 atomics
// helpers it pulls in cost the binary about 2 KB. Same behaviour: one zeroed buffer per thread,
// freed when the thread ends; a shared one only if the key or the allocation fails.
#define ERR_LEN 512
#if defined(__ANDROID__) && __ANDROID_API__ >= 29 // native ELF TLS (riscv64 starts at API 35)
static __thread char t_err[ERR_LEN];
#else
static pthread_key_t g_err_key;
static pthread_once_t g_err_once = PTHREAD_ONCE_INIT;
static bool g_err_key_ok;
static char g_err_fallback[ERR_LEN];

static void err_key_init(void) { g_err_key_ok = pthread_key_create(&g_err_key, free) == 0; }

static char *err_buf(void) {
    pthread_once(&g_err_once, err_key_init);
    if (!g_err_key_ok) return g_err_fallback;
    char *b = pthread_getspecific(g_err_key);
    if (b == NULL && (b = calloc(1, ERR_LEN)) != NULL && pthread_setspecific(g_err_key, b) != 0) {
        free(b);
        b = NULL;
    }
    return b ? b : g_err_fallback;
}
#define t_err (err_buf())
#endif

static bool fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static bool fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t_err, ERR_LEN, fmt, ap);
    va_end(ap);
    return false;
}

static const char *io_str(void) { return errno ? strerror(errno) : "failed to fill whole buffer"; }

#define RD(call, what)                                                                             \
    do {                                                                                           \
        if (!(call)) return fail("%s: %s", what, io_str());                                        \
    } while (0)
#define WR(call)                                                                                   \
    do {                                                                                           \
        if (!(call)) return fail("write: %s", strerror(errno));                                    \
    } while (0)

static const char *peer_dbg(int64_t peer, char buf[32]) {
    if (peer < 0) return "None";
    snprintf(buf, 32, "Some(%lld)", (long long) peer);
    return buf;
}

// ---------------------------------------------------------------------------------------------
// kmsg, status files

// Mirrors one key event into the kernel log when dmesg_log=1 (warning level, kept by the
// console ramoops). Never per app launch.
static void kmsg_note(const char *msg) {
    struct sb b = {0};
    sb_adds(&b, "<4>krizygisk: ");
    size_t chars = 0;
    const unsigned char *p = (const unsigned char *) msg;
    while (*p && chars < 400) {
        size_t l = 1;
        if (*p >= 0xc0) {
            while ((p[l] & 0xc0) == 0x80 && l < 4) l++;
        }
        bool control = *p < 0x20 || *p == 0x7f || (p[0] == 0xc2 && l == 2 && p[1] >= 0x80 && p[1] <= 0x9f);
        if (!control) {
            sb_add(&b, p, l);
            chars++;
        }
        p += l;
    }
    sb_addc(&b, '\n');
    if (g_kmsg >= 0) (void) !write(g_kmsg, b.p, b.len);
    zd_event_append(ZD_CONFIG_DIR, b.p + 14, (uint64_t) time(NULL)); // past "<4>krizygisk: "
    sb_free(&b);
}

static void write_modules_status(void) {
    pthread_mutex_lock(&g_suspended_lock);
    struct strv sus = {0}, dormant = {0};
    for (size_t i = 0; i < g_suspended.n; i++) strv_push(&sus, g_suspended.v[i]);
    pthread_mutex_unlock(&g_suspended_lock);
    pthread_mutex_lock(&g_results_lock);
    pthread_mutex_lock(&g_snap_lock); // g_snap is NULL only before the first scan
    for (size_t i = 0; g_snap && i < g_snap->n; i++)
        if (atomic_load(&g_snap->m[i].dormant)) strv_push(&dormant, g_snap->m[i].name);
    pthread_mutex_unlock(&g_snap_lock);
    char *text = zd_modules_status_text(g_reporter ? g_reporter : "", g_results, g_nresults, &sus, &dormant);
    if (g_server) {
        char *all = xasprintf("%s%s", text, g_server);
        free(text);
        text = all;
    }
    write_replace(ZD_CONFIG_DIR, "modules.status", text, strlen(text));
    pthread_mutex_unlock(&g_results_lock);
    free(text);
    strv_free(&sus), strv_free(&dormant);
}

static bool is_suspended(const char *name) {
    pthread_mutex_lock(&g_suspended_lock);
    bool r = strv_has(&g_suspended, name);
    pthread_mutex_unlock(&g_suspended_lock);
    return r;
}

static void set_suspended(const struct strv *s) {
    pthread_mutex_lock(&g_suspended_lock);
    strv_free(&g_suspended);
    for (size_t i = 0; i < s->n; i++) strv_push(&g_suspended, s->v[i]);
    pthread_mutex_unlock(&g_suspended_lock);
}

// ---------------------------------------------------------------------------------------------
// Shared-memory process-flag cache

static void shm_clear(void *ctx) {
    (void) ctx;
    struct zkd_shm_flags *l = g_shm.layout;
    uint32_t base = atomic_load_explicit(&l->version, memory_order_relaxed);
    atomic_store_explicit(&l->version, base + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (size_t i = 0; i < ZKD_SHM_SLOTS; i++) {
        atomic_store_explicit(&l->entries[i].uid, UINT32_MAX, memory_order_relaxed);
        atomic_store_explicit(&l->entries[i].flags, 0, memory_order_relaxed);
    }
    atomic_store_explicit(&l->version, base + 2, memory_order_release);
}

// Drops every cached entry; runs after a new exclusion generation is published.
static void invalidate_process_flag_cache(void) {
    if (g_shm.ok) zd_cache_invalidate(&g_shm.write_lock, shm_clear, NULL);
}

struct shm_insert {
    uint32_t uid, flags;
};

// The exclusion and root-snapshot generations together: both only rise, so the sum is unchanged
// exactly when neither changed.
static uint64_t excl_generation(void *ctx) {
    (void) ctx;
    return zd_store_generation(zd_excl()) + zd_root_generation();
}
// Root answers are cached only while the manager's policy file is watched (Magisk's also once it
// was read): nothing else would clear them after an umount-list or root grant change.
static bool cache_allowed(void *ctx) {
    (void) ctx;
    return atomic_load(&g_cache_allowed) && zd_root_cacheable() &&
           (zd_root_policy_file() == NULL || atomic_load(&g_watch_status.db_watch) == LW_ACTIVE);
}

static void shm_insert(void *ctx) {
    struct shm_insert *x = ctx;
    struct zkd_shm_flags *l = g_shm.layout;
    uint32_t base = atomic_load_explicit(&l->version, memory_order_relaxed);
    atomic_store_explicit(&l->version, base + 1, memory_order_relaxed);
    // Publish the odd version before any entry update becomes visible.
    atomic_thread_fence(memory_order_release);
    const size_t mask = ZKD_SHM_SLOTS - 1;
    size_t index = x->uid & mask, start = index;
    bool inserted = false;
    do {
        uint32_t cur = atomic_load_explicit(&l->entries[index].uid, memory_order_relaxed);
        if (cur == UINT32_MAX || cur == x->uid) {
            atomic_store_explicit(&l->entries[index].uid, x->uid, memory_order_relaxed);
            atomic_store_explicit(&l->entries[index].flags, x->flags, memory_order_relaxed);
            inserted = true;
            break;
        }
        index = (index + 1) & mask;
    } while (index != start);
    if (!inserted) LOGW("SHM cache full; uid %u not cached", x->uid);
    atomic_store_explicit(&l->version, base + 2, memory_order_release);
}

static void cache_process_flags(uint32_t uid, uint32_t flags, uint64_t generation) {
    if (!g_shm.ok) return;
    struct shm_insert x = {uid, flags};
    zd_cache_insert_if_current(&g_shm.write_lock, generation, excl_generation, cache_allowed,
                               shm_insert, &x);
}

static int memfd(const char *name) {
    return (int) syscall(__NR_memfd_create, name, MFD_CLOEXEC | MFD_ALLOW_SEALING);
}

// Fill `out` with a per-boot module memfd name "<token><suffix>" (see the MODULE_MEMFD_NAME
// block near the top). The token is eight lowercase base32 characters from the kernel RNG; if
// /dev/urandom cannot be read, a clock+pid mix is used, which is still not a fixed string
// across boots. The name only labels the mapping - the loader matches by dev:inode - so this
// needs no coordination with the loader and may differ between a daemon restart and an older
// resident injector without breaking the scrub.
static void make_module_memfd_name(char *out, size_t out_sz) {
    static const char b32[] = "abcdefghijklmnopqrstuvwxyz234567";
    unsigned char rnd[8];
    bool got = false;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        size_t off = 0;
        while (off < sizeof(rnd)) {
            ssize_t r = read(fd, rnd + off, sizeof(rnd) - off);
            if (r > 0) {
                off += (size_t) r;
            } else if (r < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        got = off == sizeof(rnd);
        close(fd);
    }
    if (!got) {
        // 64-bit so the i*7 shift (up to 49) is defined on 32-bit ABIs, where long is 32-bit.
        unsigned long long mix = (unsigned long long) time(NULL) ^
                                 ((unsigned long long) getpid() << 16) ^
                                 (unsigned long long) (uintptr_t) out;
        for (size_t i = 0; i < sizeof(rnd); i++) rnd[i] = (unsigned char) (mix >> (i * 7));
    }
    char token[sizeof(rnd) + 1];
    for (size_t i = 0; i < sizeof(rnd); i++) token[i] = b32[rnd[i] & 31];
    token[sizeof(rnd)] = '\0';
    snprintf(out, out_sz, "%s%s", token, MODULE_MEMFD_NAME_SUFFIX);
}

// Chosen once per daemon start. The two names differ so the Zygisk and ZN module mappings do
// not share a token, matching the pre-randomization behaviour of two distinct names.
static void set_module_memfd_names(void) {
    make_module_memfd_name(g_zygisk_module_memfd_name, sizeof(g_zygisk_module_memfd_name));
    make_module_memfd_name(g_zn_module_memfd_name, sizeof(g_zn_module_memfd_name));
}

static bool initialize_shared_memory(void) {
    size_t size = ZKD_SHM_SIZE; // the skip map starts zero: valid = 0, ask the daemon
    int fd = memfd(SHM_MEMFD_NAME);
    if (fd < 0) return fail("memfd_create: %s", strerror(errno));
    if (ftruncate(fd, (off_t) size) != 0) {
        close(fd);
        return fail("ftruncate shared memory: %s", strerror(errno));
    }
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return fail("mmap shared memory failed: %s", strerror(errno));
    }
    // Sealed after our own writable mapping exists; clients get a read-only descriptor opened
    // through /proc/self/fd, so they can never write even without F_SEAL_FUTURE_WRITE.
    const int future_write = 0x0010;
    if (fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | future_write | F_SEAL_SEAL) != 0 &&
        fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) != 0)
        LOGW("Failed to add seals to shared memory memfd: %s", strerror(errno));
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    int ro = open(path, O_RDONLY | O_CLOEXEC);
    if (ro < 0) {
        munmap(p, size);
        close(fd);
        return fail("SHM read-only reopen failed: %s", strerror(errno));
    }
    struct zkd_shm_flags *l = p;
    atomic_store_explicit(&l->version, 0, memory_order_relaxed);
    for (size_t i = 0; i < ZKD_SHM_SLOTS; i++) {
        atomic_store_explicit(&l->entries[i].uid, UINT32_MAX, memory_order_relaxed);
        atomic_store_explicit(&l->entries[i].flags, 0, memory_order_relaxed);
    }
    g_shm.rw_fd = fd;
    g_shm.ro_fd = ro;
    g_shm.layout = l;
    g_shm.skip = (struct zkd_skip_region *) ((char *) p + ZKD_SKIP_OFFSET);
    g_shm.ok = true;
    return true;
}

// The skip map, seqlocked apart from the flag cache. Taken back on every new module snapshot
// (refresh, Zygote restart, a crash-guard suspension): until the next ReadModulesUid publishes
// again, every app start asks the daemon.
static void skip_invalidate(void) {
    if (!g_shm.ok) return;
    pthread_mutex_lock(&g_shm.write_lock);
    struct zkd_skip_region *r = g_shm.skip;
    uint32_t base = atomic_load_explicit(&r->seq, memory_order_relaxed);
    atomic_store_explicit(&r->seq, base + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    r->valid = 0;
    atomic_store_explicit(&r->seq, base + 2, memory_order_release);
    pthread_mutex_unlock(&g_shm.write_lock);
}

static struct snapshot *snap_current(void);

// After a ReadModulesUid of snapshot `s` with the scope texts sc[] read after their keys were
// taken (a file replaced in between leaves an old key with new text, which the injector rejects).
// Only for the live snapshot: a refresh that swapped it already invalidated, or will after us.
static void skip_publish(const struct snapshot *s, const struct zkd_scope_key key[2], char *const sc[2], const size_t scn[2]) {
    if (!g_shm.ok) return;
    struct zkd_skip_region *r = g_shm.skip;
    pthread_mutex_lock(&g_shm.write_lock);
    bool done = (r->valid && g_shm.skip_snap == s && memcmp(r->key, key, sizeof(r->key)) == 0) || snap_current() != s;
    pthread_mutex_unlock(&g_shm.write_lock);
    if (done) return;
    // Computed without the lock, which the flag cache's inserts and clears also take.
    const char **names = malloc((s->n + 1) * sizeof(*names));
    uint8_t *bits = malloc(sizeof(r->bits));
    if (names == NULL || bits == NULL) abort();
    // Disabled and dormant modules count as loading: enabling or waking one needs no refresh.
    for (size_t i = 0; i < s->n; i++) names[i] = s->m[i].name;
    if (zd_scope_skip_bits(names, s->n, sc, scn, bits)) {
        pthread_mutex_lock(&g_shm.write_lock);
        // Rechecked: a refresh while computing invalidated already (or will, after us). Another
        // request may have published other keys meanwhile; the last one wins and a key that is no
        // longer the files' makes the injector ask, which publishes again.
        if (snap_current() == s) {
            uint32_t base = atomic_load_explicit(&r->seq, memory_order_relaxed);
            atomic_store_explicit(&r->seq, base + 1, memory_order_relaxed);
            atomic_thread_fence(memory_order_release);
            r->magic = ZKD_SKIP_MAGIC;
            memcpy(r->key, key, sizeof(r->key));
            memcpy(r->bits, bits, sizeof(r->bits));
            r->valid = 1;
            atomic_store_explicit(&r->seq, base + 2, memory_order_release);
            g_shm.skip_snap = s;
            atomic_fetch_add_explicit(&g_skip_publish_total, 1, memory_order_relaxed);
        }
        pthread_mutex_unlock(&g_shm.write_lock);
    }
    free(names), free(bits);
}

static void request_module_report(void) {
    atomic_store(&g_want_report, true);
    invalidate_process_flag_cache();
}

// ---------------------------------------------------------------------------------------------
// Watcher status, config watcher

// Writes watcher.status next to config.prop atomically. `always`: an event batch or a mode
// change; otherwise (a lookup) only when the result, the error or the generation changed.
static void write_watcher_status(bool always) {
    if (!atomic_load(&g_watch_status_set)) return;
    struct zd_store *store = zd_excl();
    struct zd_excl_stats st = zd_store_stats(store);
    uint64_t gen = zd_store_generation(store);
    char *key = xasprintf("%s/%s/%d:%d:%d/%d/%llu", zd_wm_code(atomic_load(&g_watch_status.mode)),
                          zd_ws_code(atomic_load(&g_watch_status.watch_state)), st.has_last_result,
                          st.last_result.kind, st.last_result.err, st.last_error,
                          (unsigned long long) gen);
    pthread_mutex_lock(&g_status_write_lock);
    if (!always && g_status_last_key && strcmp(g_status_last_key, key) == 0) goto out;
    if (!path_is_dir(ZD_CONFIG_DIR)) goto out;
    char *text = zd_watch_render_status(&g_watch_status, &st, gen);
    if (write_replace(ZD_CONFIG_DIR, "watcher.status", text, strlen(text))) {
        free(g_status_last_key);
        g_status_last_key = key;
        key = NULL;
    } else {
        LOGD("watcher status not written: %s", strerror(errno));
        char *tmp = path_join(ZD_CONFIG_DIR, "watcher.status.tmp");
        unlink(tmp);
        free(tmp);
    }
    free(text);
out:
    pthread_mutex_unlock(&g_status_write_lock);
    free(key);
}

static void reload_denylist_mode(void) {
    size_t n = 0;
    char *t = read_text(ZD_CONFIG_PATH, &n);
    uint8_t mode = zd_parse_denylist_mode(t ? t : "", t ? n : 0);
    free(t);
    if (atomic_exchange(&g_denylist_mode, mode) != mode) {
        LOGI("denylist_mode is now %u", mode);
        invalidate_process_flag_cache();
    }
}

static void on_batch(void *ctx, int trigger) {
    (void) ctx;
    // Publish first (generation up), then clear the cache.
    struct zd_rc r = zd_store_reconcile(zd_excl());
    bool root = zd_root_policy_event();
    if (root || zd_rc_changed(r)) invalidate_process_flag_cache();
    atomic_store(&g_cache_allowed, true);
    reload_denylist_mode();
    write_watcher_status(true);
    LOGD("config.prop/packages.list %s: %s",
         trigger == TRIG_INITIAL ? "Initial" : trigger == TRIG_FULL ? "Full" : "Events", zd_rc_code(r));
}

static void on_failure(void *ctx) {
    (void) ctx;
    atomic_store(&g_cache_allowed, false);
    zd_store_set_degraded(zd_excl(), true);
    invalidate_process_flag_cache();
    write_watcher_status(true);
    LOGW("config watcher unavailable; reading config.prop per request");
}

// The event-driven config.prop watcher (also packages.list, best effort). Without inotify the
// daemon serves every exclusion lookup with a fresh read and does not use the shared cache.
static void spawn_config_watcher(void) {
    static atomic_bool started;
    if (atomic_exchange(&started, true)) return;
    atomic_store(&g_watch_status_set, true);
    struct zd_watch_hooks h = {on_batch, on_failure, NULL};
    zd_watch_spawn(ZD_CONFIG_PATH, ZD_PACKAGES_LIST_PATH, zd_root_policy_file(), &h, &g_watch_status, zd_inotify_init);
}

// ---------------------------------------------------------------------------------------------
// Modules

static const char *get_arch(void) {
    char abi[92];
    zd_get_property("ro.product.cpu.abi", abi);
    if (strstr(abi, "arm")) return ZD_LP("armeabi-v7a", "arm64-v8a");
    if (strstr(abi, "x86")) return ZD_LP("x86", "x86_64");
    if (strstr(abi, "riscv64")) return "riscv64";
    fail("Unsupported system architecture: %s", abi);
    return NULL;
}

// Kernels before 3.17 (no memfd_create) or with a partial backport: an unlinked file in the
// work directory instead. It cannot be sealed, so create_library_fd hands it out read-only.
// The ".<name>." form is ZKD_*_MODULE_FALLBACK_MAPS_PREFIX, which the injector scrubs from maps.
static int library_tmpfile(const char *name) {
    char *p = xasprintf("%s/.%s.XXXXXX", g_tmp, name);
    int fd = mkostemp(p, O_CLOEXEC);
    if (fd >= 0) unlink(p);
    free(p);
    return fd;
}

// A sealed, read-only memfd holding the library, so it cannot be changed after loading.
static int create_library_fd(const char *path, const char *name) {
    int mfd = memfd(name);
    if (mfd < 0 && (errno == ENOSYS || errno == EINVAL)) mfd = library_tmpfile(name);
    if (mfd < 0) return -1;
    int in = open(path, O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        int e = errno;
        close(mfd);
        errno = e;
        return -1;
    }
    char *buf = malloc(64 * 1024);
    if (buf == NULL) abort();
    bool ok = true;
    for (;;) {
        ssize_t r = read(in, buf, 64 * 1024);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            ok = false;
            break;
        }
        if (r == 0) break;
        if (!zd_write_all(mfd, buf, (size_t) r)) {
            ok = false;
            break;
        }
    }
    int e = errno;
    free(buf);
    close(in);
    if (!ok) {
        close(mfd);
        errno = e;
        return -1;
    }
    if (fcntl(mfd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL) == 0)
        return mfd;
    LOGW("Failed to add seals : %s", strerror(errno)); // ignored for compatibility
    // Unsealed (the work-directory file, or a memfd without sealing): hand out a read-only
    // descriptor instead, so no receiver can change the code, and Zygote, which may not
    // write system_file, can still accept it over SCM_RIGHTS.
    char pp[32];
    snprintf(pp, sizeof pp, "/proc/self/fd/%d", mfd);
    int ro = open(pp, O_RDONLY | O_CLOEXEC);
    e = errno;
    close(mfd);
    errno = e;
    return ro;
}

static char *entry_name(const char *d_name) {
    // A name that is not UTF-8 reads as "" (OsString::into_string().unwrap_or_default()).
    return xstrdup(utf8_valid(d_name, strlen(d_name)) ? d_name : "");
}

static void snap_put(struct snapshot *s) {
    if (s == NULL || atomic_fetch_sub(&s->refs, 1) != 1) return;
    for (size_t i = 0; i < s->n; i++) {
        free(s->m[i].name);
        close(s->m[i].lib_fd);
        if (s->m[i].companion >= 0) close(s->m[i].companion);
        pthread_mutex_destroy(&s->m[i].lock);
    }
    free(s);
}

// The live snapshot pointer, for comparison only (no reference taken).
static struct snapshot *snap_current(void) {
    pthread_mutex_lock(&g_snap_lock);
    struct snapshot *s = g_snap;
    pthread_mutex_unlock(&g_snap_lock);
    return s;
}

static struct snapshot *snap_get(void) {
    pthread_mutex_lock(&g_snap_lock);
    struct snapshot *s = g_snap;
    atomic_fetch_add(&s->refs, 1);
    pthread_mutex_unlock(&g_snap_lock);
    return s;
}

// Scans the module directory. NULL (error in t_err) when it exists but cannot be read: a
// refresh must not retire every live module and call it success.
static struct snapshot *load_modules(void) {
    const char *arch = get_arch();
    if (arch == NULL) return NULL;
    LOGD("Daemon architecture: %s", arch);
    size_t cap = 8, n = 0;
    struct snapshot *s = calloc(1, sizeof(*s) + cap * sizeof(struct module));
    if (s == NULL) abort();
    atomic_init(&s->refs, 1);
    DIR *d = opendir(ZD_MODULES_DIR);
    if (d == NULL) {
        if (errno == ENOENT) {
            LOGW("No module directory at %s", ZD_MODULES_DIR);
            return s;
        }
        fail("Failed to read %s: %s", ZD_MODULES_DIR, strerror(errno));
        free(s);
        return NULL;
    }
    char *so = xasprintf("zygisk/%s.so", arch);
    size_t cn = 0;
    char *cfg = read_text(ZD_CONFIG_PATH, &cn);
    const bool anon = cfg && zd_cfg_pick(cfg, cn, "anonymous_memory=1\0") == 0;  // as the loader reads it
    free(cfg);
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *dir = path_join(ZD_MODULES_DIR, e->d_name);
        char *so_path = path_join(dir, so), *dis = path_join(dir, "disable"), *rem = path_join(dir, "remove");
        char *name = entry_name(e->d_name);
        bool skip = !path_exists(so_path) || path_exists(rem), off = path_exists(dis);
        if (!skip && is_suspended(name)) {
            LOGW("Skipping module `%s`: suspended for this boot by the crash guard", name);
            skip = true;
        }
        if (!skip) {
            LOGI("Loading module `%s`...", name);
            int fd = create_library_fd(so_path, ZYGISK_MODULE_MEMFD_NAME);
            if (fd < 0) {
                LOGW("Failed to create memfd for `%s`: %s", name, strerror(errno));
            } else {
                if (n == cap) {
                    cap *= 2;
                    s = realloc(s, sizeof(*s) + cap * sizeof(struct module));
                    if (s == NULL) abort();
                }
                s->m[n].name = name;
                name = NULL;
                s->m[n].lib_fd = fd;
                s->m[n].companion = -1;
                s->m[n].kb = zd_elf_dirty_kb(fd, (size_t) sysconf(_SC_PAGESIZE), anon);
                s->m[n].off = off;
                atomic_init(&s->m[n].dormant, false);
                n++;
            }
        }
        free(name), free(dir), free(so_path), free(dis), free(rem);
    }
    closedir(d);
    free(so);
    // Disabled modules go last, so the old ReadModules can list the enabled prefix with the same indices.
    for (size_t i = 0, on = 0; i < n; i++)
        if (!s->m[i].off) {
            struct module t = s->m[i];
            memmove(&s->m[on + 1], &s->m[on], (i - on) * sizeof(t));
            s->m[on++] = t;
        }
    for (size_t i = 0; i < n; i++) pthread_mutex_init(&s->m[i].lock, NULL);
    s->n = n;
    return s;
}

static const char *arch_name(void) {
#if defined(__aarch64__)
    return "aarch64";
#elif defined(__arm__)
    return "arm";
#elif defined(__x86_64__)
    return "x86_64";
#elif defined(__i386__)
    return "x86";
#elif defined(__riscv)
    return "riscv64";
#else
    return "unknown";
#endif
}

static void tokens(const char *line, size_t len, struct strv *out) {
    const char *cur = line, *tok;
    size_t tl;
    while (next_token(&cur, line + len, &tok, &tl)) strv_push_n(out, tok, tl);
}

// Sends the module list and device facts to the controller (the monitor) as one datagram.
static bool send_startup_info(const struct snapshot *s) {
    struct sb info = {0};
    int32_t code;
    int root = zd_root_get();
    if (root == ROOT_APATCH || root == ROOT_KERNELSU || root == ROOT_MAGISK) {
        code = DAEMON_SET_INFO;
        struct sb list = {0};
        size_t count = 0;
        for (size_t i = 0; i < s->n; i++) {
            if (s->m[i].off) continue;
            if (count++) sb_addc(&list, ',');
            zd_module_json(&list, s->m[i].name, "zygisk", "zygote", false);
        }
        // Zygisk Next modules (zn_modules.txt).
        size_t zcn = 0;
        char *zcfg = read_text(ZD_CONFIG_PATH, &zcn);
        const bool zn_services = zcfg && zd_parse_zn_services(zcfg, zcn);
        free(zcfg);
        DIR *d = opendir(ZD_MODULES_DIR);
        struct dirent *e;
        while (d && (e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            char *dir = path_join(ZD_MODULES_DIR, e->d_name);
            char *zn = path_join(dir, "zn_modules.txt"), *dis = path_join(dir, "disable"), *rem = path_join(dir, "remove");
            if (path_exists(zn) && !path_exists(dis) && !path_exists(rem)) {
                char *name = entry_name(e->d_name);
                size_t n = 0;
                char *content = read_text(zn, &n);
                if (content == NULL) content = xstrdup(""), n = 0;
                bool companion = false;
                const char *cur = content, *end = content + n, *l;
                size_t len;
                while (next_line(&cur, end, &l, &len)) {
                    struct strv t = {0};
                    tokens(l, len, &t);
                    if (t.n >= 2 && strv_has(&t, "companion")) companion = true;
                    strv_free(&t);
                }
                // Targets that never get a plan (native services while zn_services is off, init
                // always): say so instead of listing them as if they would load.
                struct strv unsupported = {0};
                char *target = zd_zn_describe_ex(content, n, zn_services, &unsupported);
                for (size_t i = 0; i < unsupported.n; i++)
                    LOGW("ZN module %s: target `%s` is unsupported (%s)", name, unsupported.v[i],
                         zn_services ? "init is never injected"
                                     : "Zygote and hyos_spawner only; zn_services=1 adds native services");
                if (count++) sb_addc(&list, ',');
                zd_module_json(&list, name, "next", target, companion);
                strv_free(&unsupported);
                free(target), free(content), free(name);
            }
            free(dir), free(zn), free(dis), free(rem);
        }
        if (d) closedir(d);
        struct utsname u;
        const char *kernel = "Unknown";
        const char *rel = NULL;
        size_t rl = 0;
        if (uname(&u) == 0) {
            rel = u.release;
            rl = strnlen(u.release, sizeof(u.release));
            if (utf8_valid(rel, rl)) {
                trim(&rel, &rl);
                if (rl) kernel = NULL;
            }
        }
        char sdk[92], abi[92];
        zd_get_property("ro.build.version.sdk", sdk);
        zd_get_property("ro.product.cpu.abi", abi);
        sb_addf(&info, "root_implementation=%s\nmodules_count=%zu\nmodules_list=[%s]\ndevice_kernel=",
                zd_root_name(root), count, sb_str(&list));
        if (kernel) sb_adds(&info, kernel);
        else sb_add(&info, rel, rl);
        sb_addf(&info, "\ndevice_sdk=%s\ndevice_abi=%s (%s)", sdk, abi, arch_name());
        sb_free(&list);
    } else {
        code = DAEMON_SET_ERROR_INFO;
        sb_addf(&info, "root_implementation=Invalid(%s)", zd_root_name(root));
    }
    struct sb msg = {0};
    uint32_t len = (uint32_t) info.len + 1;
    sb_add(&msg, &code, 4);
    sb_add(&msg, &len, 4);
    sb_add(&msg, sb_str(&info), info.len);
    sb_addc(&msg, '\0');
    bool ok = zd_unix_datagram_sendto(g_controller, msg.p, msg.len);
    if (!ok) fail("Failed to send startup info to controller: %s", strerror(errno));
    sb_free(&msg);
    sb_free(&info);
    return ok;
}

static void reap_companions(void) {
    pthread_mutex_lock(&g_pending_lock);
    size_t w = 0;
    for (size_t i = 0; i < g_pending_n; i++) {
        int st;
        pid_t r = waitpid(g_pending[i], &st, WNOHANG);
        if (r == 0) {
            g_pending[w++] = g_pending[i];
        } else if (r > 0) {
            if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
                if (WIFEXITED(st)) LOGW("Companion %d exited: exit status: %d", g_pending[i], WEXITSTATUS(st));
                else LOGW("Companion %d exited: signal: %d", g_pending[i], WTERMSIG(st));
            }
        } else {
            LOGW("Cannot wait for companion %d: %s", g_pending[i], strerror(errno));
        }
    }
    g_pending_n = w;
    pthread_mutex_unlock(&g_pending_lock);
}

static void add_pending(pid_t pid) {
    pthread_mutex_lock(&g_pending_lock);
    if (g_pending_n == g_pending_cap) {
        g_pending_cap = g_pending_cap ? g_pending_cap * 2 : 8;
        g_pending = realloc(g_pending, g_pending_cap * sizeof(pid_t));
        if (g_pending == NULL) abort();
    }
    g_pending[g_pending_n++] = pid;
    pthread_mutex_unlock(&g_pending_lock);
}

static void zn_slot_put(struct zn_slot *s) {
    if (atomic_fetch_sub(&s->refs, 1) != 1) return;
    if (s->sock >= 0) close(s->sock);
    pthread_mutex_destroy(&s->lock);
    free(s->path);
    free(s);
}

static void zn_companions_clear(void) {
    pthread_mutex_lock(&g_zn_lock);
    for (size_t i = 0; i < g_zn_n; i++) zn_slot_put(g_zn[i]);
    g_zn_n = 0;
    pthread_mutex_unlock(&g_zn_lock);
}

static void debug_names(struct sb *b, const struct snapshot *s) {
    sb_addc(b, '[');
    for (size_t i = 0; i < s->n; i++) {
        if (i) sb_adds(b, ", ");
        sb_add_debug_str(b, s->m[i].name);
    }
    sb_addc(b, ']');
}

// Rescans and publishes; the new snapshot is complete before anything is published, so a scan
// that fails leaves the previous set live. One at a time: of two that overlap, the older scan
// could otherwise be published last.
static pthread_mutex_t g_refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static bool refresh_modules(void) {
    pthread_mutex_lock(&g_refresh_lock);
    struct snapshot *s = load_modules();
    if (s == NULL) {
        pthread_mutex_unlock(&g_refresh_lock);
        char cause[512];
        snprintf(cause, sizeof(cause), "%s", t_err);
        return fail("Failed to rescan the module directory: %s", cause);
    }
    // The status readout is written from what the daemon reports, so a refreshed set is
    // reported again.
    if (!send_startup_info(s)) LOGW("Failed to report the refreshed module list: %s", t_err);
    struct sb names = {0};
    debug_names(&names, s);
    size_t count = s->n;
    pthread_mutex_lock(&g_snap_lock);
    struct snapshot *old = g_snap;
    g_snap = s;
    pthread_mutex_unlock(&g_snap_lock);
    pthread_mutex_unlock(&g_refresh_lock);
    snap_put(old);
    skip_invalidate();
    request_module_report();
    zn_companions_clear();
    reap_companions();
    LOGI("Module snapshot refreshed: %zu module(s) %s", count, sb_str(&names));
    sb_free(&names);
    release_free_memory();
    return true;
}

// ---------------------------------------------------------------------------------------------
// Companions

static const char *daemon_exe_path(void) { return g_self_exe ? g_self_exe : ZKD_DAEMON_BIN_BASE; }

// Spawns this binary as a companion holding one end of a socket pair, sends `setup`, and waits
// for the 1-byte answer. Returns the daemon's end (answer 1), -1 (answer 0: no entry point) or
// -2 (failure, message in t_err).
static int spawn_and_handshake(char *const *argv, const char *name, int lib_fd, const char *what) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
        fail("socketpair: %s", strerror(errno));
        return -2;
    }
    zd_set_timeouts(sv[0], COMPANION_HANDSHAKE_TIMEOUT_MS);
    char fdstr[16];
    snprintf(fdstr, sizeof(fdstr), "%d", sv[1]);
    char *args[6];
    size_t k = 0;
    for (; argv[k]; k++) args[k] = argv[k];
    args[k++] = fdstr;
    args[k] = NULL;
    // The socket is the one descriptor that survives exec.
    struct zd_spawn sp = {daemon_exe_path(), args, sv[1], STDIO_INHERIT, STDIO_INHERIT, STDIO_INHERIT};
    pid_t pid = zd_spawn(&sp, NULL);
    int e = errno;
    // The companion owns its copy now; keeping ours would deny the EOF the read below needs
    // when a companion dies before answering.
    close(sv[1]);
    if (pid < 0) {
        close(sv[0]);
        fail("Failed to spawn %s: %s", what, strerror(e));
        return -2;
    }
    uint8_t r;
    if (name != NULL && (!zd_write_string(sv[0], name, strlen(name)) || !zd_send_fd(sv[0], lib_fd))) {
        fail("%s", strerror(errno));
    } else if (!zd_read_u8(sv[0], &r)) {
        fail("%s", errno ? strerror(errno) : "failed to fill whole buffer");
    } else if (r > 1) {
        fail("Invalid response from %s setup", what);
    } else {
        add_pending(pid);
        if (r == 1) {
            zd_set_timeouts(sv[0], 0);
            return sv[0];
        }
        close(sv[0]);
        return -1;
    }
    // Hung in a library's constructor, for one: left alone, each later request would add another
    // root process like it. Killed before it is queued, so nobody can have reaped the pid yet.
    kill(pid, SIGKILL);
    add_pending(pid);
    close(sv[0]);
    return -2;
}

static int spawn_companion(const struct module *m) {
    // argv[0] names the module, not the daemon: a companion's command line is one of the few
    // strings of ours a scan can reach, and "zygiskd-<module>" is the shape every ptrace-based
    // provider prints. The module's own name stays, so the logs still say whose companion it is.
    char *arg0 = xasprintf("kzc-%s", m->name);
    char *argv[] = {arg0, "companion", NULL};
    int r = spawn_and_handshake(argv, m->name, m->lib_fd, "companion");
    free(arg0);
    return r;
}

static int spawn_zn_companion(const char *lib) {
    reap_companions();
    char *argv[] = {"kzc-zn", "zn-companion", (char *) lib, NULL};
    return spawn_and_handshake(argv, NULL, -1, "ZN companion");
}

// The canonical library must be an active ZN module's, declared with `companion` in its
// zn_modules.txt: no arbitrary .so is ever loaded as root.
static bool is_allowed_zn_companion(const char *canonical_lib) {
    DIR *d = opendir(ZD_MODULES_DIR);
    if (d == NULL) return false;
    bool allowed = false;
    struct dirent *e;
    while (!allowed && (e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *dir = path_join(ZD_MODULES_DIR, e->d_name);
        char *dis = path_join(dir, "disable"), *rem = path_join(dir, "remove"), *zn = path_join(dir, "zn_modules.txt");
        size_t n = 0;
        char *content = NULL, *canon_mod = NULL;
        if (!path_exists(dis) && !path_exists(rem) && (content = read_text(zn, &n)) != NULL &&
            (canon_mod = realpath(dir, NULL)) != NULL && path_starts_with(canonical_lib, canon_mod) &&
            strcmp(canonical_lib, canon_mod) != 0) {
            const char *cur = content, *end = content + n, *l;
            size_t len;
            while (!allowed && next_line(&cur, end, &l, &len)) {
                struct strv t = {0};
                tokens(l, len, &t);
                bool comp = false;
                for (size_t i = 1; t.n >= 3 && i + 1 < t.n; i++)
                    if (strcmp(t.v[i], "companion") == 0) comp = true;
                if (comp) {
                    char *cand = path_join(dir, t.v[t.n - 1]);
                    char *res = realpath(cand, NULL);
                    allowed = res != NULL && strcmp(res, canonical_lib) == 0;
                    free(res), free(cand);
                }
                strv_free(&t);
            }
        }
        free(content), free(canon_mod), free(dir), free(dis), free(rem), free(zn);
    }
    closedir(d);
    return allowed;
}

// Hands `client` to the ZN companion of `lib`, spawning or respawning it. true: the companion
// owns the 1-byte readiness ack now; false: the caller fails the client.
static bool dispatch_zn_companion_fd(const char *lib, int client) {
    // Only a per-module lock is held while spawning, so one companion does not block others.
    pthread_mutex_lock(&g_zn_lock);
    struct zn_slot *s = NULL;
    for (size_t i = 0; i < g_zn_n && !s; i++)
        if (strcmp(g_zn[i]->path, lib) == 0) s = g_zn[i];
    if (s == NULL) {
        s = calloc(1, sizeof(*s));
        if (s == NULL) abort();
        atomic_init(&s->refs, 1);
        pthread_mutex_init(&s->lock, NULL);
        s->sock = -1;
        s->path = xstrdup(lib);
        if (g_zn_n == g_zn_cap) {
            g_zn_cap = g_zn_cap ? g_zn_cap * 2 : 8;
            g_zn = realloc(g_zn, g_zn_cap * sizeof(*g_zn));
            if (g_zn == NULL) abort();
        }
        g_zn[g_zn_n++] = s;
    }
    atomic_fetch_add(&s->refs, 1);
    pthread_mutex_unlock(&g_zn_lock);

    pthread_mutex_lock(&s->lock);
    if (s->sock >= 0 && !zd_is_socket_alive(s->sock)) {
        LOGW("ZN companion for `%s` appears to have crashed.", lib);
        close(s->sock);
        s->sock = -1;
    }
    if (s->sock < 0) {
        int r = spawn_zn_companion(lib);
        if (r >= 0) {
            LOGV("Spawned new ZN companion for `%s`.", lib);
            s->sock = r;
        } else if (r == -1) {
            LOGW("ZN module `%s` does not have a companion entry point.", lib);
        } else {
            LOGW("Failed to spawn ZN companion for `%s`: %s", lib, t_err);
        }
    }
    bool ok = false;
    if (s->sock >= 0) {
        if (zd_send_fd(s->sock, client)) {
            ok = true;
        } else {
            LOGE("Failed to send ZN companion FD for `%s`: %s", lib, strerror(errno));
            // Drop the broken socket so the next request respawns cleanly.
            close(s->sock);
            s->sock = -1;
        }
    }
    pthread_mutex_unlock(&s->lock);
    zn_slot_put(s);
    return ok;
}

struct broker {
    int fd, cancel;
    char *lib;
};

static void *broker_thread(void *arg) {
    struct broker *b = arg;
    struct pollfd p[2] = {{b->fd, POLLIN, 0}, {b->cancel, POLLIN, 0}};
    for (;;) {
        p[0].revents = p[1].revents = 0;
        if (poll(p, 2, -1) < 0) {
            if (errno == EINTR) continue;
            LOGW("ZN companion broker poll failed for `%s`: %s", b->lib, strerror(errno));
            break;
        }
        if (p[1].revents != 0) {
            LOGD("ZN companion broker for `%s` superseded, exiting.", b->lib);
            break;
        }
        if (p[0].revents & (POLLERR | POLLNVAL)) {
            LOGW("ZN companion broker socket error for `%s` (revents=%#x)", b->lib, p[0].revents);
            break;
        }
        if (p[0].revents & POLLIN) {
            int client = zd_recv_fd_cloexec(b->fd);
            if (client >= 0) {
                if (!dispatch_zn_companion_fd(b->lib, client)) {
                    uint8_t nack = 0;
                    send(client, &nack, 1, MSG_NOSIGNAL | MSG_DONTWAIT);
                }
                close(client);
            } else {
                int e = errno;
                LOGW("ZN companion broker recv_fd failed for `%s`: %s", b->lib,
                     client == -2 ? "peer closed socket while receiving fd"
                     : client == -3 ? "control message truncated or contained extra fds"
                                    : strerror(e));
                if (client == -1 && e == EBADF) break;
            }
        }
    }
    close(b->fd);
    close(b->cancel);
    free(b->lib);
    free(b);
    return NULL;
}

static void set_broker(const char *lib, int cancel_w) {
    pthread_mutex_lock(&g_broker_lock);
    size_t i = 0;
    while (i < g_broker_path.n && strcmp(g_broker_path.v[i], lib) != 0) i++;
    if (i < g_broker_path.n) {
        close(g_broker_fd[i]); // wakes the superseded broker
        g_broker_fd[i] = cancel_w;
    } else {
        strv_push(&g_broker_path, lib);
        g_broker_fd = realloc(g_broker_fd, g_broker_path.cap * sizeof(int));
        if (g_broker_fd == NULL) abort();
        g_broker_fd[i] = cancel_w;
    }
    pthread_mutex_unlock(&g_broker_lock);
}

// ---------------------------------------------------------------------------------------------
// ZN plan and reports

static bool is_elf_matching_arch(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    uint8_t h[5];
    bool ok = zd_read_exact(fd, h, 5) && memcmp(h, "\x7f" "ELF", 4) == 0 && h[4] == ZD_LP(1, 2);
    close(fd);
    return ok;
}

struct plan_entry {
    char *lib;
    bool companion;
    int fd;
};

static bool process_matches(const char *first, const char *name, const char *path) {
    if (strncmp(first, "name=", 5) == 0) {
        const char *t = first + 5;
        if (strcmp(t, "zygote") == 0 || strcmp(t, "zygote64") == 0 || strcmp(t, "zygote32") == 0)
            return strstr(name, "zygote") || strstr(name, "app_process");
        return strcmp(name, t) == 0;
    }
    if (strncmp(first, "path=", 5) == 0) {
        if (strcmp(path, first + 5) == 0) return true;
        if (path[0] == '\0') return false;
        // A service path in zn_modules.txt may be a symlink (/system/bin/artd -> APEX) or the
        // process path may be one: compare what both resolve to.
        char *ct = realpath(first + 5, NULL), *cp = ct ? realpath(path, NULL) : NULL;
        bool same = ct && ((cp && strcmp(ct, cp) == 0) || strcmp(ct, path) == 0);
        free(ct), free(cp);
        return same;
    }
    return false;
}

// Native services (ZN_OTHER) cannot map a memfd made by the daemon in their own SELinux domain:
// the library goes to <work dir>/zn_libs as a system_file instead, read-only, and the descriptor
// of that file is handed out (NyaZygisk zygiskd.rs create_staged_library_fd). The name carries a
// hash of the source path, so two modules with the same file name never meet; the copy is made
// under a private name and renamed into place after it was opened, so a concurrent request never
// sees a half-written file.
static int create_staged_library_fd(const char *path) {
    static atomic_uint seq;
    static const char label[] = "u:object_r:system_file:s0";
    char *dir = xasprintf("%s/zn_libs", g_tmp);
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        int e = errno;
        free(dir);
        errno = e;
        return -1;
    }
    chmod(dir, 0555); // root writes through CAP_DAC_OVERRIDE
    lsetxattr(dir, "security.selinux", label, sizeof(label), 0);
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *c = (const unsigned char *) path; *c; c++) h = (h ^ *c) * 1099511628211ULL;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char *dst = xasprintf("%s/%016llx_%s", dir, (unsigned long long) h, base);
    char *tmp = xasprintf("%s/.%016llx_%s.new.%d.%u", dir, (unsigned long long) h, base, getpid(),
                          atomic_fetch_add(&seq, 1));
    free(dir);
    int fd = -1, in = open(path, O_RDONLY | O_CLOEXEC);
    int out = in < 0 ? -1 : open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    bool ok = out >= 0;
    char *buf = ok ? malloc(64 * 1024) : NULL;
    if (ok && buf == NULL) abort();
    while (ok) {
        ssize_t r = read(in, buf, 64 * 1024);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            ok = r == 0;
            break;
        }
        ok = zd_write_all(out, buf, (size_t) r);
    }
    free(buf);
    int e = errno;
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    if (ok) {
        chmod(tmp, 0644);
        lsetxattr(tmp, "security.selinux", label, sizeof(label), 0);
        fd = open(tmp, O_RDONLY | O_CLOEXEC);
        e = errno;
        if (fd >= 0 && rename(tmp, dst) != 0) {
            e = errno;
            close(fd);
            fd = -1;
        }
        if (fd >= 0) lsetxattr(dst, "security.selinux", label, sizeof(label), 0);
    }
    if (fd < 0) unlink(tmp);
    free(tmp), free(dst);
    errno = e;
    return fd;
}

static size_t scan_zn_modules(const char *name, const char *path, bool staged, struct plan_entry **out) {
    *out = NULL;
    size_t n = 0, cap = 0;
    DIR *d = opendir(ZD_MODULES_DIR);
    if (d == NULL) {
        LOGW("Failed to read modules directory for ZN: %s", strerror(errno));
        return 0;
    }
    struct strv seen = {0};
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *dir = path_join(ZD_MODULES_DIR, e->d_name);
        char *dis = path_join(dir, "disable"), *rem = path_join(dir, "remove"), *zn = path_join(dir, "zn_modules.txt");
        char *content = NULL;
        size_t clen = 0;
        if (!path_exists(zn) || path_exists(dis) || path_exists(rem) ||
            (utf8_valid(e->d_name, strlen(e->d_name)) && is_suspended(e->d_name))) {
            goto next;
        }
        if ((content = read_text(zn, &clen)) == NULL) {
            LOGW("Failed to read %s: %s", zn, strerror(errno));
            goto next;
        }
        const char *cur = content, *end = content + clen, *l;
        size_t len;
        while (next_line(&cur, end, &l, &len)) {
            struct strv t = {0};
            tokens(l, len, &t);
            if (t.n < 2 || !process_matches(t.v[0], name, path)) {
                strv_free(&t);
                continue;
            }
            bool companion = false;
            for (size_t i = 1; i + 1 < t.n; i++)
                if (strcmp(t.v[i], "companion") == 0) companion = true;
            char *cand = path_join(dir, t.v[t.n - 1]);
            char *canon_mod = realpath(dir, NULL), *canon_lib = canon_mod ? realpath(cand, NULL) : NULL;
            free(cand);
            strv_free(&t);
            if (canon_lib == NULL) {
                free(canon_mod);
                continue;
            }
            if (!path_starts_with(canon_lib, canon_mod) || strcmp(canon_lib, canon_mod) == 0) {
                LOGW("ZN module lib `%s` is outside module dir `%s`", canon_lib, canon_mod);
            } else if (!is_elf_matching_arch(canon_lib)) {
                LOGV("Skipping ZN module lib `%s`: architecture mismatch", canon_lib);
            } else if (!strv_has(&seen, canon_lib)) {
                int fd = staged ? create_staged_library_fd(canon_lib)
                                : create_library_fd(canon_lib, ZN_MODULE_MEMFD_NAME);
                if (fd < 0) {
                    LOGW("Failed to prepare a descriptor for ZN module `%s`: %s", canon_lib, strerror(errno));
                } else {
                    LOGD("ZN: prepared module `%s` for %s (companion=%s)", canon_lib, name,
                         companion ? "true" : "false");
                    strv_push(&seen, canon_lib);
                    if (n == cap) {
                        cap = cap ? cap * 2 : 4;
                        *out = realloc(*out, cap * sizeof(**out));
                        if (*out == NULL) abort();
                    }
                    (*out)[n++] = (struct plan_entry){xstrdup(canon_lib), companion, fd};
                }
            }
            free(canon_lib);
            free(canon_mod);
        }
    next:
        free(content), free(dir), free(dis), free(rem), free(zn);
    }
    closedir(d);
    strv_free(&seen);
    return n;
}

static int cmp_strp(const void *a, const void *b) { return strcmp(*(char *const *) a, *(char *const *) b); }

// zn_modules_state in the work directory: "<state> <path>" per reported library, sorted.
static void write_zn_state_file(void) {
    if (g_tmp == NULL) return;
    char **lines = calloc(g_zn_states_n + 1, sizeof(char *));
    if (lines == NULL) abort();
    for (size_t i = 0; i < g_zn_states_n; i++) {
        const struct zn_state *s = &g_zn_states[i];
        lines[i] = xasprintf("%s %s", s->failed > 0 ? "failed" : s->injected > 0 ? "injected" : "unknown", s->path);
    }
    qsort(lines, g_zn_states_n, sizeof(char *), cmp_strp);
    struct sb b = {0};
    for (size_t i = 0; i < g_zn_states_n; i++) {
        if (i) sb_addc(&b, '\n');
        sb_adds(&b, lines[i]);
        free(lines[i]);
    }
    sb_addc(&b, '\n');
    free(lines);
    char *target = xasprintf("%s/zn_modules_state", g_tmp);
    char *staging = xasprintf("%s.tmp", target);
    if (!write_file(staging, b.p, b.len) || rename(staging, target) != 0)
        LOGW("Failed to write %s: %s", target, strerror(errno));
    free(target), free(staging);
    sb_free(&b);
}

// ---------------------------------------------------------------------------------------------
// Action handlers: false = an error (in t_err) that ends the connection without a reply.

static bool trusted(int64_t peer) { return peer == 0 || peer == AID_SYSTEM; }

// Legitimate callers ask while still zygote/root; a specialized app must not probe other uids,
// so it gets an empty, uncached answer (gate).
static bool handle_get_process_flags(int fd) {
    uint32_t raw;
    RD(zd_read_u32(fd, &raw), "read uid");
    int32_t uid = (int32_t) raw;
    uint32_t flags = 0;
    bool kernel_owns = zd_kh_kernel_owns();
    // Magisk: a changed magisk.db or packages.list is read again first.
    if (zd_root_refresh()) invalidate_process_flag_cache();
    // The generations this answer is computed from (see cache_guard).
    uint64_t rgen = zd_root_generation(), gen = zd_store_generation(zd_excl());
    // Asked before the grant itself: one that ends in between is then not cached either.
    bool timed = zd_root_uid_grant_is_timed(uid);
    if (zd_root_uid_is_manager(uid)) {
        flags |= PROCESS_IS_MANAGER;
    } else {
        if (zd_root_uid_granted_root(uid)) flags |= PROCESS_GRANTED_ROOT;
        uint8_t mode = atomic_load(&g_denylist_mode);
        // denylist_mode 0 ignores the root manager's DenyList entirely.
        if (mode != DENYLIST_IGNORE && zd_root_uid_should_umount(uid)) {
            flags |= PROCESS_ON_DENYLIST;
            // What KernelSU's kernel_umount acts on at setuid; KriZygisk's own exclusion list
            // can also ask for unmounting, the kernel does not know it.
            if (kernel_owns) flags |= PROCESS_KERNEL_UNMOUNTS;
            // denylist_mode 1: unmount and load no module, as for an excluded app.
            if (atomic_load(&g_denylist_mode) == DENYLIST_UNMOUNT_SKIP) flags |= PROCESS_EXCLUDED;
        }
        if (uid >= 0) {
            struct zd_lookup lk = zd_store_lookup(zd_excl(), (uint32_t) uid);
            gen = lk.generation;
            // The lookup itself published a new list: cached answers of other uids are stale.
            if (zd_rc_changed(lk.result)) invalidate_process_flag_cache();
            if (zd_rc_changed(lk.result) || lk.result.kind == RC_ERROR) write_watcher_status(false);
            if (lk.unmount >= 0) {
                // v4.7: an app on KriZygisk's own exclusion list never loads a module, whatever
                // denylist_mode says (v4.5 to v4.7 let mode 2 load them). Where the kernel or
                // the root manager already reverts the app's mounts (KernelSU kernel_umount,
                // SUSFS), unmounting was all the list could add, so excluding an app changed
                // nothing; now it keeps every module out of it. exclude_unmount=1 still adds
                // KriZygisk's own unmount for apps nothing else unmounts.
                if (lk.unmount) flags |= PROCESS_ON_DENYLIST;
                flags |= PROCESS_EXCLUDED;
            }
        }
    }
    if (atomic_load(&g_want_report)) flags |= PROCESS_WANT_MODULE_REPORT;
    if (kernel_owns) flags |= PROCESS_KERNEL_HIDING;
    switch (zd_root_get()) {
        case ROOT_APATCH: flags |= PROCESS_ROOT_IS_APATCH; break;
        case ROOT_KERNELSU: flags |= PROCESS_ROOT_IS_KSU; break;
        case ROOT_MAGISK: flags |= PROCESS_ROOT_IS_MAGISK; break;
        default: break; // no flag for None, TooOld or Multiple
    }
    LOGV("Flags for UID %d: %#x", uid, flags);
    WR(zd_write_u32(fd, flags));
    if (uid >= 0 && !timed)
        cache_process_flags((uint32_t) uid, flags, gen + rgen);
    return true;
}

// Only zygote/root mid-specialize needs these (setns needs CAP_SYS_ADMIN anyway; gate).
static bool handle_update_mount_namespace(int fd) {
    uint8_t type;
    RD(zd_read_u8(fd, &type), "read namespace");
    if (type > NS_ROOT) return fail("Invalid MountNamespace value: %u", type);
    if (type == NS_CLEAN) zd_ns_clean_refresh();
    void *ref;
    int ns = zd_ns_get(type, &ref);
    if (ns >= 0) {
        bool ok = zd_write_u8(fd, 1) && zd_send_fd(fd, ns);
        int e = errno;
        zd_ns_put(ref);
        if (!ok) return fail("write: %s", strerror(e));
    } else {
        LOGW("Namespace %s is not cached yet.", type == NS_CLEAN ? "Clean" : "Root");
        WR(zd_write_u8(fd, 0));
    }
    return true;
}

// The module is not disabled/removed/dormant now. *flipped: its zygisk/dormant marker appeared or
// went away since the last look.
static bool module_live(struct module *m, bool *flipped) {
    char *d = path_join(ZD_MODULES_DIR, m->name), *x = path_join(d, "disable"), *r = path_join(d, "remove");
    bool ok = !path_exists(x) && !path_exists(r);
    free(x), free(r);
    if (ok) {
        // Contract C-A: the module asked not to be loaded into apps; live, no reboot.
        x = path_join(d, "zygisk/dormant");
        bool z = path_exists(x);
        free(x);
        if (atomic_exchange(&m->dormant, z) != z) *flipped = true;
        ok = !z;
    } else if (atomic_exchange(&m->dormant, false)) {
        *flipped = true; // disabled/removed while dormant: drop the stale dormant.<id> line
    }
    free(d);
    return ok;
}

// The live decision: module_live and both scope files allow it. sc[] holds scope.prop and
// scope.auto, read once per request (NULL: missing, allows).
static bool module_allowed(struct module *m, uint32_t uid, char *const sc[2], const size_t scn[2], bool *flipped) {
    bool ok = module_live(m, flipped);
    for (int i = 0; ok && i < 2; i++)
        if (sc[i]) ok = zd_scope_allows(sc[i], scn[i], m->name, uid % 100000);
    return ok;
}

// dormant.<id> in modules.status for starts that skipped ReadModules (none of them looks).
static void refresh_dormant(void) {
    struct snapshot *s = snap_get();
    bool flipped = false;
    for (size_t i = 0; i < s->n; i++) module_live(&s->m[i], &flipped);
    snap_put(s);
    if (flipped) write_modules_status();
}

static bool handle_read_modules(int fd, bool by_uid) {
    uint32_t uid = 0;
    if (by_uid) RD(zd_read_u32(fd, &uid), "read uid");
    // Every injected process comes through here, which keeps a companion that died between
    // refreshes from staying a zombie for long.
    reap_companions();
    // No periodic request_module_report() here: it cleared the whole uid->flags cache. The
    // injector reports on its own from one app start in 64 (by pid), which keeps costs current.
    // An older injector still running in Zygote after a hot install reports only when asked:
    // its costs refresh on a module refresh or once Zygote restarts with the new injector.
    // One snapshot for the whole reply: the count always matches the entries. With a uid every
    // entry is still sent (its index names it in companion requests), the fd only if allowed.
    char *sc[2] = {NULL, NULL};
    size_t scn[2] = {0, 0};
    struct zkd_scope_key key[2];
    bool keyed = true;
    for (int i = 0; by_uid && i < 2; i++) {
        char *p = path_join(ZD_CONFIG_DIR, i ? "scope.auto" : "scope.prop");
        keyed &= zkd_scope_key_of(p, &key[i]); // before the text, never after (skip_publish)
        sc[i] = read_file(p, &scn[i], 65536, NULL);
        free(p);
    }
    // git's racy timestamp rule: a file changed within a coarse clock tick (up to 10 ms) of now
    // can change again, after this read, keeping inode, size and ctime: its key would not show it.
    // Such a file publishes nothing (the injector keeps asking) until it is older.
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    const int64_t now_ns = (int64_t) ts.tv_sec * 1000000000 + ts.tv_nsec;
    for (int i = 0; by_uid && i < 2; i++) keyed &= key[i].ctime_ns <= now_ns - ZD_SCOPE_RACY_NS;
    struct snapshot *s = snap_get();
    // Before the reply: once a ReadModulesUid returns, the map for these files is published.
    if (by_uid && keyed) skip_publish(s, key, sc, scn);
    size_t n = s->n;
    while (!by_uid && n && s->m[n - 1].off) n--;
    bool ok = zd_write_usize(fd, n), flipped = false;
    for (size_t i = 0; ok && i < n; i++) {
        bool allow = !by_uid || module_allowed(&s->m[i], uid, sc, scn, &flipped);
        ok = zd_write_string(fd, s->m[i].name, strlen(s->m[i].name)) && (!by_uid || zd_write_u8(fd, allow)) &&
             (!allow || zd_send_fd(fd, s->m[i].lib_fd));
    }
    int e = errno;
    snap_put(s);
    free(sc[0]), free(sc[1]);
    if (flipped) write_modules_status();
    if (!ok) return fail("write: %s", strerror(e));
    return true;
}

static bool handle_request_companion_socket(int fd) {
    size_t index;
    RD(zd_read_usize(fd, &index), "read index");
    struct snapshot *s = snap_get();
    if (index >= s->n) {
        // The index comes from an earlier ReadModules; tell the client no companion is
        // available rather than dropping the connection.
        LOGW("Module index %zu is out of range (%zu)", index, s->n);
        snap_put(s);
        WR(zd_write_u8(fd, 0));
        return true;
    }
    struct module *m = &s->m[index];
    pthread_mutex_lock(&m->lock);
    if (m->companion >= 0 && !zd_is_socket_alive(m->companion)) {
        LOGE("Companion for module `%s` appears to have crashed.", m->name);
        close(m->companion);
        m->companion = -1;
    }
    if (m->companion < 0) {
        int r = spawn_companion(m);
        if (r >= 0) {
            LOGV("Spawned new companion for `%s`.", m->name);
            m->companion = r;
        } else if (r == -1) {
            LOGW("Module `%s` does not have a companion entry point.", m->name);
        } else {
            LOGW("Failed to spawn companion for `%s`: %s", m->name, t_err);
        }
    }
    bool ok = true;
    if (m->companion >= 0) {
        // No daemon timeouts on a socket handed to a long-lived companion.
        zd_set_timeouts(fd, 0);
        if (!zd_send_fd(m->companion, fd)) {
            LOGE("Failed to send companion socket FD for module `%s`: %s", m->name, strerror(errno));
            ok = zd_write_u8(fd, 0);
        }
        // On success the companion itself answers the client.
    } else {
        ok = zd_write_u8(fd, 0);
    }
    int e = errno;
    pthread_mutex_unlock(&m->lock);
    snap_put(s);
    if (!ok) return fail("write: %s", strerror(e));
    return true;
}

static bool handle_request_zn_companion_socket(int fd) {
    size_t len;
    char *raw = zd_read_string(fd, &len);
    if (raw == NULL) return fail("read string: %s", io_str());
    char *lib = canonicalize_n(raw, len);
    if (lib == NULL || !is_allowed_zn_companion(lib)) {
        LOGW("RequestZnCompanionSocket: rejecting unregistered ZN companion `%s`", raw);
        free(raw), free(lib);
        WR(zd_write_u8(fd, 0));
        return true;
    }
    free(raw);
    zd_set_timeouts(fd, 0);
    bool ok = dispatch_zn_companion_fd(lib, fd);
    free(lib);
    // On success the companion itself writes the readiness ack.
    if (!ok) WR(zd_write_u8(fd, 0));
    return true;
}

static bool handle_register_zn_companion_broker(int fd) {
    size_t len;
    char *raw = zd_read_string(fd, &len);
    if (raw == NULL) return fail("read string: %s", io_str());
    int broker = zd_recv_fd_cloexec(fd);
    if (broker < 0) {
        free(raw);
        return fail("RegisterZnCompanionBroker: failed to receive broker FD");
    }
    char *lib = canonicalize_n(raw, len);
    bool reply_ok = true;
    if (lib == NULL || !is_allowed_zn_companion(lib)) {
        LOGW("RegisterZnCompanionBroker: rejecting unregistered ZN companion `%s`", raw);
        close(broker);
        reply_ok = zd_write_u8(fd, 0);
        goto out;
    }
    int type = 0;
    socklen_t tl = sizeof(type);
    if (getsockopt(broker, SOL_SOCKET, SO_TYPE, &type, &tl) != 0 || type != SOCK_DGRAM) {
        LOGW("ZN broker FD for `%s` is not SOCK_DGRAM (type=%d)", lib, type);
        close(broker);
        reply_ok = zd_write_u8(fd, 0);
        goto out;
    }
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) {
        LOGW("RegisterZnCompanionBroker: pipe2 failed for `%s`: %s", lib, strerror(errno));
        close(broker);
        reply_ok = zd_write_u8(fd, 0);
        goto out;
    }
    struct broker *b = malloc(sizeof(*b));
    if (b == NULL) abort();
    b->fd = broker;
    b->cancel = p[0];
    b->lib = xstrdup(lib);
    if (zd_thread(broker_thread, b, 0, "zn-broker")) {
        // Replacing an earlier entry closes its write end, so a superseded broker (after a
        // hyos_spawner restart) exits.
        set_broker(lib, p[1]);
        LOGI("Registered ZN companion broker for `%s`", lib);
        reply_ok = zd_write_u8(fd, 1);
    } else {
        LOGW("Failed to spawn ZN companion broker thread for `%s`: %s", lib, strerror(errno));
        close(broker), close(p[0]), close(p[1]);
        free(b->lib);
        free(b);
        reply_ok = zd_write_u8(fd, 0);
    }
out:
    free(raw);
    free(lib);
    if (!reply_ok) return fail("write: %s", strerror(errno));
    return true;
}

static bool handle_get_module_dir(int fd) {
    size_t index;
    RD(zd_read_usize(fd, &index), "read index");
    struct snapshot *s = snap_get();
    if (index >= s->n) {
        size_t n = s->n;
        snap_put(s);
        return fail("Module index %zu is out of range (%zu)", index, n);
    }
    char *path = path_join(ZD_MODULES_DIR, s->m[index].name);
    snap_put(s);
    int dir = open(path, O_RDONLY | O_CLOEXEC);
    free(path);
    if (dir < 0) return fail("open module dir: %s", strerror(errno));
    bool ok = zd_send_fd(fd, dir);
    int e = errno;
    close(dir);
    if (!ok) return fail("send_fd: %s", strerror(e));
    return true;
}

// staged: GetZnFilePlan, asked by the injector for a native service (root only, gate table);
// the libraries come as files in zn_libs, and only with zn_services=1 in config.prop.
static bool handle_get_zn_plan(int fd, bool staged) {
    size_t nl, pl;
    char *name = zd_read_string(fd, &nl);
    if (name == NULL) return fail("read string: %s", io_str());
    char *path = zd_read_string(fd, &pl);
    if (path == NULL) {
        free(name);
        return fail("read string: %s", io_str());
    }
    LOGD("%s request for process: name=%s, path=%s", staged ? "GetZnFilePlan" : "GetZnPlan", name, path);
    // Zygisk only (config.prop zygisk_only=1, read at each request: Zygote starts and
    // hyos_spawner ask once each): an empty plan, so no ZN module, hook or companion anywhere.
    size_t cn = 0;
    char *cfg = read_text(ZD_CONFIG_PATH, &cn);
    bool zygisk_only = cfg && zd_parse_zygisk_only(cfg, cn);
    bool services_off = staged && !(cfg && zd_parse_zn_services(cfg, cn));
    free(cfg);
    struct plan_entry *v = NULL;
    size_t n = zygisk_only || services_off ? 0 : scan_zn_modules(name, path, staged, &v);
    if (zygisk_only) LOGI("Zygisk only: no ZN module for %s", name);
    else if (services_off) LOGI("zn_services is off: no ZN module for native service %s", name);
    bool ok = zd_write_usize(fd, n);
    for (size_t i = 0; i < n; i++) {
        ok = ok && zd_write_string(fd, v[i].lib, strlen(v[i].lib)) && zd_write_u8(fd, v[i].companion ? 1 : 0) &&
             zd_send_fd(fd, v[i].fd);
        free(v[i].lib);
        close(v[i].fd);
    }
    int e = errno;
    free(v), free(name), free(path);
    if (!ok) return fail("write: %s", strerror(e));
    return true;
}

static bool handle_report_zn_module(int fd) {
    size_t len;
    char *raw = zd_read_string(fd, &len);
    if (raw == NULL) return fail("read string: %s", io_str());
    uint8_t injected;
    if (!zd_read_u8(fd, &injected)) {
        free(raw);
        return fail("read: %s", io_str());
    }
    // Only canonical paths inside the modules directory are tracked.
    char *modules = realpath(ZD_MODULES_DIR, NULL);
    if (modules == NULL) {
        free(raw);
        return fail("canonicalize %s: %s", ZD_MODULES_DIR, strerror(errno));
    }
    char *lib = canonicalize_n(raw, len);
    if (lib == NULL) {
        LOGW("ZN: ignoring report for unresolvable path `%s`", raw);
    } else if (!path_starts_with(lib, modules)) {
        LOGW("ZN: ignoring report for `%s` outside the modules directory", lib);
    } else {
        pthread_mutex_lock(&g_zn_state_lock);
        struct zn_state *st = NULL;
        for (size_t i = 0; i < g_zn_states_n && !st; i++)
            if (strcmp(g_zn_states[i].path, lib) == 0) st = &g_zn_states[i];
        if (st == NULL) {
            if (g_zn_states_n == g_zn_states_cap) {
                g_zn_states_cap = g_zn_states_cap ? g_zn_states_cap * 2 : 8;
                g_zn_states = realloc(g_zn_states, g_zn_states_cap * sizeof(*g_zn_states));
                if (g_zn_states == NULL) abort();
            }
            st = &g_zn_states[g_zn_states_n++];
            *st = (struct zn_state){xstrdup(lib), 0, 0};
        }
        if (injected) st->injected++;
        else st->failed++;
        LOGD("ZN: module `%s` %s (injected=%u, failed=%u)", lib, injected ? "injected" : "failed to load",
             st->injected, st->failed);
        write_zn_state_file();
        pthread_mutex_unlock(&g_zn_state_lock);
    }
    free(raw), free(lib), free(modules);
    WR(zd_write_u8(fd, 1));
    return true;
}

static bool handle_report_module_loads(int fd, bool cost) {
    size_t rl;
    char *reporter = zd_read_string(fd, &rl);
    if (reporter == NULL) return fail("read string: %s", io_str());
    size_t count;
    if (!zd_read_usize(fd, &count)) {
        free(reporter);
        return fail("read: %s", io_str());
    }
    if (count > 4096) {
        free(reporter);
        return fail("ReportModuleLoads: %zu entries", count);
    }
    struct snapshot *s = snap_get();
    struct zd_load_entry *results = NULL;
    size_t nr = 0;
    bool ok = true;
    for (size_t i = 0; i < count; i++) {
        size_t nl;
        char *name = zd_read_string(fd, &nl);
        uint8_t code;
        uint32_t us = 0;
        if (name == NULL || !zd_read_u8(fd, &code) || (cost && !zd_read_u32(fd, &us))) {
            fail("read: %s", io_str());
            free(name);
            ok = false;
            break;
        }
        bool served = false;
        uint32_t kb = 0;
        for (size_t k = 0; k < s->n && !served; k++)
            if ((served = strlen(s->m[k].name) == nl && memcmp(s->m[k].name, name, nl) == 0)) kb = s->m[k].kb;
        const char *what = zd_load_result_str(code);
        if (what && served) {
            results = realloc(results, (nr + 1) * sizeof(*results));
            if (results == NULL) abort();
            results[nr++] = (struct zd_load_entry){name, code, code == LOAD_SKIPPED ? 0 : us, kb};
            name = NULL;
        }
        free(name);
    }
    snap_put(s);
    if (!ok) {
        for (size_t i = 0; i < nr; i++) free(results[i].name);
        free(results);
        free(reporter);
        return false;
    }
    // A failure is noted once, when it first appears or its cause changes: not on every app launch.
    char **notes = NULL;
    size_t nn = 0;
    pthread_mutex_lock(&g_results_lock);
    for (size_t i = 0; i < nr; i++) {
        uint8_t code = results[i].code; // raw, before SKIPPED takes the last verdict
        if (code == LOAD_LOADED || code == LOAD_SKIPPED) continue;
        size_t k = 0;
        while (k < g_nresults && strcmp(results[i].name, g_results[k].name) != 0) k++;
        if (k < g_nresults && g_results[k].code == code) continue;
        notes = realloc(notes, (nn + 2) * sizeof(*notes));
        if (notes == NULL) abort();
        // reporter belongs to g_reporter after the unlock: format both lines here
        const char *what = zd_load_result_str(code);
        notes[nn++] = xasprintf("Module `%s` did not load in %s: %s", results[i].name, reporter, what);
        notes[nn++] = xasprintf("module %s did not load in %s: %s", results[i].name, reporter, what);
    }
    // Apps report later and replace the results: system_server's stay apart, as it reported them.
    if (strcmp(reporter, "system_server") == 0) {
        free(g_server);
        g_server = zd_server_status_text(results, nr);
    }
    // A process outside a module's scope says nothing new about it: keep the last real verdict and cost.
    for (size_t i = 0; i < nr; i++)
        for (size_t k = 0; k < g_nresults; k++) {
            if (strcmp(results[i].name, g_results[k].name) != 0) continue;
            if (results[i].code == LOAD_SKIPPED) results[i] = (struct zd_load_entry){results[i].name, g_results[k].code, g_results[k].us, results[i].kb};
            else if (results[i].us) results[i].us = zd_ema(g_results[k].us, results[i].us);
            else results[i].us = g_results[k].us;
            break;
        }
    for (size_t i = 0; i < g_nresults; i++) free(g_results[i].name);
    free(g_results);
    free(g_reporter);
    g_reporter = reporter;
    g_results = results;
    g_nresults = nr;
    pthread_mutex_unlock(&g_results_lock);
    for (size_t i = 0; i < nn; i += 2) {
        LOGW("%s", notes[i]);
        kmsg_note(notes[i + 1]);
        free(notes[i]), free(notes[i + 1]);
    }
    free(notes);
    write_modules_status();
    if (atomic_exchange(&g_want_report, false)) invalidate_process_flag_cache();
    WR(zd_write_u8(fd, 1));
    return true;
}

static pthread_mutex_t g_launch_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_launch_us[ZD_LAUNCH_WINDOW], g_launch_total;
static uint32_t g_launch_skipped; // samples of starts that loaded no module without asking (bit 31)
static atomic_uint g_ipc_total; // requests handled since start (ipc_total in launch.status)

static bool notify_controller(int32_t value) {
    if (!zd_unix_datagram_sendto(g_controller, &value, sizeof(value)))
        return fail("sendto controller: %s", strerror(errno));
    return true;
}

// Who may ask (G_TRUSTED: root or system; G_ROOT: root), and what a refused peer reads.
enum { G_TRUSTED = 1, G_ROOT = 2, G_U8 = 4, G_USIZE = 8, G_U32 = 16 };
static const uint8_t gate[ACTION_COUNT] = {
        [PING_HEARTBEAT] = G_TRUSTED,
        [GET_PROCESS_FLAGS] = G_ROOT | G_U32,
        [UPDATE_MOUNT_NAMESPACE] = G_ROOT | G_U8,
        [CACHE_MOUNT_NAMESPACE] = G_TRUSTED | G_U8,
        [READ_MODULES] = G_TRUSTED | G_USIZE,
        [GET_MODULE_DIR] = G_TRUSTED,
        [REQUEST_COMPANION_SOCKET] = G_TRUSTED | G_U8,
        [ZYGOTE_RESTART] = G_ROOT | G_U8,
        [SYSTEM_SERVER_STARTED_ACTION] = G_TRUSTED,
        [GET_SHARED_MEMORY_FD] = G_ROOT | G_U8,
        [GET_ZN_PLAN] = G_TRUSTED | G_USIZE,
        [REPORT_ZN_MODULE] = G_TRUSTED | G_U8,
        [REFRESH_MODULES] = G_ROOT | G_U8,
        [REGISTER_ZN_COMPANION_BROKER] = G_ROOT | G_U8,
        [REPORT_MODULE_LOADS] = G_TRUSTED | G_U8,
        [REPORT_LAUNCH_TIME] = G_ROOT,
        [READ_MODULES_UID] = G_TRUSTED | G_USIZE,
        [REPORT_MODULE_LOADS2] = G_TRUSTED | G_U8,
        [GET_ZN_FILE_PLAN] = G_ROOT | G_USIZE,
};
// Action names for the log, in action order (zd_nth).
static const char names[] =
        "PingHeartbeat\0GetProcessFlags\0CacheMountNamespace\0UpdateMountNamespace\0"
        "ReadModules\0RequestCompanionSocket\0GetModuleDir\0ZygoteRestart\0"
        "SystemServerStarted\0GetSharedMemoryFd\0RequestZnCompanionSocket\0GetZnPlan\0"
        "ReportZnModule\0RefreshModules\0RegisterZnCompanionBroker\0ReportModuleLoads\0"
        "ReportLaunchTime\0ReadModulesUid\0ReportModuleLoads2\0GetZnFilePlan";

static bool handle(int fd) {
    uint8_t action;
    RD(zd_read_u8(fd, &action), "read action");
    if (action >= ACTION_COUNT) return fail("Invalid daemon action code: %u", action);
    atomic_fetch_add_explicit(&g_ipc_total, 1, memory_order_relaxed);
    int64_t peer = zd_peer_uid(fd);
    char pb[32];
    LOGV("New daemon action: %s (peer_uid=%s)", zd_nth(names, action), peer_dbg(peer, pb));
    uint8_t g = gate[action];
    if ((g & G_ROOT && peer != 0) || (g & G_TRUSTED && !trusted(peer))) {
        LOGW("%s: rejecting request from %s peer %s", zd_nth(names, action),
             g & G_ROOT ? "non-root" : "untrusted", peer_dbg(peer, pb));
        if (g & G_U8) WR(zd_write_u8(fd, 0));
        if (g & G_USIZE) WR(zd_write_usize(fd, 0));
        if (g & G_U32) WR(zd_write_u32(fd, 0));
        return true;
    }
    switch (action) {
        case CACHE_MOUNT_NAMESPACE: {
            // Only zygote/root (for its own pid, before dropping privileges) and a
            // late-injected system_server get here (gate); nobody else may poison the cache.
            uint32_t pid;
            RD(zd_read_u32(fd, &pid), "read pid");
            zd_root_reassert_umount(); // a late stage or the manager may have flipped kernel_umount
            // Root first, then Clean, and the answer only once both are cached: the caller
            // waits for it (NyaZygisk 0840a99).
            bool ok = zd_ns_save((int32_t) pid, NS_ROOT) && zd_ns_save((int32_t) pid, NS_CLEAN);
            WR(zd_write_u8(fd, ok));
            return ok || fail("caching the mount namespaces failed");
        }
        case PING_HEARTBEAT: return notify_controller(ZYGOTE_INJECTED);
        case ZYGOTE_RESTART: {
            LOGI("Zygote restarted: resetting companions, namespaces and modules");
            zd_root_reassert_umount();
            zd_ns_reset();
            // Companions served a framework that no longer exists: drop them first and
            // unconditionally, so a failed rescan cannot strand them.
            struct snapshot *s = snap_get();
            for (size_t i = 0; i < s->n; i++) {
                pthread_mutex_lock(&s->m[i].lock);
                if (s->m[i].companion >= 0) close(s->m[i].companion);
                s->m[i].companion = -1;
                pthread_mutex_unlock(&s->m[i].lock);
            }
            snap_put(s);
            zn_companions_clear();
            pthread_mutex_lock(&g_results_lock);
            free(g_server);
            g_server = NULL;
            pthread_mutex_unlock(&g_results_lock);
            pthread_mutex_lock(&g_zn_state_lock);
            for (size_t i = 0; i < g_zn_states_n; i++) free(g_zn_states[i].path);
            g_zn_states_n = 0;
            write_zn_state_file();
            pthread_mutex_unlock(&g_zn_state_lock);
            // The only refresh a zygote restart gets, and the only safe point to swap the set:
            // a module index is only valid in the process that read the list.
            if (!refresh_modules()) LOGW("Serving the previous module snapshot: %s", t_err);
            WR(zd_write_u8(fd, 1)); // the tracer lets Zygote run on this answer
            return true;
        }
        case SYSTEM_SERVER_STARTED_ACTION: zd_root_reassert_umount(); return notify_controller(SYSTEM_SERVER_STARTED);
        case REFRESH_MODULES: {
            uint8_t ok = 1;
            if (!refresh_modules()) {
                LOGW("Failed to refresh the module snapshot: %s", t_err);
                ok = 0;
            }
            WR(zd_write_u8(fd, ok));
            return true;
        }
        case GET_PROCESS_FLAGS: return handle_get_process_flags(fd);
        case UPDATE_MOUNT_NAMESPACE: return handle_update_mount_namespace(fd);
        case READ_MODULES: return handle_read_modules(fd, false);
        case READ_MODULES_UID: return handle_read_modules(fd, true);
        case REQUEST_COMPANION_SOCKET: return handle_request_companion_socket(fd);
        case REQUEST_ZN_COMPANION_SOCKET: return handle_request_zn_companion_socket(fd);
        case GET_MODULE_DIR: return handle_get_module_dir(fd);
        case GET_SHARED_MEMORY_FD:
            if (g_shm.ok) {
                WR(zd_write_u8(fd, 1));
                WR(zd_send_fd(fd, g_shm.ro_fd));
            } else {
                WR(zd_write_u8(fd, 0));
            }
            return true;
        case GET_ZN_PLAN: return handle_get_zn_plan(fd, false);
        case GET_ZN_FILE_PLAN: return handle_get_zn_plan(fd, true);
        case REPORT_ZN_MODULE: return handle_report_zn_module(fd);
        case REPORT_MODULE_LOADS: return handle_report_module_loads(fd, false);
        case REPORT_MODULE_LOADS2: return handle_report_module_loads(fd, true);
        case REGISTER_ZN_COMPANION_BROKER: return handle_register_zn_companion_broker(fd);
        case REPORT_LAUNCH_TIME: {
            // K13: µs one sampled app start spent in KriZygisk before specializing (sent by
            // the app process while it is still Zygote's root child, without waiting).
            uint32_t us;
            RD(zd_read_u32(fd, &us), "read launch time");
            // Fewer app starts come through ReadModules now (skip map): keep companions reaped
            // and dormant.<id> current.
            reap_companions();
            refresh_dormant();
            pthread_mutex_lock(&g_launch_lock);
            // Bit 31: this start found no module for its app id in the skip map and did not ask.
            g_launch_skipped += us >> 31;
            g_launch_us[g_launch_total++ % ZD_LAUNCH_WINDOW] = us & ~(1u << 31);
            // shortcut: the file lags the ring by up to 3 samples after the first 4 (one write per
            // 4 instead of one per sample); write on every sample again if readers need it live.
            if (g_launch_total <= 4 || g_launch_total % 4 == 0) {
                char *base = zd_launch_status_text(g_launch_us, g_launch_total);
                char *text = xasprintf("%sipc_total=%u\nstatus_writes=%u\nskipped_samples=%u\nskip_publish_total=%u\n", base,
                                       atomic_load_explicit(&g_ipc_total, memory_order_relaxed),
                                       atomic_load_explicit(&zd_status_writes, memory_order_relaxed), g_launch_skipped,
                                       atomic_load_explicit(&g_skip_publish_total, memory_order_relaxed));
                write_replace(ZD_CONFIG_DIR, "launch.status", text, strlen(text));
                free(base), free(text);
            }
            pthread_mutex_unlock(&g_launch_lock);
            return true;
        }
        default: return fail("Invalid daemon action code: %u", action);
    }
}

static void handle_connection(void *ctx, intptr_t job) {
    (void) ctx;
    int fd = (int) job;
    zd_set_timeouts(fd, IPC_IO_TIMEOUT_MS);
    if (!handle(fd)) LOGW("Error handling connection: %s", t_err);
    close(fd);
}

// ---------------------------------------------------------------------------------------------
// Crash guard thread

struct guard_ctx {
    struct zd_cg_state state;
};

static void guard_libs(void *ctx, struct zd_libs *out) {
    (void) ctx;
    zd_cg_module_libraries(ZD_MODULES_DIR, out);
}

// Reads new tombstones of this boot when /data/tombstones changes (inotify, no timer) and
// suspends a module that crashed Zygote or system_server; the snapshot is then rebuilt.
static void *crash_guard_thread(void *arg) {
    struct guard_ctx *g = arg;
    uint64_t since = 0;
    bool has_since = zd_cg_boot_epoch(&since);
    struct zd_bid_index idx = {0};
    int watch = zd_cg_watch_dir(ZD_TOMBSTONE_DIR);
    if (watch < 0) LOGW("Crash guard: cannot watch %s: %s", ZD_TOMBSTONE_DIR, strerror(errno));
    for (;;) {
        size_t seen_before = g->state.seen.n;
        struct strv newly = {0};
        zd_cg_scan(ZD_TOMBSTONE_DIR, has_since, since, &g->state, guard_libs, NULL, &idx, &newly);
        if (newly.n) {
            for (size_t i = 0; i < newly.n; i++) {
                LOGW("Crash guard: `%s` crashed Zygote or system_server; suspended until reboot", newly.v[i]);
                char *note = xasprintf("crash guard suspended module %s until reboot", newly.v[i]);
                kmsg_note(note);
                free(note);
            }
            set_suspended(&g->state.suspended);
            write_modules_status();
            zd_cg_write_status(ZD_CONFIG_DIR, true, &g->state);
            if (!refresh_modules()) LOGW("Crash guard: module refresh failed: %s", t_err);
        } else if (g->state.seen.n != seen_before) {
            zd_cg_write_status(ZD_CONFIG_DIR, true, &g->state);
        }
        strv_free(&newly);
        if (watch < 0) break;
        if (!zd_cg_wait_events(watch)) {
            LOGW("Crash guard: watch stopped: %s", errno ? strerror(errno) : "unexpected end of file");
            break;
        }
    }
    if (watch >= 0) close(watch);
    zd_bid_index_free(&idx);
    zd_cg_state_free(&g->state);
    free(g);
    return NULL;
}

// This boot's crash-guard state, before the first module scan: a daemon restarted after a
// Zygote crash never serves a suspended module again.
static bool init_crash_guard(struct zd_cg_state *state) {
    size_t n = 0;
    char *cfg = read_text(ZD_CONFIG_PATH, &n);
    bool enabled = zd_cg_parse_enabled(cfg ? cfg : "", cfg ? n : 0);
    free(cfg);
    char *boot = zd_cg_read_boot_id();
    char *status = path_join(ZD_CONFIG_DIR, ZD_CG_STATUS_NAME);
    char *saved = read_text(status, &n);
    free(status);
    zd_cg_parse_status(saved ? saved : "", saved ? n : 0, boot, state);
    free(saved), free(boot);
    if (enabled && state->suspended.n) {
        struct sb b = {0};
        sb_add_debug_list(&b, state->suspended.v, state->suspended.n);
        LOGW("Crash guard: modules suspended for this boot: %s", sb_str(&b));
        sb_free(&b);
        set_suspended(&state->suspended);
    }
    zd_cg_write_status(ZD_CONFIG_DIR, enabled, state);
    return enabled;
}

// ---------------------------------------------------------------------------------------------
// Startup

static bool initialize_globals(const char *tmp_path, const char *self_exe) {
    if (tmp_path != NULL && tmp_path[0] == '\0') return fail("TMP_PATH daemon argument is empty");
    if (tmp_path == NULL) {
        tmp_path = getenv("TMP_PATH");
        if (tmp_path == NULL || !utf8_valid(tmp_path, strlen(tmp_path)))
            return fail("TMP_PATH environment variable not set");
    }
    g_tmp = xstrdup(tmp_path);
    g_self_exe = self_exe ? xstrdup(self_exe) : NULL;
    // Per-boot names for the module memfds; the loader matches those mappings by dev:inode, so
    // the names carry no fixed, public fork-specific string into an injected app's /proc/maps.
    set_module_memfd_names();
    // Single instance per ABI is enforced by the control socket itself: zd_unix_listener probes
    // whether the socket is already served and refuses to bind over a live one. A lock file held
    // for the daemon's lifetime (the former flock) is avoided on purpose - it would list the
    // daemon's PID in the world-readable /proc/locks, which an app can read even under hidepid.
    g_controller = xasprintf("%s/init_monitor", g_tmp);
    g_sock_path = xasprintf("%s/%s", g_tmp, ZD_LP("/cp32.sock", "/cp64.sock"));
    // NyaZygisk c624e58: kernels before 3.17 have no memfd_create. The cache is optional -
    // clients told "no shared memory" ask over the socket - so the daemon keeps running.
    if (!initialize_shared_memory()) LOGW("Shared memory cache off: %s", t_err);
    return true;
}

static int daemon_run(const char *tmp_path, const char *self_exe) {
    LOGI("Welcome to KriZygisk (%s) !", ZKSU_VERSION);
    if (!initialize_globals(tmp_path, self_exe)) return -1;
    size_t n = 0;
    char *cfg = read_text(ZD_CONFIG_PATH, &n);
    if (zd_parse_dmesg_log(cfg ? cfg : "", cfg ? n : 0)) g_kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    atomic_store(&g_denylist_mode, zd_parse_denylist_mode(cfg ? cfg : "", cfg ? n : 0));
    free(cfg);
    char *note = xasprintf("daemon %s started, root %s, denylist_mode %u", ZKSU_VERSION,
                           zd_root_name(zd_root_get()), atomic_load(&g_denylist_mode));
    kmsg_note(note);
    free(note);
    struct guard_ctx *guard = calloc(1, sizeof(*guard));
    if (guard == NULL) abort();
    bool guard_on = init_crash_guard(&guard->state);
    write_modules_status();
    // Lenient at startup where a refresh is strict: the heartbeat, the process flags and the
    // namespaces are worth having even when the module set could not be read.
    struct snapshot *s = load_modules();
    if (s == NULL) {
        LOGW("Starting with no modules: %s", t_err);
        s = calloc(1, sizeof(*s));
        if (s == NULL) abort();
        atomic_init(&s->refs, 1);
    }
    if (!send_startup_info(s)) LOGW("%s", t_err);
    g_snap = s;

    if (!zd_set_socket_create_context("u:r:zygote:s0", 13)) {
        fail("set socket create context: %s", strerror(errno));
#ifndef ZD_HOST_TEST // no SELinux on the test host
        return -1;
#endif
    }
    int listener = zd_unix_listener(g_sock_path);
    int le = errno;
    zd_set_socket_create_context("", 0);
    if (listener < 0) {
        fail("Failed to create the daemon socket %s: %s", g_sock_path, strerror(le));
        return -1;
    }
    spawn_config_watcher();
    if (guard_on) {
        if (!zd_thread(crash_guard_thread, guard, DAEMON_THREAD_STACK, "kzd-crash-guard")) {
            LOGW("Crash guard: cannot start: %s", strerror(errno));
            zd_cg_state_free(&guard->state);
            free(guard);
        }
    } else {
        zd_cg_state_free(&guard->state);
        free(guard);
    }
    // Bounded, elastic pool: a stalled client never blocks accept(), a burst never exhausts
    // thread limits, an idle daemon keeps one parked worker.
    struct zd_pool *pool = zd_pool_new("kzd-worker", WORKER_POOL_MIN, WORKER_POOL_SIZE,
                                       WORKER_QUEUE_CAPACITY, WORKER_IDLE_TIMEOUT_MS,
                                       DAEMON_THREAD_STACK, release_free_memory, handle_connection, NULL);
    // Start-up (module scan, memfds, status files) is done: return what it freed.
    release_free_memory();
    LOGI("Daemon listening on %s", g_sock_path);
    for (;;) {
        int c = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            LOGW("Failed to accept incoming connection: %s", strerror(e));
            // Out of descriptors or memory: these persist, so back off instead of spinning
            // a core and flooding logcat until something is freed.
            if (e == EMFILE || e == ENFILE || e == ENOBUFS || e == ENOMEM) {
                struct timespec ts = {0, 100 * 1000 * 1000};
                nanosleep(&ts, NULL);
            }
            continue;
        }
        if (!zd_pool_submit(pool, c)) {
            LOGW("Worker queue saturated, dropping incoming connection");
            close(c);
        }
    }
}

int zd_daemon_main(const char *tmp_path, const char *self_exe) {
    int r = daemon_run(tmp_path, self_exe);
    LOGE("Zygiskd daemon failed: %s", t_err);
    return r;
}
