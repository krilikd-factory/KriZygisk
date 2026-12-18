// mount.rs: caching the clean and the root mount namespace for the injector.
//
// A namespace is kept alive by a descriptor of /proc/<helper>/ns/mnt, taken from a helper child
// that entered Zygote's namespace and unshared a copy of it (and, for the clean one, detached
// every module mount in that copy). Every allocation happens before fork(): the child of this multi-threaded daemon makes
// async-signal-safe system calls only.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include "zd.h"

struct ns_ref {
    atomic_int refs;
    int fd;
};

static pthread_rwlock_t g_lock = PTHREAD_RWLOCK_INITIALIZER;
static struct ns_ref *g_ns[2];

bool zd_switch_mount_namespace(int pid) {
    // Entering the namespace is the point; saving and restoring the working directory around
    // it must not be able to fail it.
    char *cwd = getcwd(NULL, 0);
    if (cwd == NULL) LOGD("Could not read the working directory to restore it: %s", strerror(errno));
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/ns/mnt", pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    bool ok = fd >= 0 && setns(fd, CLONE_NEWNS) == 0;
    int e = errno;
    if (fd >= 0) close(fd);
    if (ok && cwd != NULL && chdir(cwd) != 0)
        LOGD("Could not restore the working directory \"%s\": %s", cwd, strerror(errno));
    free(cwd);
    errno = e;
    return ok;
}

void zd_ns_put(void *ref) {
    struct ns_ref *r = ref;
    if (r != NULL && atomic_fetch_sub(&r->refs, 1) == 1) {
        close(r->fd);
        free(r);
    }
}

int zd_ns_get(int type, void **ref) {
    pthread_rwlock_rdlock(&g_lock);
    struct ns_ref *r = g_ns[type];
    if (r) atomic_fetch_add(&r->refs, 1);
    pthread_rwlock_unlock(&g_lock);
    *ref = r;
    return r ? r->fd : -1;
}

static void ns_store(int type, struct ns_ref *r) {
    pthread_rwlock_wrlock(&g_lock);
    struct ns_ref *old = g_ns[type];
    g_ns[type] = r;
    pthread_rwlock_unlock(&g_lock);
    zd_ns_put(old);
}

void zd_ns_reset(void) {
    ns_store(NS_CLEAN, NULL);
    ns_store(NS_ROOT, NULL);
    LOGD("MountNamespaceManager: reset cached mount namespaces");
}

static int cmp_mnt_desc(const void *a, const void *b) {
    int32_t x = (*(struct zd_mount *const *) a)->mnt_id, y = (*(struct zd_mount *const *) b)->mnt_id;
    return x < y ? 1 : x > y ? -1 : 0;
}

// A root or module mount: anything mounted at or under /data/adb, binds of /adb or /data/adb
// trees, the root implementations' own mounts, the bind mounts of an image on a loop device
// mounted under /data/adb, overlays with a layer under /data/adb (NyaZygisk 8a8e7bc, f719d85:
// every /data/adb path and loop image, not only modules, for every root). "/" never.
static bool under_adb(const char *p) {
    return strcmp(p, "/data/adb") == 0 || strncmp(p, "/data/adb/", 10) == 0;
}

static bool in_list(const char *list, const char *s) {
    for (; list && *list; list += strlen(list) + 1)
        if (strcmp(list, s) == 0) return true;
    return false;
}

static bool is_root_mount(const struct zd_mount *m, const char *loops) {
    if (strcmp(m->mount_point, "/") == 0) return false;
    if (strcmp(m->root, "/adb") == 0 || strncmp(m->root, "/adb/", 5) == 0 || under_adb(m->root) ||
        under_adb(m->mount_point) || m->adb_overlay)
        return true;
    if (m->source == NULL) return false;
    if (in_list(loops, m->source)) return true;
    for (const char *r = "magisk\0KSU\0APatch\0kpatch\0"; *r; r += strlen(r) + 1)
        if (strcmp(m->source, r) == 0) return true;
    return false;
}

// Loop devices mounted under /data/adb (a module image, a metamodule's image): their bind mounts
// elsewhere name only the device. NUL-separated, ended by an empty string; NULL with none.
static char *find_loop_sources(const struct zd_mount *m, size_t count) {
    char *v = NULL;
    size_t len = 0;
    for (size_t i = 0; i < count; i++) {
        const char *s = m[i].source;
        if (s == NULL || strncmp(s, "/dev/block/loop", 15) != 0 || !under_adb(m[i].mount_point) ||
            in_list(v, s))
            continue;
        size_t k = strlen(s) + 1;
        char *n = realloc(v, len + k + 1);
        if (n == NULL) abort();
        v = n;
        memcpy(v + len, s, k);
        len += k;
        v[len] = '\0';
    }
    return v;
}

static bool read_mounts(const char *path, struct zd_mount **m, size_t *count) {
    size_t n;
    char *text = read_text(path, &n);
    if (text == NULL) {
        LOGW("Cannot read %s: %s", path, strerror(errno));
        return false;
    }
    bool ok = zd_mountinfo_parse(text, n, m, count);
    free(text);
    if (!ok) LOGW("malformed %s", path);
    return ok;
}

// The mount points to detach for a clean namespace, deepest (highest mount id) first. `loop`:
// init's loop images (find_loop_sources) when the table itself no longer shows them (a cleaned copy).
static bool collect_unmount_targets(const char *path, const char *loop, struct strv *out) {
    struct zd_mount *m;
    size_t count;
    if (!read_mounts(path, &m, &count)) return false;
    char *own = loop ? NULL : find_loop_sources(m, count);
    if (own) loop = own;
    struct zd_mount **sel = calloc(count + 1, sizeof(*sel));
    if (sel == NULL) abort();
    size_t ns = 0;
    for (size_t i = 0; i < count; i++)
        if (is_root_mount(&m[i], loop)) sel[ns++] = &m[i];
    // Mount ids are unique: no ties.
    qsort(sel, ns, sizeof(*sel), cmp_mnt_desc);
    for (size_t i = 0; i < ns; i++) {
        LOGD("Queued unmount %s (mnt_id: %d)", sel[i]->mount_point, sel[i]->mnt_id);
        strv_push(out, sel[i]->mount_point);
    }
    free(sel);
    free(own);
    zd_mountinfo_free(m, count);
    return true;
}

#ifdef ZD_HOST_TEST
bool zd_test_unmount_targets(const char *path, struct strv *out) {
    return collect_unmount_targets(path, NULL, out);
}
#endif

// ---------------------------------------------------------------------------------------------
// Late module mounts (NyaZygisk 8a8e7bc): Clean is a slave copy, so what init mounts after the
// snapshot (LSPosed's dex2oat wrappers over the ART APEX, an overlay that kept Zygote's mounts)
// shows up in it. Before Clean is handed out, init's table is checked - only when a poll on
// /proc/1/mountinfo says it changed, so most app starts read nothing - and new root mounts are
// detached inside Clean. No thread or timer runs in between.

static pthread_mutex_t g_refresh = PTHREAD_MUTEX_INITIALIZER;
static int g_init_mi = -1; // /proc/1/mountinfo, only polled
static uint64_t *g_sig;    // root mounts init had when Clean was last cleaned
static size_t g_nsig;
static char *g_loop;       // init's loop images (find_loop_sources), NULL without one
static bool g_retry;       // the last check failed: check again without waiting for a change

static uint64_t mount_sig(const struct zd_mount *m) {
    uint32_t h = 2166136261u;
    for (const char *c = m->mount_point; *c; c++) h = (h ^ (uint8_t) *c) * 16777619u;
    return (uint64_t) (uint32_t) m->mnt_id << 32 | h;
}

// init's root mounts as signatures (mount id and path, so a reused id still counts as new).
static bool init_root_sigs(uint64_t **sig, size_t *n, char **loop) {
    struct zd_mount *m;
    size_t count;
    char path[32];
    snprintf(path, sizeof(path), "/proc/%d/mountinfo", ZD_INIT_PID);
    if (!read_mounts(path, &m, &count)) return false;
    char *l = find_loop_sources(m, count);
    uint64_t *v = calloc(count + 1, sizeof(*v));
    if (v == NULL) abort();
    size_t k = 0;
    for (size_t i = 0; i < count; i++)
        if (is_root_mount(&m[i], l)) v[k++] = mount_sig(&m[i]);
    *loop = l;
    zd_mountinfo_free(m, count);
    *sig = v;
    *n = k;
    return true;
}

// Called before Clean is built, so a mount racing the build is seen by the next poll.
static void snapshot_init(void) {
    pthread_mutex_lock(&g_refresh);
    char path[32];
    snprintf(path, sizeof(path), "/proc/%d/mountinfo", ZD_INIT_PID);
    if (g_init_mi < 0) g_init_mi = open(path, O_RDONLY | O_CLOEXEC);
    struct pollfd p = {g_init_mi, POLLPRI, 0};
    if (g_init_mi >= 0) (void) poll(&p, 1, 0); // consume a pending change: the read below covers it
    free(g_sig), free(g_loop);
    g_sig = NULL, g_nsig = 0, g_loop = NULL;
    g_retry = g_init_mi >= 0 && !init_root_sigs(&g_sig, &g_nsig, &g_loop);
    pthread_mutex_unlock(&g_refresh);
}

struct refresh_job {
    int ns_fd;
    const char *loop;
    size_t removed;
    bool ok;
};

// setns(CLONE_NEWNS) is refused to a thread sharing its filesystem context; this short-lived
// thread gets its own and then lives in Clean until it returns.
static void *refresh_thread(void *arg) {
    struct refresh_job *j = arg;
    if (unshare(CLONE_FS) != 0 || setns(j->ns_fd, CLONE_NEWNS) != 0) {
        LOGW("Cannot enter the Clean namespace to refresh it: %s", strerror(errno));
        return NULL;
    }
    // The task's own table: /proc/self is the thread group leader, still in the daemon's.
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%d/mountinfo", (int) gettid());
    struct strv t = {0};
    j->ok = collect_unmount_targets(path, j->loop, &t);
    for (size_t i = 0; j->ok && i < t.n; i++) {
        if (umount2(t.v[i], MNT_DETACH) == 0) j->removed++;
        else LOGD("Clean refresh: %s: %s", t.v[i], strerror(errno));
    }
    strv_free(&t);
    return NULL;
}

static bool has_new_sig(const uint64_t *cur, size_t n) {
    for (size_t i = 0; i < n; i++) {
        size_t k = 0;
        while (k < g_nsig && g_sig[k] != cur[i]) k++;
        if (k == g_nsig) return true;
    }
    return false;
}

void zd_ns_clean_refresh(void) {
    pthread_mutex_lock(&g_refresh);
    struct pollfd p = {g_init_mi, POLLPRI, 0};
    uint64_t *cur = NULL;
    size_t n = 0;
    char *loop = NULL;
    if (g_init_mi < 0 || (!g_retry && poll(&p, 1, 0) <= 0)) goto out; // init's table unchanged
    if (!init_root_sigs(&cur, &n, &loop)) {
        g_retry = true;
        goto out;
    }
    g_retry = false;
    if (!has_new_sig(cur, n)) goto out;
    void *ref;
    int ns = zd_ns_get(NS_CLEAN, &ref);
    if (ns < 0) goto out; // nothing cached yet: the next save takes a fresh snapshot
    struct refresh_job j = {ns, loop, 0, false};
    pthread_t th;
    if (pthread_create(&th, NULL, refresh_thread, &j) == 0) pthread_join(th, NULL);
    zd_ns_put(ref);
    if (!j.ok) {
        g_retry = true; // the next app start tries again
        goto out;
    }
    LOGI("Clean namespace refreshed: %zu late module mount(s) detached", j.removed);
    free(g_sig), free(g_loop);
    g_sig = cur, g_nsig = n, g_loop = loop;
    cur = NULL, loop = NULL;
out:
    free(cur), free(loop);
    pthread_mutex_unlock(&g_refresh);
}

bool zd_ns_save(int pid, int type) {
    pthread_rwlock_rdlock(&g_lock);
    bool cached = g_ns[type] != NULL;
    pthread_rwlock_unlock(&g_lock);
    if (cached) return true;

    char ns_path[64];
    snprintf(ns_path, sizeof(ns_path), "/proc/%d/ns/mnt", pid);
    char mi_path[64];
    snprintf(mi_path, sizeof(mi_path), "/proc/%d/mountinfo", pid);
    if (type == NS_CLEAN) snapshot_init();
    struct strv targets = {0};
    if (type == NS_CLEAN && !collect_unmount_targets(mi_path, NULL, &targets)) return false;
    // CLOEXEC: the child only forks (never execs), and a companion spawned meanwhile must not
    // hold the writer.
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) {
        LOGW("pipe for the mount-ns helper failed: %s", strerror(errno));
        strv_free(&targets);
        return false;
    }
    pid_t child = fork();
    if (child == 0) {
        // Async-signal-safe system calls only.
        close(p[0]);
        int fd = open(ns_path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) _exit(1);
        if (setns(fd, CLONE_NEWNS) != 0) {
            close(fd);
            _exit(2);
        }
        close(fd);
        // Both namespaces are copies, not the requester's own: system_server asks right after
        // the fork, often before it has left Zygote's namespace, and Zygote later detaches the
        // module mounts from that namespace itself. A joined Root namespace lost them too, so a
        // granted-root app (AdAway's systemless hosts, 04.12) no longer saw its module's files.
        if (unshare(CLONE_NEWNS) != 0) _exit(3);
        // Slaves (NyaZygisk 0840a99): a copy of a shared mount is a peer of the original, so
        // the Clean copy's unmounts below would reach the requester's namespace (and init's
        // where they are peers). A slave still receives what init mounts later (vold). The raw
        // syscall keeps mount() out of the import table.
        syscall(SYS_mount, NULL, "/", NULL, MS_SLAVE | MS_REC, NULL);
        if (type == NS_CLEAN) {
            for (size_t i = 0; i < targets.n; i++) umount2(targets.v[i], MNT_DETACH);
        }
        char sig = 0;
        (void) !write(p[1], &sig, 1);
        close(p[1]);
        // Wait until the parent has opened /proc/<child>/ns/mnt and kills us.
        for (;;) pause();
    }
    int e = errno;
    strv_free(&targets);
    close(p[1]);
    if (child < 0) {
        close(p[0]);
        LOGW("fork for the mount-ns helper failed: %s", strerror(e));
        return false;
    }
    bool ok = false;
    struct pollfd pfd = {p[0], POLLIN, 0};
    int pr;
    do {
        pr = poll(&pfd, 1, 5000);
    } while (pr < 0 && errno == EINTR);
    char buf;
    if (pr < 0) {
        LOGW("poll on mount-ns helper pipe failed: %s", strerror(errno));
    } else if (pr == 0) {
        LOGW("mount-ns helper child %d timed out", child);
    } else if (read(p[0], &buf, 1) != 1) {
        LOGW("child %d exited before setting up the mount namespace", child);
    } else {
        LOGV("Child %d finished setting up mount namespace.", child);
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/ns/mnt", child);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            LOGW("Cannot open %s: %s", path, strerror(errno));
        } else {
            struct ns_ref *r = malloc(sizeof(*r));
            if (r == NULL) abort();
            atomic_init(&r->refs, 1);
            r->fd = fd;
            ns_store(type, r);
            LOGV("%s namespace cached as FD %d", type == NS_CLEAN ? "Clean" : "Root", fd);
            ok = true;
        }
    }
    close(p[0]);
    // The helper is always killed and reaped, on every path.
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {
    }
    return ok;
}
