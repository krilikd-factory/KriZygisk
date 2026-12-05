// mount.rs: caching the clean and the root mount namespace for the injector.
//
// A namespace is kept alive by a descriptor of /proc/<helper>/ns/mnt, taken from a helper child
// that entered Zygote's namespace and unshared a copy of it (and, for the clean one, detached
// every module mount in that copy). Every allocation happens before fork(): the child of this multi-threaded daemon makes
// async-signal-safe system calls only.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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

// The mount points to detach for a clean namespace, deepest (highest mount id) first.
static bool collect_unmount_targets(int pid, struct strv *out) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/mountinfo", pid);
    size_t n;
    char *text = read_text(path, &n);
    if (text == NULL) {
        LOGW("Cannot read %s: %s", path, strerror(errno));
        return false;
    }
    struct zd_mount *m;
    size_t count;
    bool ok = zd_mountinfo_parse(text, n, &m, &count);
    free(text);
    if (!ok) {
        LOGW("malformed /proc/%d/mountinfo", pid);
        return false;
    }
    const char *ksu_source = NULL;
    if (zd_root_get() == ROOT_KERNELSU) {
        for (size_t i = 0; i < count; i++) {
            if (strcmp(m[i].mount_point, "/data/adb/modules") == 0) {
                if (m[i].source && strncmp(m[i].source, "/dev/block/loop", 15) == 0) ksu_source = m[i].source;
                break;
            }
        }
    }
    static const char *const root_sources[] = {"magisk", "KSU", "APatch", "kpatch"};
    struct zd_mount **sel = calloc(count + 1, sizeof(*sel));
    if (sel == NULL) abort();
    size_t ns = 0;
    for (size_t i = 0; i < count; i++) {
        bool hit = strncmp(m[i].root, "/adb/modules", 12) == 0 ||
                   strncmp(m[i].mount_point, "/data/adb/modules", 17) == 0 ||
                   (ksu_source && m[i].source && strcmp(m[i].source, ksu_source) == 0);
        for (size_t k = 0; !hit && m[i].source && k < 4; k++)
            hit = strcmp(m[i].source, root_sources[k]) == 0;
        if (hit) sel[ns++] = &m[i];
    }
    // Mount ids are unique: no ties.
    qsort(sel, ns, sizeof(*sel), cmp_mnt_desc);
    for (size_t i = 0; i < ns; i++) {
        LOGD("Queued unmount %s (mnt_id: %d)", sel[i]->mount_point, sel[i]->mnt_id);
        strv_push(out, sel[i]->mount_point);
    }
    free(sel);
    zd_mountinfo_free(m, count);
    return true;
}

bool zd_ns_save(int pid, int type) {
    pthread_rwlock_rdlock(&g_lock);
    bool cached = g_ns[type] != NULL;
    pthread_rwlock_unlock(&g_lock);
    if (cached) return true;

    char ns_path[64];
    snprintf(ns_path, sizeof(ns_path), "/proc/%d/ns/mnt", pid);
    struct strv targets = {0};
    if (type == NS_CLEAN && !collect_unmount_targets(pid, &targets)) return false;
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
