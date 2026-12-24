#include <errno.h>
#include <limits.h>
#include <linux/un.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "logging.hpp"
#include "zkd_daemon.h"
#include "zkd_shm.h"
#include "zkd_socket.h"

_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "uint32_t atomics must be lock free");
_Static_assert(_Alignof(_Atomic uint32_t) == _Alignof(uint32_t), "atomic alignment");

#ifdef ZD_HOST_TEST // the e2e cases run the daemon on a temporary tree
#define SCOPE_DIR (getenv("KZ_SCOPE_DIR") ? getenv("KZ_SCOPE_DIR") : "")
#elif defined(WORK_DIRECTORY) // passed bare by the build, as for config_prop.hpp
#define SCOPE_STR_(x) #x
#define SCOPE_STR(x) SCOPE_STR_(x)
#define SCOPE_DIR SCOPE_STR(WORK_DIRECTORY)
#else
#define SCOPE_DIR "/data/system_de/kzd"
#endif

// The work directory, stored XOR-folded so no plaintext "/data/system_de/..." copy sits
// resident in the injected library's memory (inherited by every forked app). Decoded only
// into short-lived stack buffers at the point of use; see zkd_tmp_path_copy.
static uint8_t *g_tmp_obf = NULL;
static size_t g_tmp_len = 0;

static inline uint8_t tmp_key(size_t i) { return (uint8_t) (0x5Au ^ (i * 0x27u + 0x11u)); }

// Zero a buffer in a way the optimizer may not drop (unlike plain memset on a dying local).
static void secure_wipe(void *p, size_t n) {
    volatile unsigned char *v = (volatile unsigned char *) p;
    while (n--) *v++ = 0;
}
static struct zkd_shm_flags *g_shm_base = NULL;
static size_t g_shm_size;
static bool g_shm_init_attempted = false;
// The daemon socket file the mapping came from. A restarted daemon unlinks it and binds a new
// one (and has a new memfd); /data may hand out the freed inode number again, but not the ctime.
static struct zkd_scope_key g_sock_key;

// Bounds how long a request can block on the daemon once connected. Without this,
// a stalled or overloaded daemon leaves the caller (potentially a zygote/app
// process mid-specialize) hung forever on read()/recvmsg(), since plain blocking
// sockets have no deadline of their own.
#define DAEMON_IO_TIMEOUT_MS 3000
// Longer than the daemon waits for a new companion (5 s): one that starts slowly still arrives.
#define COMPANION_ACK_TIMEOUT_MS 7000
#define RESTART_ACK_TIMEOUT_MS 8000

static void close_keep_errno(int fd) {
    if (fd < 0) return;
    int saved = errno;
    close(fd);
    errno = saved;
}

void zkd_init(const char *path) {
    const char *p = path ? path : "";
    size_t n = strlen(p);
    uint8_t *buf = malloc(n ? n : 1);
    if (buf == NULL) return;
    for (size_t i = 0; i < n; i++) buf[i] = (uint8_t) p[i] ^ tmp_key(i);
    free(g_tmp_obf);
    g_tmp_obf = buf;
    g_tmp_len = n;
}

size_t zkd_tmp_path_copy(char *out, size_t cap) {
    if (out == NULL || cap == 0) return 0;
    size_t n = g_tmp_len < cap - 1 ? g_tmp_len : cap - 1;
    for (size_t i = 0; i < n; i++) out[i] = (char) ((uint8_t) g_tmp_obf[i] ^ tmp_key(i));
    out[n] = '\0';
    return n;
}

size_t zkd_tmp_path_len(void) { return g_tmp_len; }

void zkd_unmap_shared_memory(void) {
    if (g_shm_base) {
        munmap(g_shm_base, g_shm_size);
        g_shm_base = NULL;
    }
}

static bool sock_key(struct zkd_scope_key *k) {
    char dir[PATH_MAX];
    size_t dir_len = zkd_tmp_path_copy(dir, sizeof(dir));
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s%s", dir, ZKD_CP_SOCKET_NAME);
    bool ok = zkd_scope_key_of(p, k) && k->ino != 0;
    secure_wipe(dir, dir_len);
    secure_wipe(p, sizeof(p));
    return ok;
}

static void set_socket_timeout(int fd, int timeout_ms) {
    struct timeval tv = {
        .tv_sec = timeout_ms / 1000,
        .tv_usec = (timeout_ms % 1000) * 1000,
    };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

int zkd_connect(uint8_t retry) {
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;

    char dir[PATH_MAX];
    size_t dir_len = zkd_tmp_path_copy(dir, sizeof(dir));
    size_t name_len = sizeof(ZKD_CP_SOCKET_NAME) - 1;
    if (dir_len + name_len >= sizeof(addr.sun_path)) {
        LOGE("socket path too long: %s%s", dir, ZKD_CP_SOCKET_NAME);
        secure_wipe(dir, dir_len);
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(addr.sun_path, dir, dir_len);
    memcpy(addr.sun_path + dir_len, ZKD_CP_SOCKET_NAME, name_len + 1);
    secure_wipe(dir, dir_len);
    socklen_t socklen = sizeof(addr);

    // The budget is what it always was, one second for each attempt after the first, but it is
    // spent in growing steps (10, 20, 40, 80, 160 ms, then 250 ms): a daemon forked a moment ago
    // listens within milliseconds, and a whole second of sleep kept Zygote, or the monitor's
    // only thread, waiting for a socket that was already there.
    if (retry == 0) return -1;
    const long budget_ms = (long) (retry - 1) * 1000;
    long waited_ms = 0, step_ms = 10;
    for (;;) {
        int fd = socket(PF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            return -1;
        }
        int r = connect(fd, (struct sockaddr *) &addr, socklen);
        if (r == 0) {
            set_socket_timeout(fd, DAEMON_IO_TIMEOUT_MS);
            return fd;
        }
        close_keep_errno(fd);
        if (waited_ms >= budget_ms) break;
        int saved = errno;
        long ms = step_ms < budget_ms - waited_ms ? step_ms : budget_ms - waited_ms;
        // One line for each second of waiting, as before, not one for each attempt.
        if (waited_ms == 0 || waited_ms / 1000 != (waited_ms + ms) / 1000) {
            LOGW("retrying to connect to the daemon");
        }
        struct timespec ts = {.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L};
        nanosleep(&ts, NULL);
        waited_ms += ms;
        if (step_ms < 250) step_ms = step_ms * 2 > 250 ? 250 : step_ms * 2;
        errno = saved;
    }

    return -1;
}

bool zkd_ping_heartbeat(void) {
    int fd = zkd_connect(5);
    if (fd == -1) {
        PLOGE("connecting to the daemon");
        return false;
    }
    zkd_write_u8(fd, ZKD_PING_HEARTBEAT);
    close_keep_errno(fd);
    return true;
}

// A consistent cache entry for `uid`: the version is even (no write in progress) and the
// same before and after the entry was read.
static bool shm_lookup(uid_t uid, uint32_t *out) {
    uint32_t version_before = atomic_load_explicit(&g_shm_base->version, memory_order_acquire);
    if ((version_before & 1U) != 0) return false;

    const size_t mask = ZKD_SHM_SLOTS - 1;
    size_t index = (size_t) uid & mask;
    const size_t start = index;
    do {
        const uint32_t current_uid =
            atomic_load_explicit(&g_shm_base->entries[index].uid, memory_order_relaxed);
        if (current_uid == (uint32_t) uid) {
            uint32_t cached_flags =
                atomic_load_explicit(&g_shm_base->entries[index].flags, memory_order_relaxed);
            // Keep entry reads ahead of the validation load on weakly ordered CPUs.
            atomic_thread_fence(memory_order_acquire);
            uint32_t version_after =
                atomic_load_explicit(&g_shm_base->version, memory_order_relaxed);
            if (version_before != version_after) return false;
            *out = cached_flags;
            return true;
        }
        if (current_uid == UINT32_MAX) return false;
        index = (index + 1) & mask;
    } while (index != start);
    return false;
}

static void map_shared_memory(void) {
    g_shm_init_attempted = true;
    struct stat st;
    // Before the descriptor: a restart in between is seen (and remapped) at the next check.
    if (!sock_key(&g_sock_key)) memset(&g_sock_key, 0, sizeof(g_sock_key));
    int shm_fd = zkd_get_shared_memory_fd();
    // Failed (the daemon still starting, or without memory): the next fork asks again.
    if (shm_fd < 0) return (void) memset(&g_sock_key, 0, sizeof(g_sock_key));
    // A daemon from before v4.2 has the flag cache only: no skip map is read then.
    size_t size = fstat(shm_fd, &st) == 0 && st.st_size >= (off_t) ZKD_SHM_SIZE ? ZKD_SHM_SIZE : sizeof(struct zkd_shm_flags);
    void *mapped = mmap(NULL, size, PROT_READ, MAP_SHARED, shm_fd, 0);
    if (mapped != MAP_FAILED) {
        g_shm_base = (struct zkd_shm_flags *) mapped;
        g_shm_size = size;
        LOGV("daemon: mapped shared memory cache for ProcessFlags");
    } else {
        PLOGE("mmap shared memory cache");
        memset(&g_sock_key, 0, sizeof(g_sock_key));
    }
    close_keep_errno(shm_fd);
}

void zkd_shm_revalidate(void) {
    struct zkd_scope_key k;
    if (!sock_key(&k)) return; // no daemon: requests fail closed anyway
    if (g_shm_init_attempted && memcmp(&k, &g_sock_key, sizeof(k)) == 0) return;
    zkd_unmap_shared_memory();
    map_shared_memory();
}

bool zkd_skip_lookup(const void *map, size_t size, uint32_t uid, bool (*now)(void *, struct zkd_scope_key *), void *ctx) {
    if (map == NULL || size < ZKD_SHM_SIZE) return false;
    const struct zkd_skip_region *r = (const void *) ((const char *) map + ZKD_SKIP_OFFSET);
    uint32_t s0 = atomic_load_explicit(&r->seq, memory_order_acquire);
    if ((s0 & 1) != 0 || r->magic != ZKD_SKIP_MAGIC || !r->valid) return false;
    uint32_t app = uid % ZKD_APP_IDS;
    if (!(r->bits[app >> 3] >> (app & 7) & 1)) return false; // the common path: no syscall
    struct zkd_scope_key key[2], cur[2];
    memcpy(key, r->key, sizeof(key));
    bool ok = now(ctx, cur);
    atomic_thread_fence(memory_order_acquire);
    return ok && atomic_load_explicit(&r->seq, memory_order_relaxed) == s0 && memcmp(cur, key, sizeof(key)) == 0;
}

// The scope files now, and only while the daemon that published the map still owns the socket.
static bool keys_now(void *ctx, struct zkd_scope_key *k) {
    (void) ctx;
    char p[PATH_MAX];
    if (!sock_key(&k[0]) || memcmp(&k[0], &g_sock_key, sizeof(k[0])) != 0) return false;
    snprintf(p, sizeof(p), "%s/scope.prop", SCOPE_DIR);
    if (!zkd_scope_key_of(p, &k[0])) return false;
    snprintf(p, sizeof(p), "%s/scope.auto", SCOPE_DIR);
    return zkd_scope_key_of(p, &k[1]);
}

bool zkd_no_module_for(uint32_t uid) { return zkd_skip_lookup(g_shm_base, g_shm_size, uid, keys_now, NULL); }

uint32_t zkd_get_process_flags(uid_t uid) {
    if (!g_shm_init_attempted) map_shared_memory();

    uint32_t cached = 0;
    if (g_shm_base && shm_lookup(uid, &cached)) return cached;

    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("GetProcessFlags");
        return 0;
    }
    zkd_write_u8(fd, ZKD_GET_PROCESS_FLAGS);
    zkd_write_u32(fd, (uint32_t) uid);
    uint32_t flags = zkd_read_u32(fd);
    close_keep_errno(fd);
    return flags;
}

// Waits for the daemon's 1-byte answer (NyaZygisk 0840a99): the caller, system_server right
// after its fork, goes on only once both snapshots exist, so Zygote cannot be asked to fork an
// app (and detach module mounts from its own namespace) before the Root copy was taken.
bool zkd_cache_mount_namespace(pid_t pid) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("CacheMountNamespace");
        return false;
    }
    // A refusal or failure is logged by the daemon.
    bool ok = zkd_write_u8(fd, ZKD_CACHE_MOUNT_NAMESPACE) && zkd_write_u32(fd, (uint32_t) pid) &&
              zkd_read_u8(fd) == 1;
    close_keep_errno(fd);
    return ok;
}

int zkd_update_mount_namespace(enum zkd_mount_namespace type) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("UpdateMountNamespace");
        return -1;
    }
    zkd_write_u8(fd, ZKD_UPDATE_MOUNT_NAMESPACE);
    zkd_write_u8(fd, (uint8_t) type);

    int namespace_fd = -1;
    // Status byte 0: the daemon has not cached that namespace.
    if (zkd_read_u8(fd) != 0) {
        namespace_fd = zkd_recv_fd(fd);
        if (namespace_fd < 0) PLOGE("UpdateMountNamespace: failed to receive fd");
    }
    close_keep_errno(fd);
    return namespace_fd < 0 ? -1 : namespace_fd;
}

void zkd_free_modules(struct zkd_module *mods, size_t count, bool close_fds) {
    if (mods == NULL) return;
    for (size_t i = 0; i < count; i++) {
        free(mods[i].name);
        if (close_fds && mods[i].memfd >= 0) close(mods[i].memfd);
    }
    free(mods);
}

size_t zkd_read_modules(uint32_t uid, struct zkd_module **out) {
    *out = NULL;
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("ReadModules");
        return 0;
    }
    zkd_write_u8(fd, ZKD_READ_MODULES_UID);
    zkd_write_u32(fd, uid);
    size_t len = zkd_read_usize(fd);
    size_t count = 0;
    struct zkd_module *mods = NULL;
    if (len > 0 && len <= 4096) {
        mods = calloc(len, sizeof(*mods));
        for (size_t i = 0; mods != NULL && i < len; i++) {
            char *name = zkd_read_string(fd, NULL);
            bool allowed = zkd_read_u8(fd) != 0;
            int module_fd = allowed ? zkd_recv_fd(fd) : -1;
            if (allowed && module_fd < 0) {
                LOGE("ReadModules: failed to receive fd for module '%s'", name ? name : "");
                free(name);
                break;
            }
            // An empty name arrives as NULL; keep a real string so callers need no checks.
            if (name == NULL) name = strdup("");
            if (name == NULL) {
                if (module_fd >= 0) close(module_fd);
                break;
            }
            mods[count].name = name;
            mods[count].memfd = module_fd;
            count++;
        }
    }
    close_keep_errno(fd);
    if (count == 0) {
        free(mods);
        mods = NULL;
    }
    *out = mods;
    return count;
}

// After a successful handshake the socket belongs to the module's own companion protocol,
// which may legitimately block far longer than the daemon handshake timeout.
static int handed_over_or_closed(int fd) {
    set_socket_timeout(fd, COMPANION_ACK_TIMEOUT_MS);
    if (zkd_read_u8(fd) == 1) {
        set_socket_timeout(fd, 0);
        return fd;
    }
    close(fd);
    return -1;
}

int zkd_connect_companion(size_t index) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("ConnectCompanion");
        return -1;
    }
    zkd_write_u8(fd, ZKD_REQUEST_COMPANION_SOCKET);
    zkd_write_usize(fd, index);
    return handed_over_or_closed(fd);
}

int zkd_connect_zn_companion(const char *lib_path, size_t len) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("ConnectZnCompanion");
        return -1;
    }
    zkd_write_u8(fd, ZKD_REQUEST_ZN_COMPANION_SOCKET);
    zkd_write_string(fd, lib_path, len);
    return handed_over_or_closed(fd);
}

bool zkd_register_zn_companion_broker(const char *lib_path, size_t len, int broker_fd) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("RegisterZnCompanionBroker");
        return false;
    }
    bool ok = false;
    if (!zkd_write_u8(fd, ZKD_REGISTER_ZN_COMPANION_BROKER) ||
        !zkd_write_string(fd, lib_path, len) || !zkd_send_fd(fd, broker_fd)) {
        PLOGE("RegisterZnCompanionBroker: write request");
    } else {
        ok = zkd_read_u8(fd) == 1;
    }
    close_keep_errno(fd);
    return ok;
}

int zkd_connect_zn_companion_via_broker(int broker_fd) {
    if (broker_fd < 0) return -1;

    int sv[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
        PLOGE("ConnectZnCompanionViaBroker: socketpair");
        return -1;
    }

    // Only sendmsg() is permitted on the inherited zygote-owned SOCK_DGRAM broker
    // socket under stock AOSP appdomain SEPolicy (fd:use + unix_dgram_socket:write).
    if (!zkd_send_fd(broker_fd, sv[1])) {
        PLOGE("ConnectZnCompanionViaBroker: send_fd");
        close(sv[0]);
        close(sv[1]);
        return -1;
    }
    close(sv[1]);

    // Wait for the companion process to write its 1-byte readiness ack before
    // handing the stream to the module unconstrained by our handshake timeout.
    return handed_over_or_closed(sv[0]);
}

void zkd_free_zn_plan(struct zkd_zn_plan_entry *plan, size_t count, bool close_fds) {
    if (plan == NULL) return;
    for (size_t i = 0; i < count; i++) {
        free(plan[i].lib_path);
        if (close_fds && plan[i].lib_fd >= 0) close(plan[i].lib_fd);
    }
    free(plan);
}

static size_t request_zn_plan(uint8_t action, const char *process_name, size_t name_len,
                              const char *process_path, size_t path_len, uint8_t retry,
                              struct zkd_zn_plan_entry **out);

size_t zkd_get_zn_plan(const char *process_name, size_t name_len, const char *process_path,
                       size_t path_len, uint8_t retry, struct zkd_zn_plan_entry **out) {
    return request_zn_plan(ZKD_GET_ZN_PLAN, process_name, name_len, process_path, path_len, retry, out);
}

size_t zkd_get_zn_file_plan(const char *process_name, size_t name_len, const char *process_path,
                            size_t path_len, uint8_t retry, struct zkd_zn_plan_entry **out) {
    return request_zn_plan(ZKD_GET_ZN_FILE_PLAN, process_name, name_len, process_path, path_len, retry,
                           out);
}

static size_t request_zn_plan(uint8_t action, const char *process_name, size_t name_len,
                              const char *process_path, size_t path_len, uint8_t retry,
                              struct zkd_zn_plan_entry **out) {
    *out = NULL;
    int fd = zkd_connect(retry);
    if (fd == -1) {
        PLOGE("GetZnPlan: Connect");
        return 0;
    }
    if (!zkd_write_u8(fd, action) || !zkd_write_string(fd, process_name, name_len) ||
        !zkd_write_string(fd, process_path, path_len)) {
        PLOGE("GetZnPlan: write request");
        close_keep_errno(fd);
        return 0;
    }

    size_t want = zkd_read_usize(fd);
    size_t count = 0, cap = 0;
    struct zkd_zn_plan_entry *plan = NULL;
    // Same bound as zkd_read_modules: a corrupt or hostile count must not make the process
    // spin (one receive and log line per claimed entry) or wait 3 s per entry on a stalled peer.
    if (want > 4096) {
        LOGE("GetZnPlan: implausible module count %zu", want);
        want = 0;
    }
    for (size_t i = 0; i < want; ++i) {
        char *lib_path = zkd_read_string(fd, NULL);
        uint8_t companion = zkd_read_u8(fd);
        bool desync = false;
        int memfd = zkd_recv_fd_sync(fd, &desync);
        if (memfd < 0) {
            LOGE("GetZnPlan: failed to receive FD for module %s", lib_path ? lib_path : "");
            free(lib_path);
            // An entry without an fd is skipped; after a short read or EOF the stream is out of
            // sync and every later entry would be parsed from the wrong bytes.
            if (desync) break;
            continue;
        }
        if (lib_path == NULL) lib_path = strdup("");
        if (count == cap) {
            size_t ncap = cap ? cap * 2 : 4;
            struct zkd_zn_plan_entry *grown = realloc(plan, ncap * sizeof(*plan));
            if (grown == NULL) {
                lib_path = (free(lib_path), NULL);
            } else {
                plan = grown;
                cap = ncap;
            }
        }
        if (lib_path == NULL) {
            close(memfd);
            continue;
        }
        plan[count].lib_path = lib_path;
        plan[count].companion = companion != 0;
        plan[count].lib_fd = memfd;
        count++;
    }
    close_keep_errno(fd);
    *out = plan;
    return count;
}

void zkd_report_zn_module(const char *lib_path, size_t len, bool injected) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("ReportZnModule");
        return;
    }
    if (!zkd_write_u8(fd, ZKD_REPORT_ZN_MODULE) || !zkd_write_string(fd, lib_path, len) ||
        !zkd_write_u8(fd, injected ? 1 : 0)) {
        PLOGE("ReportZnModule: write request");
    } else {
        // Wait for the ack so the report is recorded before the process moves on (and
        // possibly forks).
        zkd_read_u8(fd);
    }
    close_keep_errno(fd);
}

int zkd_get_module_dir(size_t index) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("GetModuleDir");
        return -1;
    }
    zkd_write_u8(fd, ZKD_GET_MODULE_DIR);
    zkd_write_usize(fd, index);
    int dir_fd = zkd_recv_fd(fd);
    close_keep_errno(fd);
    return dir_fd;
}

void zkd_zygote_restart(void) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        if (errno == ENOENT) {
            LOGD("could not notify ZygoteRestart (maybe it hasn't been created)");
        } else {
            PLOGE("notify ZygoteRestart");
        }
        return;
    }
    // Zygote runs on only when the daemon has swapped the module set: an app that read the old
    // list would ask for a companion by an index of the new one.
    set_socket_timeout(fd, RESTART_ACK_TIMEOUT_MS);
    if (!zkd_write_u8(fd, ZKD_ZYGOTE_RESTART) || zkd_read_u8(fd) != 1) {
        PLOGE("request ZygoteRestart");
    }
    close_keep_errno(fd);
}

void zkd_report_launch_time(uint32_t us) {
    int fd = zkd_connect(1);
    if (fd == -1) return;
    if (zkd_write_u8(fd, ZKD_REPORT_LAUNCH_TIME)) zkd_write_u32(fd, us);
    close_keep_errno(fd);
}

void zkd_system_server_started(void) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("report system server started");
        return;
    }
    if (!zkd_write_u8(fd, ZKD_SYSTEM_SERVER_STARTED)) {
        PLOGE("report system server started");
    }
    close_keep_errno(fd);
}

int zkd_get_shared_memory_fd(void) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("GetSharedMemoryFd");
        return -1;
    }
    zkd_write_u8(fd, ZKD_GET_SHARED_MEMORY_FD);

    int shm_fd = -1;
    if (zkd_read_u8(fd) != 0) {
        shm_fd = zkd_recv_fd(fd);
        if (shm_fd < 0) PLOGE("GetSharedMemoryFd: recv_fd");
    }
    close_keep_errno(fd);
    return shm_fd < 0 ? -1 : shm_fd;
}

bool zkd_report_module_loads(const char *reporter, const char *const *names,
                             const uint8_t *codes, const uint32_t *costs, size_t count) {
    int fd = zkd_connect(1);
    if (fd == -1) {
        PLOGE("ReportModuleLoads");
        return false;
    }
    bool ok = zkd_write_u8(fd, costs ? ZKD_REPORT_MODULE_LOADS2 : ZKD_REPORT_MODULE_LOADS) &&
              zkd_write_string(fd, reporter, strlen(reporter)) && zkd_write_usize(fd, count);
    for (size_t i = 0; ok && i < count; i++) {
        const char *n = names[i] ? names[i] : "";
        ok = zkd_write_string(fd, n, strlen(n)) && zkd_write_u8(fd, codes[i]) && (!costs || zkd_write_u32(fd, costs[i]));
    }
    if (!ok) {
        PLOGE("ReportModuleLoads: write request");
    } else {
        ok = zkd_read_u8(fd) == 1;
    }
    close_keep_errno(fd);
    return ok;
}

bool zkd_refresh_modules(void) {
    // Same retry budget as PingHeartbeat: a rearm can reach here immediately after the
    // monitor forked the daemon, before it has bound its socket, and the whole point of
    // this call is that nothing is injected until the snapshot is known to be current.
    int fd = zkd_connect(5);
    if (fd == -1) {
        PLOGE("request RefreshModules");
        return false;
    }
    bool ok = false;
    if (!zkd_write_u8(fd, ZKD_REFRESH_MODULES)) {
        PLOGE("request RefreshModules");
    } else {
        ok = zkd_read_u8(fd) == 1;
    }
    close_keep_errno(fd);
    return ok;
}
