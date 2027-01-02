// End-to-end cases (new with the C port; the Rust suite had none): the whole daemon, built
// for the host, runs as `kzd64 --workdir <dir>` against a temporary /data tree, and is
// driven by the loader's own client (loader/src/common/daemon.c) as the injector drives it.
// Real companions are spawned from a real test module (testmod.c). Magisk and pm are small
// shell scripts on PATH, so the root-implementation paths run real child processes too.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "test.h"
#include "zd.h"
#include "zkd_daemon.h"
#include "zkd_socket.h"

#define F_GRANTED_ROOT (1u << 0)
#define F_ON_DENYLIST (1u << 1)
#define F_WANT_REPORT (1u << 23)
#define F_EXCLUDED (1u << 26)
#define F_IS_MANAGER (1u << 27)
#define F_ROOT_IS_APATCH (1u << 28)
#define F_ROOT_IS_MAGISK (1u << 30)

struct world {
    char *root, *work, *modules, *cfgdir, *cfg, *tombs, *list, *log, *lib, *znlib;
    int monitor;
    pid_t daemon;
};

static char *join(const char *a, const char *b) { return xasprintf("%s/%s", a, b); }

static void copy_file(const char *from, const char *to) {
    size_t n;
    char *d = read_file(from, &n, 0, NULL);
    CHECK(d != NULL, "read %s", from);
    put_n(to, d, n);
    free(d);
}

static void script(const char *path, const char *body) {
    char *t = xasprintf("#!/bin/sh\n%s\n", body);
    put(path, t);
    free(t);
    chmod(path, 0755);
}

static void add_module(struct world *w, const char *id, const char *lib) {
    char *d = xasprintf("%s/%s/zygisk", w->modules, id);
    mkdirs(d);
    char *so = join(d, "x86_64.so");
    copy_file(lib, so);
    free(so), free(d);
}

static const char LIST[] = "com.example.alpha 10001 0 /data/user/0/a default 3003\n"
                           "com.deny.app 10088 0 /data/user/0/d default 3003\n";

static struct world world(void) {
    struct world w;
    memset(&w, 0, sizeof(w));
    w.root = xstrdup("/tmp/kze.XXXXXX"); // short: the socket path must fit sun_path
    CHECK(mkdtemp(w.root) != NULL);
    chmod(w.root, 0755);
    w.work = join(w.root, "w");
    w.modules = join(w.root, "data/adb/modules");
    w.cfgdir = join(w.root, "data/system_de/kzd");
    w.cfg = join(w.cfgdir, "config.prop");
    w.tombs = join(w.root, "data/tombstones");
    w.list = join(w.root, "data/system/packages.list");
    w.log = join(w.root, "log.txt");
    mkdirs(w.work), mkdirs(w.modules), mkdirs(w.cfgdir), mkdirs(w.tombs);
    char *sys = join(w.root, "data/system"), *bin = join(w.root, "bin");
    mkdirs(sys), mkdirs(bin);
    put(w.list, LIST);
    put(w.cfg, "exclude_apps=com.example.alpha\n");
    // No `pm`: the DenyList is resolved through packages.list. The policies answer and a
    // failing magiskd (sqlite_fails) are files the cases change.
    char *magisk = join(bin, "magisk"), *pol = join(bin, "policies"), *db = join(w.root, "data/adb/magisk.db");
    put(pol, "u=10077 0\n");
    put(db, "db");
    char *body = xasprintf("case \"$1\" in -V) echo 26402;; -v) echo '26.4:MAGISK:R';;\n"
                           "--sqlite) [ -f '%s/sqlite_fails' ] && exit 1; case \"$2\" in *policies*) cat '%s';;\n"
                           "*requester*) echo value=com.kz.nomanager;; *denylist*) echo package_name=com.deny.app;; esac;; esac",
                           bin, pol);
    script(magisk, body);
    free(body), free(magisk), free(pol), free(db), free(sys), free(bin);
    w.lib = xstrdup(getenv("ZD_TESTMOD"));
    w.znlib = xstrdup(getenv("ZD_TESTZN"));
    add_module(&w, "modA", w.lib);
    add_module(&w, "modB", getenv("ZD_TESTMODB")); // its own build id
    char *dis = xasprintf("%s/modB/disable", w.modules);
    put(dis, "");
    free(dis);
    char *zl = xasprintf("%s/znmod/lib", w.modules);
    mkdirs(zl);
    char *zso = join(zl, "libzn.so"), *zt = xasprintf("%s/znmod/zn_modules.txt", w.modules);
    copy_file(w.znlib, zso);
    put(zt, "name=zygote64 companion lib/libzn.so\n");
    free(zl), free(zso), free(zt);
    // The controller (monitor) end: a datagram socket at <work>/init_monitor.
    w.monitor = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/init_monitor", w.work);
    CHECK(bind(w.monitor, (struct sockaddr *) &a, sizeof(a)) == 0);
    zkd_init(w.work);
    setenv("KZ_SCOPE_DIR", w.cfgdir, 1); // where the client stats scope.prop / scope.auto
    return w;
}

static pid_t run_daemon(struct world *w, const char *arg1, const char *arg2) {
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        dup2(null, 0), dup2(null, 1), dup2(null, 2);
        setenv("ZD_ROOT", w->root, 1);
        setenv("ZD_LOG", w->log, 1);
        char *path = xasprintf("%s/bin:%s", w->root, getenv("PATH") ? getenv("PATH") : "/usr/bin:/bin");
        setenv("PATH", path, 1);
        execl(getenv("ZD_DAEMON"), "kzd64", arg1, arg2, (char *) NULL);
        _exit(127);
    }
    return pid;
}

static bool sock_ready(void *p) {
    struct world *w = p;
    char *s = join(w->work, "cp64.sock");
    bool ok = path_exists(s);
    free(s);
    if (!ok) return false;
    int fd = zkd_connect(1);
    if (fd < 0) return false;
    close(fd);
    return true;
}

static void start(struct world *w) {
    w->daemon = run_daemon(w, "--workdir", w->work);
    setpgid(w->daemon, w->daemon);
    test_daemon_pgid = w->daemon;
    CHECK(wait_for(5000, sock_ready, w), "daemon did not come up");
}

static void stop(struct world *w) {
    if (w->daemon > 0) {
        kill(-w->daemon, SIGKILL);
        kill(w->daemon, SIGKILL);
        waitpid(w->daemon, NULL, 0);
        test_daemon_pgid = 0;
    }
    if (getenv("KZ_KEEP") == NULL) rm_rf(w->root);
    close(w->monitor);
    free(w->root), free(w->work), free(w->modules), free(w->cfgdir), free(w->cfg), free(w->tombs);
    free(w->list), free(w->log), free(w->lib), free(w->znlib);
}

static char *logtext(struct world *w) {
    char *t = get(w->log);
    return t ? t : xstrdup("");
}

static bool has_log(struct world *w, const char *needle) {
    char *t = logtext(w);
    bool r = strstr(t, needle) != NULL;
    free(t);
    return r;
}

struct fcheck {
    const char *path, *needle;
};
static bool file_has(void *p) {
    struct fcheck *c = p;
    char *t = get(c->path);
    bool r = t && strstr(t, c->needle);
    free(t);
    return r;
}

static bool file_lacks(void *p) {
    char *t = get(((struct fcheck *) p)->path);
    bool r = t && !strstr(t, ((struct fcheck *) p)->needle);
    free(t);
    return r;
}

static void wait_file_has(const char *path, const char *needle, int ms) {
    struct fcheck c = {path, needle};
    CHECK(wait_for(ms, file_has, &c), "%s never contained %s:\n%s", path, needle, get(path) ? get(path) : "(missing)");
}

struct lcheck {
    struct world *w;
    const char *needle;
};
static bool log_has(void *p) {
    struct lcheck *c = p;
    return has_log(c->w, c->needle);
}
static bool wait_for_log(struct world *w, const char *needle) {
    struct lcheck c = {w, needle};
    return wait_for(3000, log_has, &c);
}

static ssize_t recv_dgram(int fd, char *buf, size_t n, int ms) {
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, ms) <= 0) return -1;
    return recv(fd, buf, n, 0);
}

static int raw_connect(struct world *w) {
    (void) w;
    int fd = zkd_connect(1);
    CHECK(fd >= 0);
    return fd;
}

// ------------------------------------------------------------------------------ cases

static void startup_reports_and_status_files(void) {
    struct world w = world();
    umask(0); // what init leaves the daemon with
    start(&w);
    char buf[8192];
    ssize_t n = recv_dgram(w.monitor, buf, sizeof(buf), 3000);
    CHECK(n > 8, "no startup datagram");
    int32_t code;
    uint32_t len;
    memcpy(&code, buf, 4), memcpy(&len, buf + 4, 4);
    CHECK(code == 5, "code %d", code);
    CHECK((size_t) n == 8 + len && buf[n - 1] == '\0', "length prefix %u vs %zd", len, n);
    const char *info = buf + 8;
    const char *want = "root_implementation=Magisk\nmodules_count=2\nmodules_list=["
                       "{\"companion\":false,\"name\":\"modA\",\"target\":\"zygote\",\"type\":\"zygisk\"},"
                       "{\"companion\":true,\"name\":\"znmod\",\"target\":\"name=zygote64\",\"type\":\"next\"}]\n"
                       "device_kernel=";
    CHECK(strncmp(info, want, strlen(want)) == 0, "%s", info);
    CHECK(strstr(info, "\ndevice_sdk=35\ndevice_abi=x86_64 (x86_64)") != NULL, "%s", info);
    char *kh = join(w.cfgdir, "kernel_hiding.status"), *cg = join(w.cfgdir, "crash_protection.status");
    char *ms = join(w.cfgdir, "modules.status"), *ws = join(w.cfgdir, "watcher.status");
    char *t = get(kh);
    CHECK(t && strcmp(t, "schema=1\nmode=auto\nsusfs=not_probed\nsusfs_version=\nunmount_owner=krizygisk\n") == 0, "%s", t);
    free(t);
    t = get(cg);
    CHECK(t && strncmp(t, "schema=1\nenabled=1\nboot_id=", 27) == 0, "%s", t);
    free(t);
    t = get(ms);
    CHECK(t && strcmp(t, "schema=1\nreporter=\n") == 0, "%s", t);
    free(t);
    wait_file_has(ws, "watcher_mode=inotify\n", 3000);
    t = get(ws);
    const char *keys[] = {"schema=1\n", "watcher_watch_state=active\n", "app_list_watch=active\n", "reload_total=1\n",
                          "last_result=initial\n", "last_error=none\n", "generation=1\n"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) CHECK(strstr(t, keys[i]), "%s missing:\n%s", keys[i], t);
    free(t);
    CHECK(has_log(&w, "I kzd64: Welcome to KriZygisk ("));
    CHECK(has_log(&w, "I kzd64: Current root implementation: Magisk"));
    CHECK(has_log(&w, "I kzd64: Loading module `modA`..."));
    CHECK(has_log(&w, "//cp64.sock"), "socket path as before (work dir + \"/\" + \"/cp64.sock\")");
    struct stat st;
    char *sock = join(w.work, "cp64.sock");
    CHECK(stat(sock, &st) == 0 && (st.st_mode & 0777) == 0777, "socket mode %o", st.st_mode & 0777);
    const char *status[] = {kh, cg, ms, ws};
    for (size_t i = 0; i < sizeof(status) / sizeof(*status); i++)
        CHECK(stat(status[i], &st) == 0 && (st.st_mode & 0777) == 0644, "%s mode %o", status[i], st.st_mode & 0777);
    free(kh), free(cg), free(ms), free(ws), free(sock);
    stop(&w);
}

static void read_modules_memfd_sealed(void) {
    struct world w = world();
    start(&w);
    struct zkd_module *m;
    size_t n = zkd_read_modules(10123, &m);
    // modB is disabled: listed (its index stays valid) but not served.
    CHECK(n == 2, "n=%zu", n);
    size_t a = strcmp(m[0].name, "modA") == 0 ? 0 : 1;
    CHECK(strcmp(m[a].name, "modA") == 0 && strcmp(m[1 - a].name, "modB") == 0 && m[1 - a].memfd < 0);
    if (a) { struct zkd_module t = m[0]; m[0] = m[1]; m[1] = t; } // the checks below look at modA
    char p[64], l[128];
    snprintf(p, sizeof(p), "/proc/self/fd/%d", m[0].memfd);
    ssize_t r = readlink(p, l, sizeof(l) - 1);
    CHECK(r > 0);
    l[r] = '\0';
    // The memfd name is per-boot (zygiskd.c set_module_memfd_names): the loader matches these
    // mappings by dev:inode, so there is no fixed public string. Check the shape only.
    const char *memfd_tail = "-code-cache (deleted)";
    CHECK(strncmp(l, "/memfd:", 7) == 0 && r >= (ssize_t) strlen(memfd_tail) &&
              strcmp(l + r - strlen(memfd_tail), memfd_tail) == 0,
          "%s", l);
    int seals = fcntl(m[0].memfd, F_GET_SEALS);
    CHECK(seals == (F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE), "seals %#x", seals);
    size_t ln;
    char *lib = read_file(w.lib, &ln, 0, NULL);
    struct stat st;
    CHECK(fstat(m[0].memfd, &st) == 0 && (size_t) st.st_size == ln);
    char *mem = malloc(ln);
    CHECK(pread(m[0].memfd, mem, ln, 0) == (ssize_t) ln && memcmp(mem, lib, ln) == 0, "memfd differs from the library");
    free(mem), free(lib);
    zkd_free_modules(m, n, true);
    stop(&w);
}

// No memfd_create (kernel before 3.17): the library is served from an unlinked file in the
// work directory, byte for byte, read-only (it cannot be sealed), and companions can reopen
// it through /proc/self/fd.
static void read_modules_no_memfd_fallback(void) {
    struct world w = world();
    setenv("ZD_HOST_NO_MEMFD", "1", 1);
    start(&w);
    unsetenv("ZD_HOST_NO_MEMFD");
    struct zkd_module *m;
    size_t n = zkd_read_modules(10123, &m);
    CHECK(n == 2, "n=%zu", n);
    size_t a = strcmp(m[0].name, "modA") == 0 ? 0 : 1;
    CHECK(strcmp(m[a].name, "modA") == 0 && m[a].memfd >= 0, "modA not served");
    char p[64], l[512];
    snprintf(p, sizeof(p), "/proc/self/fd/%d", m[a].memfd);
    ssize_t r = readlink(p, l, sizeof(l) - 1);
    CHECK(r > 0);
    l[r] = '\0';
    // Per-boot name: "<work>/.<token>-code-cache.XXXXXX (deleted)" (zygiskd.c library_tmpfile).
    char *want = xasprintf("%s/.", w.work);
    const char *tail = " (deleted)";
    CHECK(strncmp(l, want, strlen(want)) == 0 && strstr(l, "-code-cache.") != NULL &&
              (size_t) r > strlen(tail) && strcmp(l + r - strlen(tail), tail) == 0,
          "%s", l);
    size_t ln;
    char *lib = read_file(w.lib, &ln, 0, NULL);
    struct stat st;
    CHECK(fstat(m[a].memfd, &st) == 0 && (size_t) st.st_size == ln);
    CHECK((fcntl(m[a].memfd, F_GETFL) & O_ACCMODE) == O_RDONLY, "an unsealed file is passed writable");
    char *mem = malloc(ln);
    CHECK(pread(m[a].memfd, mem, ln, 0) == (ssize_t) ln && memcmp(mem, lib, ln) == 0, "file differs from the library");
    int re = open(p, O_RDONLY | O_CLOEXEC); // as a companion opens it
    CHECK(re >= 0, "reopen %s: %s", p, strerror(errno));
    memset(mem, 0, ln);
    CHECK(pread(re, mem, ln, 0) == (ssize_t) ln && memcmp(mem, lib, ln) == 0, "reopened file differs");
    close(re);
    CHECK(has_log(&w, "Failed to add seals"), "an unsealed file is not reported");
    free(mem), free(lib), free(want);
    zkd_free_modules(m, n, true);
    stop(&w);
}

static uint32_t shm_flags(int fd, uint32_t uid, bool *found) {
    void *p = mmap(NULL, 4 + 8192 * 8, PROT_READ, MAP_SHARED, fd, 0);
    CHECK(p != MAP_FAILED);
    const uint32_t *u = p;
    *found = false;
    uint32_t f = 0;
    for (size_t i = 0; i < 8192; i++)
        if (u[1 + 2 * i] == uid) {
            *found = true;
            f = u[2 + 2 * i];
        }
    munmap(p, 4 + 8192 * 8);
    return f;
}

static void process_flags_and_shared_cache(void) {
    struct world w = world();
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "last_result=initial", 3000); // the watcher runs: caching allowed
    uint32_t base = F_WANT_REPORT | F_ROOT_IS_MAGISK;
    uint32_t f = zkd_get_process_flags(10077);
    CHECK(f == (base | F_GRANTED_ROOT), "granted: %#x", f);
    f = zkd_get_process_flags(10088);
    CHECK(f == (base | F_ON_DENYLIST), "denylist: %#x", f);
    // denylist_mode defaults to 2 ("unmount and load modules") for the root manager's list; an
    // app on KriZygisk's own exclusion list (exclude_unmount=1) is unmounted and loads none.
    f = zkd_get_process_flags(10001);
    CHECK(f == (base | F_ON_DENYLIST | F_EXCLUDED), "excluded: %#x", f);
    f = zkd_get_process_flags(1000);
    CHECK(f == base, "system: %#x", f);
    int shm = zkd_get_shared_memory_fd();
    CHECK(shm >= 0);
    char p[64], l[128];
    snprintf(p, sizeof(p), "/proc/self/fd/%d", shm);
    ssize_t r = readlink(p, l, sizeof(l) - 1);
    l[r > 0 ? r : 0] = '\0';
    CHECK(strcmp(l, "/memfd:gfxstats-shm (deleted)") == 0, "%s", l);
    CHECK((fcntl(shm, F_GETFL) & O_ACCMODE) == O_RDONLY, "the cache handle must be read-only");
    CHECK(mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, shm, 0) == MAP_FAILED);
    bool found;
    CHECK(shm_flags(shm, 10001, &found) == (base | F_ON_DENYLIST | F_EXCLUDED) && found, "cached");
    // A config change: published, the cache cleared, the next answer recomputed.
    char *tmp = join(w.cfgdir, "config.prop.tmp");
    put(tmp, "exclude_apps=com.example.alpha\nexclude_unmount=0\ndenylist_mode=1\n");
    CHECK(rename(tmp, w.cfg) == 0);
    wait_file_has(ws, "generation=2", 3000);
    shm_flags(shm, 10001, &found);
    CHECK(!found, "the cache was not cleared");
    f = zkd_get_process_flags(10001);
    CHECK(f == (base | F_EXCLUDED), "exclude_unmount=0: %#x", f);
    f = zkd_get_process_flags(10088);
    CHECK(f == (base | F_ON_DENYLIST | F_EXCLUDED), "denylist_mode=1: %#x", f);
    CHECK(has_log(&w, "I kzd64: denylist_mode is now 1"));
    // denylist_mode=1 answers for the exclusion list too: unmounted and no module loads.
    put(tmp, "exclude_apps=com.example.alpha\nexclude_unmount=1\ndenylist_mode=1\n");
    CHECK(rename(tmp, w.cfg) == 0);
    wait_file_has(ws, "generation=3", 3000);
    f = zkd_get_process_flags(10001);
    CHECK(f == (base | F_EXCLUDED | F_ON_DENYLIST), "excluded under denylist_mode=1: %#x", f);
    close(shm);
    free(tmp), free(ws);
    stop(&w);
}

static bool shm_has(int shm, uint32_t uid) {
    bool found;
    shm_flags(shm, uid, &found);
    return found;
}

struct shm_gone {
    int shm;
    uint32_t uid;
};
static bool shm_gone(void *p) {
    struct shm_gone *g = p;
    return !shm_has(g->shm, g->uid);
}
static bool shm_there(void *p) { return !shm_gone(p); }

// A root grant changed in the Magisk app: magisk.db is written, the watcher reads it again and
// clears the shared cache, so Zygote does not keep the old answer (before f1e7add's port the
// cache kept it until something else cleared it).
static void magisk_db_change_clears_cached_flags(void) {
    struct world w = world();
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "magisk_db_watch=active", 3000);
    uint32_t base = F_WANT_REPORT | F_ROOT_IS_MAGISK;
    CHECK(zkd_get_process_flags(10077) == (base | F_GRANTED_ROOT));
    int shm = zkd_get_shared_memory_fd();
    struct shm_gone g = {shm, 10077};
    CHECK(shm >= 0 && wait_for(3000, shm_there, &g), "the answer was not cached");
    char *pol = join(w.root, "bin/policies"), *db = join(w.root, "data/adb/magisk.db");
    put(pol, "u=10050 0\n");
    put(db, "db changed");
    CHECK(wait_for(3000, shm_gone, &g), "the cached answer stayed after magisk.db changed");
    CHECK(zkd_get_process_flags(10077) == base);
    CHECK(zkd_get_process_flags(10050) == (base | F_GRANTED_ROOT));
    // A grant with an end is answered, but never cached: nothing would clear it at that time.
    struct shm_gone perm = {shm, 10050}, timed = {shm, 10060};
    char *t = xasprintf("u=10050 0\nu=10060 %lld\n", (long long) time(NULL) + 600);
    put(pol, t);
    put(db, "db changed again");
    CHECK(wait_for(3000, shm_gone, &perm));
    CHECK(zkd_get_process_flags(10060) == (base | F_GRANTED_ROOT));
    CHECK(zkd_get_process_flags(10050) == (base | F_GRANTED_ROOT));
    CHECK(wait_for(3000, shm_there, &perm) && shm_gone(&timed), "a timed grant was cached");
    free(t);
    close(shm);
    free(pol), free(db), free(ws);
    stop(&w);
}

// The same for a manager without a database: APatch's package_config (KernelSU's .allowlist goes
// the same way). An app's root grant is withdrawn, then it is put on the umount list.
static void root_policy_change_clears_cached_flags(void) {
    struct world w = world();
    char *magisk = join(w.root, "bin/magisk"), *apd = join(w.root, "bin/apd"), *ap = join(w.root, "data/adb/ap");
    char *pc = join(ap, "package_config");
    CHECK(unlink(magisk) == 0);
    script(apd, "echo apd 11000");
    mkdirs(ap);
    put(pc, "pkg,exclude,allow,uid,to_uid,sctx\ncom.a,0,1,10077,0,x\n");
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "root_policy_watch=active", 3000);
    uint32_t f = zkd_get_process_flags(10077);
    CHECK((f & F_GRANTED_ROOT) && !(f & F_ON_DENYLIST), "%x", f);
    int shm = zkd_get_shared_memory_fd();
    struct shm_gone g = {shm, 10077};
    CHECK(shm >= 0 && wait_for(3000, shm_there, &g), "the answer was not cached");
    put(pc, "pkg,exclude,allow,uid,to_uid,sctx\ncom.a,1,0,10077,0,x\n");
    CHECK(wait_for(3000, shm_gone, &g), "the cached answer stayed after the policy changed");
    f = zkd_get_process_flags(10077);
    CHECK(!(f & F_GRANTED_ROOT) && (f & F_ON_DENYLIST), "%x", f);
    CHECK(wait_for(3000, shm_there, &g), "the new answer is not cached");
    close(shm);
    free(magisk), free(apd), free(ap), free(pc), free(ws);
    stop(&w);
}

// A binary at /data/adb/apd is asked only when APatch started this chain (it exports APATCH).
// Left there by an earlier install it is no second root solution.
static void apd_left_behind_is_not_a_second_root(void) {
    unsetenv("APATCH");
    struct world w = world();
    char *apd = join(w.root, "data/adb/apd");
    script(apd, "echo apd 11000");
    start(&w);
    uint32_t f = zkd_get_process_flags(10077);
    CHECK((f & F_ROOT_IS_MAGISK) && !(f & F_ROOT_IS_APATCH), "%x", f);
    free(apd);
    stop(&w);
}

// With APATCH set and no apd on PATH, the fixed path is how APatch is found.
static void apd_fixed_path_is_asked_under_apatch(void) {
    struct world w = world();
    char *magisk = join(w.root, "bin/magisk"), *apd = join(w.root, "data/adb/apd");
    CHECK(unlink(magisk) == 0);
    script(apd, "echo apd 11000");
    setenv("APATCH", "true", 1);
    start(&w);
    unsetenv("APATCH");
    uint32_t f = zkd_get_process_flags(10077);
    CHECK((f & F_ROOT_IS_APATCH) && !(f & F_ROOT_IS_MAGISK), "%x", f);
    free(apd), free(magisk);
    stop(&w);
}

// Two solutions that both answer: no root flag goes out and the log names them.
static void several_root_solutions_are_named(void) {
    struct world w = world();
    char *apd = join(w.root, "data/adb/apd");
    script(apd, "echo apd 11000");
    setenv("APATCH", "true", 1);
    start(&w);
    unsetenv("APATCH");
    uint32_t f = zkd_get_process_flags(10077);
    CHECK(!(f & (F_ROOT_IS_APATCH | F_ROOT_IS_MAGISK)), "%x", f);
    char *log = logtext(&w);
    CHECK(strstr(log, "More than one root solution answered: APatch Magisk") != NULL, "%s", log);
    free(log), free(apd);
    stop(&w);
}

// magiskd not answering yet: the flags go out without the Magisk answers and are not cached;
// once magisk.db can be read they are right and cached.
static void unread_magisk_db_is_not_cached(void) {
    struct world w = world();
    char *fails = join(w.root, "bin/sqlite_fails"), *db = join(w.root, "data/adb/magisk.db");
    put(fails, "");
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "magisk_db_watch=active", 3000);
    uint32_t base = F_WANT_REPORT | F_ROOT_IS_MAGISK;
    CHECK(zkd_get_process_flags(10077) == base);
    int shm = zkd_get_shared_memory_fd();
    sleep_ms(300); // a cache insert would follow the answer
    CHECK(shm >= 0 && !shm_has(shm, 10077), "an answer without magisk.db was cached");
    CHECK(unlink(fails) == 0);
    CHECK(zkd_get_process_flags(10077) == (base | F_GRANTED_ROOT));
    // The daemon caches after it answered: wait for it.
    struct shm_gone g = {shm, 10077};
    CHECK(wait_for(3000, shm_there, &g), "the answer after magisk.db was read is not cached");
    CHECK(has_log(&w, "W kzd64: magisk.db unreadable; keeping the last answers"));
    close(shm);
    free(fails), free(db), free(ws);
    stop(&w);
}

// The daemon's memory estimate of a module library (mem.<id> in modules.status).
static uint32_t lib_kb(const char *lib, bool whole) {
    int fd = open(lib, O_RDONLY | O_CLOEXEC);
    uint32_t kb = zd_elf_dirty_kb(fd, (size_t) sysconf(_SC_PAGESIZE), whole);
    close(fd);
    return kb;
}

static void report_module_loads_writes_status(void) {
    struct world w = world();
    start(&w);
    const char *names[] = {"modA", "ghost", "modA"};
    const uint8_t codes[] = {2, 1, 9};
    CHECK(zkd_report_module_loads("app", names, codes, NULL, 3));
    char *ms = join(w.cfgdir, "modules.status");
    char *t = get(ms), *want = xstrdup("schema=1\nreporter=app\nmodule=modA|dlopen_failed\n"); // no mem line: not loaded
    CHECK(t && strcmp(t, want) == 0, "%s", t);
    free(t), free(want);
    CHECK(has_log(&w, "W kzd64: Module `modA` did not load in app: dlopen_failed"));
    uint32_t f = zkd_get_process_flags(10050);
    CHECK(!(f & F_WANT_REPORT), "still asking for a report: %#x", f);
    free(ms);
    stop(&w);
}

// v3.5: a module refused after its entry ran is reported with the cause, end to end through
// the loader's client; the daemon logs it and writes it to modules.status.
static void report_module_loads_names_the_reject_cause(void) {
    struct world w = world();
    start(&w);
    char *ms = join(w.cfgdir, "modules.status");
    const uint8_t causes[] = {ZKD_LOAD_REJECTED_API, ZKD_LOAD_REJECTED_UNREGISTERED, ZKD_LOAD_REJECTED_INCOMPLETE};
    const char *words[] = {"rejected_api", "rejected_unregistered", "rejected_incomplete"};
    for (size_t i = 0; i < 3; i++) {
        const char *names[] = {"modA"};
        const uint8_t codes[] = {causes[i]};
        CHECK(zkd_report_module_loads("app", names, codes, NULL, 1));
        char *want = xasprintf("schema=1\nreporter=app\nmodule=modA|%s\n", words[i]);
        char *line = xasprintf("W kzd64: Module `modA` did not load in app: %s", words[i]);
        char *t = get(ms);
        CHECK(t && strcmp(t, want) == 0, "%s", t);
        CHECK(has_log(&w, line), "%s", line);
        free(t), free(want), free(line);
    }
    free(ms);
    stop(&w);
}

// What a module did in system_server outlives the reports of apps.
static void report_module_loads_keeps_system_server(void) {
    struct world w = world();
    start(&w);
    const char *names[] = {"modA"};
    const uint8_t bad[] = {2}, good[] = {1};
    char *ms = join(w.cfgdir, "modules.status");
    CHECK(zkd_report_module_loads("system_server", names, bad, NULL, 1));
    CHECK(zkd_report_module_loads("app", names, good, NULL, 1));
    char *t = get(ms);
    CHECK(t && strstr(t, "server.modA=dlopen_failed\n"), "%s", t);
    free(t), free(ms);
    stop(&w);
}

static size_t count_of(const char *t, const char *needle) {
    size_t n = 0;
    for (const char *p = t ? t : ""; (p = strstr(p, needle)) != NULL; p += strlen(needle)) n++;
    return n;
}

// A failure is logged and noted in kmsg once: again only when its cause changes, never per launch.
static void report_module_loads_notes_once(void) {
    struct world w = world();
    start(&w);
    char *ev = join(w.cfgdir, "events.log");
    const char *names[] = {"modA"};
    const char *log_dl = "W kzd64: Module `modA` did not load in app: dlopen_failed";
    const char *ev_dl = " module modA did not load in app: dlopen_failed\n";
    const char *log_ne = "W kzd64: Module `modA` did not load in app: no_entry";
    const uint8_t seq[] = {ZKD_LOAD_DLOPEN_FAILED, ZKD_LOAD_DLOPEN_FAILED, ZKD_LOAD_NO_ENTRY, ZKD_LOAD_SKIPPED,
                           ZKD_LOAD_NO_ENTRY, ZKD_LOAD_LOADED, ZKD_LOAD_DLOPEN_FAILED};
    // expected count of dlopen_failed / no_entry lines after each report
    const size_t want_dl[] = {1, 1, 1, 1, 1, 1, 2}, want_ne[] = {0, 0, 1, 1, 1, 1, 1};
    for (size_t i = 0; i < sizeof(seq); i++) {
        CHECK(zkd_report_module_loads("app", names, &seq[i], NULL, 1));
        char *l = logtext(&w), *e = get(ev);
        CHECK(count_of(l, log_dl) == want_dl[i] && count_of(e, ev_dl) == want_dl[i], "step %zu: dlopen_failed %zu/%zu", i,
              count_of(l, log_dl), count_of(e, ev_dl));
        CHECK(count_of(l, log_ne) == want_ne[i], "step %zu: no_entry %zu", i, count_of(l, log_ne));
        free(l), free(e);
    }
    free(ev);
    stop(&w);
}

// Which modules a uid gets: disable/remove now, scope.prop and scope.auto (both must pass).
static int served(uint32_t uid, const char *name) {
    struct zkd_module *m;
    size_t n = zkd_read_modules(uid, &m);
    int r = -1; // -1 not listed, 0 listed without fd, 1 served
    for (size_t i = 0; i < n; i++)
        if (strcmp(m[i].name, name) == 0) r = m[i].memfd >= 0;
    zkd_free_modules(m, n, true);
    return r;
}

static void module_scope_and_hot_enable(void) {
    struct world w = world();
    start(&w);
    CHECK(served(10123, "modA") == 1 && served(10123, "modB") == 0);
    int fd = raw_connect(&w); // the old ReadModules lists the enabled prefix, as before
    zkd_write_u8(fd, ZKD_READ_MODULES);
    CHECK(zkd_read_usize(fd) == 1);
    char *nm = zkd_read_string(fd, NULL);
    int mfd = zkd_recv_fd(fd);
    CHECK(nm && strcmp(nm, "modA") == 0 && mfd >= 0, "%s", nm ? nm : "");
    free(nm), close(mfd), close(fd);
    char *dis = xasprintf("%s/modB/disable", w.modules), *rem = xasprintf("%s/modA/remove", w.modules);
    CHECK(unlink(dis) == 0);
    CHECK(served(10123, "modB") == 1, "an enabled module is not served without a reboot");
    char *sp = join(w.cfgdir, "scope.prop"), *sa = join(w.cfgdir, "scope.auto");
    put(sp, "modA=+10999\nmodB=+10123\n");
    CHECK(served(10123, "modA") == 0 && served(1010999, "modA") == 1 && served(10123, "modB") == 1);
    // ColorOS/OxygenOS dual apps run as user 999: the same app id, so the same scope.
    CHECK(served(99910999, "modA") == 1 && served(99910123, "modA") == 0, "dual app (user 999) scope");
    put(sa, "modB=-10123\n");
    CHECK(served(10123, "modB") == 0 && served(10124, "modB") == 0, "scope.auto alone decided");
    // Contract C-A: zygisk/dormant in the module's own directory, live in both directions.
    char *dz = xasprintf("%s/modA/zygisk/dormant", w.modules), *ms = join(w.cfgdir, "modules.status");
    put(dz, "");
    CHECK(served(1010999, "modA") == 0, "a dormant module is served");
    wait_file_has(ms, "\ndormant.modA=1\n", 3000);
    CHECK(unlink(dz) == 0);
    CHECK(served(1010999, "modA") == 1, "a woken module is not served");
    struct fcheck still = {ms, "dormant."};
    CHECK(wait_for(3000, file_lacks, &still), "dormant line stayed:\n%s", get(ms));
    // Dormant, then marked for removal: the dormant line goes with the next request.
    put(dz, "");
    CHECK(served(1010999, "modA") == 0);
    wait_file_has(ms, "\ndormant.modA=1\n", 3000);
    put(rem, "");
    CHECK(served(1010999, "modA") == 0, "a module marked for removal is served");
    CHECK(wait_for(3000, file_lacks, &still), "dormant line stayed after remove:\n%s", get(ms));
    free(dis), free(rem), free(sp), free(sa), free(dz), free(ms);
    stop(&w);
}

// A skipped entry keeps the last real verdict; costs are averaged; failures land in events.log.
static void module_cost_and_events(void) {
    struct world w = world();
    start(&w);
    const char *names[] = {"modA", "modB"};
    uint8_t codes[] = {ZKD_LOAD_LOADED, ZKD_LOAD_NO_ENTRY};
    uint32_t costs[] = {100, 0};
    const uint32_t ka = lib_kb(w.lib, false), kb = lib_kb(getenv("ZD_TESTMODB"), false);
    CHECK(ka > 0 && kb > 0 && lib_kb(w.lib, true) > ka, "writable %u/%u KB", ka, kb);
    CHECK(zkd_report_module_loads("app", names, codes, costs, 2));
    char *ms = join(w.cfgdir, "modules.status"), *ev = join(w.cfgdir, "events.log");
    char *t = get(ms), *want = xasprintf("schema=1\nreporter=app\nmodule=modA|loaded\nmodule=modB|no_entry\ncost.modA=100\n"
                                         "mem.modA=%u\n", ka); // modB did not load: no mem line
    CHECK(t && strcmp(t, want) == 0, "%s", t);
    free(t), free(want);
    codes[0] = ZKD_LOAD_SKIPPED, costs[0] = 999;
    CHECK(zkd_report_module_loads("app", names, codes, costs, 1));
    t = get(ms), want = xasprintf("schema=1\nreporter=app\nmodule=modA|loaded\ncost.modA=100\nmem.modA=%u\n", ka);
    CHECK(t && strcmp(t, want) == 0, "%s", t);
    free(t), free(want);
    codes[0] = ZKD_LOAD_LOADED, costs[0] = 200;
    CHECK(zkd_report_module_loads("app", names, codes, costs, 1));
    t = get(ms);
    CHECK(t && strstr(t, "cost.modA=125\n"), "%s", t);
    free(t);
    t = get(ev);
    CHECK(t && strstr(t, " module modB did not load in app: no_entry\n") && !strstr(t, "skipped"), "%s", t ? t : "(none)");
    free(t);
    // anonymous_memory=1 copies the whole image into each process: the estimate follows a refresh.
    put(w.cfg, "anonymous_memory=1\n");
    CHECK(zkd_refresh_modules());
    CHECK(zkd_report_module_loads("app", names, codes, costs, 1));
    t = get(ms), want = xasprintf("mem.modA=%u\n", lib_kb(w.lib, true));
    CHECK(t && strstr(t, want), "%s", t);
    free(t), free(want);
    // Module reads never ask for a report again nor clear the flag cache (the shared memory
    // version only moves on a clear or an insert); an unasked report does not clear it either.
    CHECK(!(zkd_get_process_flags(10050) & F_WANT_REPORT));
    int shm = zkd_get_shared_memory_fd();
    CHECK(shm >= 0);
    const uint32_t *ver = mmap(NULL, 4, PROT_READ, MAP_SHARED, shm, 0);
    CHECK(ver != MAP_FAILED);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "reload_total=2\n", 3000); // anonymous_memory=1 above was read: no clear in flight
    free(ws);
    sleep_ms(100); // the cache insert follows the flags answer
    uint32_t v0 = *ver;
    for (int i = 0; i < 256; i++) served(10123, "modA");
    CHECK(zkd_report_module_loads("app", names, codes, costs, 1));
    CHECK(*ver == v0, "shared cache cleared %u times by module reads", (*ver - v0) / 2);
    CHECK(!(zkd_get_process_flags(10050) & F_WANT_REPORT), "256 reads re-armed the report");
    munmap((void *) ver, 4), close(shm);
    free(ms), free(ev);
    stop(&w);
}

static void untrusted_peer_is_refused(void) {
    struct world w = world();
    start(&w);
    chmod(w.work, 0755);
    pid_t c = fork();
    if (c == 0) {
        CHECK(setgid(10123) == 0 && setuid(10123) == 0);
        struct zkd_module *m;
        CHECK(zkd_read_modules(10123, &m) == 0);
        int fd = raw_connect(&w);
        zkd_write_u8(fd, ZKD_GET_PROCESS_FLAGS);
        zkd_write_u32(fd, 10077);
        CHECK(zkd_read_u32(fd) == 0, "flags for an app peer");
        close(fd);
        CHECK(zkd_get_shared_memory_fd() < 0);
        CHECK(!zkd_refresh_modules());
        CHECK(zkd_connect_companion(0) < 0, "a root companion for an app peer");
        const char *names[] = {"modA"};
        const uint8_t codes[] = {1};
        CHECK(!zkd_report_module_loads("app", names, codes, NULL, 1));
        struct zkd_zn_plan_entry *plan;
        CHECK(zkd_get_zn_plan("zygote64", 8, "/system/bin/app_process64", 25, 1, &plan) == 0);
        CHECK(zkd_update_mount_namespace(ZKD_NS_ROOT) < 0);
        _exit(0);
    }
    int st;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child failed");
    CHECK(has_log(&w, "W kzd64: ReadModulesUid: rejecting request from untrusted peer Some(10123)"));
    CHECK(has_log(&w, "W kzd64: GetProcessFlags: rejecting request from non-root peer Some(10123)"));
    stop(&w);
}

static void zn_plan_and_report(void) {
    struct world w = world();
    start(&w);
    struct zkd_zn_plan_entry *plan;
    size_t n = zkd_get_zn_plan("zygote64", 8, "/system/bin/app_process64", 25, 1, &plan);
    CHECK(n == 1, "plan %zu", n);
    char *want = xasprintf("%s/znmod/lib/libzn.so", w.modules);
    char *canon = realpath(want, NULL);
    CHECK(strcmp(plan[0].lib_path, canon) == 0, "%s", plan[0].lib_path);
    CHECK(plan[0].companion);
    char p[64], l[128];
    snprintf(p, sizeof(p), "/proc/self/fd/%d", plan[0].lib_fd);
    ssize_t r = readlink(p, l, sizeof(l) - 1);
    l[r > 0 ? r : 0] = '\0';
    // Per-boot ZN memfd name; matched by dev:inode, shape-checked here (see read_modules above).
    const char *zn_tail = "-code-cache (deleted)";
    CHECK(strncmp(l, "/memfd:", 7) == 0 && r >= (ssize_t) strlen(zn_tail) &&
              strcmp(l + r - strlen(zn_tail), zn_tail) == 0,
          "%s", l);
    zkd_free_zn_plan(plan, n, true);
    CHECK(zkd_get_zn_plan("surfaceflinger", 14, "/system/bin/surfaceflinger", 26, 1, &plan) == 0);
    zkd_report_zn_module(canon, strlen(canon), true);
    char *state = join(w.work, "zn_modules_state");
    char *line = xasprintf("injected %s\n", canon);
    char *t = get(state);
    CHECK(t && strcmp(t, line) == 0, "%s", t);
    free(t);
    zkd_report_zn_module(canon, strlen(canon), false);
    t = get(state);
    CHECK(t && strncmp(t, "failed ", 7) == 0, "%s", t);
    free(t);
    zkd_report_zn_module("/etc/passwd", 11, true); // outside the modules dir: ignored, acked
    CHECK(has_log(&w, "ignoring report for `/etc/passwd` outside the modules directory"));
    free(want), free(canon), free(state), free(line);
    stop(&w);
}

// K21: zygisk_only=1 in config.prop empties every ZN plan; the switch is read per request.
static void zygisk_only_empties_zn_plan(void) {
    struct world w = world();
    start(&w);
    put(w.cfg, "zygisk_only=1\n");
    struct zkd_zn_plan_entry *plan;
    CHECK(zkd_get_zn_plan("zygote64", 8, "/system/bin/app_process64", 25, 1, &plan) == 0);
    CHECK(has_log(&w, "I kzd64: Zygisk only: no ZN module for zygote64"));
    put(w.cfg, "zygisk_only=0\n");
    size_t n = zkd_get_zn_plan("zygote64", 8, "/system/bin/app_process64", 25, 1, &plan);
    CHECK(n == 1, "plan %zu", n);
    zkd_free_zn_plan(plan, n, true);
    stop(&w);
}

// zn_services (NyaZygisk b0e1477): GetZnFilePlan, the native-service plan, is empty while the
// switch is off; on, the library comes as a read-only copy in <work>/zn_libs, not a memfd.
static void zn_file_plan_needs_zn_services(void) {
    struct world w = world();
    char *zt = xasprintf("%s/znmod/zn_modules.txt", w.modules);
    put(zt, "name=zygote64 companion lib/libzn.so\npath=/system/bin/surfaceflinger lib/libzn.so\n");
    start(&w);
    struct zkd_zn_plan_entry *plan;
    CHECK(zkd_get_zn_file_plan("surfaceflinger", 14, "/system/bin/surfaceflinger", 26, 1, &plan) == 0);
    CHECK(has_log(&w, "zn_services is off: no ZN module for native service surfaceflinger"));
    put(w.cfg, "zn_services=1\n");
    size_t n = zkd_get_zn_file_plan("surfaceflinger", 14, "/system/bin/surfaceflinger", 26, 1, &plan);
    CHECK(n == 1, "plan %zu", n);
    if (n == 1) {
        CHECK(!plan[0].companion);
        char p[64], l[512];
        snprintf(p, sizeof(p), "/proc/self/fd/%d", plan[0].lib_fd);
        ssize_t r = readlink(p, l, sizeof(l) - 1);
        l[r > 0 ? r : 0] = '\0';
        char *dir = join(w.work, "zn_libs/");
        CHECK(strncmp(l, dir, strlen(dir)) == 0 && strstr(l, "_libzn.so"), "%s", l);
        struct stat st;
        CHECK(fstat(plan[0].lib_fd, &st) == 0 && (st.st_mode & 07777) == 0644, "%o", st.st_mode);
        CHECK(fcntl(plan[0].lib_fd, F_GETFL) >= 0 && (fcntl(plan[0].lib_fd, F_GETFL) & O_ACCMODE) == O_RDONLY);
        free(dir);
        zkd_free_zn_plan(plan, n, true);
    }
    // The zygote plan is not affected by the switch and stays a memfd.
    n = zkd_get_zn_plan("zygote64", 8, "/system/bin/app_process64", 25, 1, &plan);
    CHECK(n == 1, "plan %zu", n);
    zkd_free_zn_plan(plan, n, true);
    free(zt);
    stop(&w);
}

// K13: launch.status from the reports of root peers; an app peer's report is dropped.
static void launch_time_status(void) {
    struct world w = world();
    start(&w);
    char *ls = join(w.cfgdir, "launch.status");
    zkd_report_launch_time(1500);
    zkd_report_launch_time(500);
    zkd_report_launch_time(900);
    wait_file_has(ls, "samples=3\n", 3000);
    char *t = get(ls);
    const char *want = "schema=1\nsamples=3\nwindow=3\nmedian_us=900\np90_us=1500\nmax_us=1500\nipc_total=";
    CHECK(t && strncmp(t, want, strlen(want)) == 0 && strstr(t, "\nstatus_writes="), "%s", t);
    free(t);
    chmod(w.work, 0755);
    pid_t c = fork();
    if (c == 0) {
        CHECK(setgid(10123) == 0 && setuid(10123) == 0);
        zkd_report_launch_time(1);
        _exit(0);
    }
    int st;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child failed");
    CHECK(wait_for_log(&w, "ReportLaunchTime: rejecting request from non-root peer"), "app report not refused");
    t = get(ls);
    CHECK(t && strstr(t, "samples=3\n"), "%s", t);
    free(t), free(ls);
    stop(&w);
}

static unsigned status_key(const char *path, const char *key);

// ---- skip map: app starts with no module in scope do not ask the daemon (zkd_shm.h)

// Publishes the map: the daemon computes it on a ReadModulesUid (system_server asks first at boot).
static void publish(void) {
    struct zkd_module *m;
    size_t n = zkd_read_modules(1000, &m);
    zkd_free_modules(m, n, true);
}

// Past the racy timestamp window: a scope file changed just now publishes no map.
static void aged(void) { usleep(ZD_SCOPE_RACY_NS / 1000 + 10000); }

static void scope_both(struct world *w, const char *text) {
    char *sp = join(w->cfgdir, "scope.prop");
    put(sp, text);
    free(sp);
    aged();
}

static void skip_happens_without_ipc(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate(); // what Zygote does before each fork
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    CHECK(!zkd_no_module_for(10123), "no map before the first ReadModulesUid");
    publish();
    CHECK(zkd_no_module_for(10123) && zkd_no_module_for(99910123) && zkd_no_module_for(10500), "out of every scope");
    CHECK(!zkd_no_module_for(10999) && !zkd_no_module_for(1010999), "in scope: asks");
    CHECK(served(10123, "modA") == 0 && served(10123, "modB") == 0 && served(10999, "modA") == 1, "the daemon agrees");
    // The checks talk to nobody: launch.status counts the daemon's requests.
    char *ls = join(w.cfgdir, "launch.status");
    zkd_report_launch_time(100);
    wait_file_has(ls, "samples=1\n", 3000);
    unsigned before = status_key(ls, "\nipc_total=");
    for (int i = 0; i < 100; i++) CHECK(zkd_no_module_for(10123));
    zkd_report_launch_time(100 | 1u << 31); // a skipped start's sample
    wait_file_has(ls, "samples=2\n", 3000);
    CHECK(status_key(ls, "\nipc_total=") == before + 1, "100 checks made requests: %u -> %u", before, status_key(ls, "\nipc_total="));
    CHECK(status_key(ls, "\nskipped_samples=") == 1 && status_key(ls, "\nmax_us=") == 100, "%s", get(ls));
    CHECK(status_key(ls, "\nskip_publish_total=") == 1, "%s", get(ls));
    free(ls);
    stop(&w);
}

// Changing the scope: the very next start sees it, with no wait for any watcher.
static void scope_edit_reaches_the_next_launch(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate();
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    scope_both(&w, "modA=+10999,+10123\nmodB=+10999\n");
    CHECK(!zkd_no_module_for(10123), "an app just added to a scope would start without the module");
    CHECK(!zkd_no_module_for(10500), "unchanged ids also ask until the map is republished");
    CHECK(served(10123, "modA") == 1); // that request republished it
    CHECK(!zkd_no_module_for(10123) && zkd_no_module_for(10500), "republished");
    // Replaced by rename (how diagnostics.sh writes it), and a new scope.auto.
    char *tmp = join(w.cfgdir, "scope.tmp"), *sp = join(w.cfgdir, "scope.prop"), *sa = join(w.cfgdir, "scope.auto");
    put(tmp, "modA=+10999\nmodB=+10999\n");
    CHECK(rename(tmp, sp) == 0);
    CHECK(!zkd_no_module_for(10123) && !zkd_no_module_for(10500), "renamed file");
    aged();
    publish();
    CHECK(zkd_no_module_for(10123));
    put(sa, "modA=-10999\n");
    CHECK(!zkd_no_module_for(10123), "scope.auto created");
    aged();
    publish();
    CHECK(zkd_no_module_for(10123) && !zkd_no_module_for(10999));
    CHECK(unlink(sa) == 0);
    CHECK(!zkd_no_module_for(10123), "scope.auto removed");
    free(tmp), free(sp), free(sa);
    stop(&w);
}

// A module without a scope line loads everywhere, so nothing is skipped; a disabled one counts too
// (enabling it takes effect at the next start, without a refresh).
static void unscoped_module_no_skip(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate();
    publish();
    CHECK(!zkd_no_module_for(10123) && !zkd_no_module_for(10500) && !zkd_no_module_for(0), "modA has no scope");
    scope_both(&w, "modA=+10999\n"); // modB: disabled, no scope line
    publish();
    CHECK(!zkd_no_module_for(10123), "a disabled module without scope still blocks skipping");
    char *dis = xasprintf("%s/modB/disable", w.modules);
    CHECK(unlink(dis) == 0);
    CHECK(!zkd_no_module_for(10123) && served(10123, "modB") == 1, "enabled: served at once");
    put(dis, "");
    char *dz = xasprintf("%s/modB/zygisk/dormant", w.modules);
    put(dz, "");
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    free(dis), free(dz);
    stop(&w);
}

// A new module snapshot takes the map back at once; the next ReadModulesUid publishes again.
static void refresh_invalidates_the_map(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate();
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    add_module(&w, "modC", w.lib);
    CHECK(zkd_refresh_modules());
    CHECK(!zkd_no_module_for(10123), "the map outlived the refresh");
    CHECK(served(10123, "modC") == 1);
    publish();
    CHECK(!zkd_no_module_for(10123), "modC has no scope");
    scope_both(&w, "modA=+10999\nmodB=+10999\nmodC=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    zkd_zygote_restart();
    char *state = join(w.work, "zn_modules_state");
    wait_file_has(state, "\n", 3000);
    CHECK(!zkd_no_module_for(10123), "the map outlived a Zygote restart");
    free(state);
    stop(&w);
}

// DenyList, exclusion and unmount come from the flags, which the map does not touch.
static void denylisted_app_unchanged(void) {
    struct world w = world();
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "last_result=initial", 3000);
    zkd_shm_revalidate();
    uint32_t deny = zkd_get_process_flags(10088), excl = zkd_get_process_flags(10001);
    CHECK(deny & F_ON_DENYLIST && excl & F_ON_DENYLIST, "%#x %#x", deny, excl);
    int shm = zkd_get_shared_memory_fd();
    struct shm_gone g = {shm, 10088};
    CHECK(wait_for(3000, shm_there, &g), "not cached");
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10088) && zkd_no_module_for(10001));
    CHECK(shm_has(shm, 10088) && shm_has(shm, 10001), "publishing the map cleared the flag cache");
    CHECK(zkd_get_process_flags(10088) == deny && zkd_get_process_flags(10001) == excl, "flags changed");
    close(shm);
    free(ws);
    stop(&w);
}

// The daemon restarted (ksud unload, a crash): Zygote must read the new daemon's memory. Before
// v4.2 it kept the first mapping for good, flags of the dead daemon included.
static void daemon_restart_remaps(void) {
    struct world w = world();
    start(&w);
    char *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "last_result=initial", 3000);
    zkd_shm_revalidate();
    uint32_t base = F_WANT_REPORT | F_ROOT_IS_MAGISK;
    CHECK(zkd_get_process_flags(10001) == (base | F_ON_DENYLIST | F_EXCLUDED));
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    // Stop, change the config while no daemon runs, start a new one.
    kill(-w.daemon, SIGKILL), kill(w.daemon, SIGKILL);
    waitpid(w.daemon, NULL, 0);
    put(w.cfg, "exclude_apps=\n");
    // Its socket file stays: the old map still answers, as ReadModules failing (no module) would.
    zkd_shm_revalidate();
    start(&w);
    wait_file_has(ws, "last_result=initial", 3000);
    zkd_shm_revalidate();
    CHECK(!zkd_no_module_for(10123), "the new daemon has published nothing yet");
    uint32_t f = zkd_get_process_flags(10001);
    CHECK(!(f & F_EXCLUDED), "flags of the dead daemon: %#x", f);
    publish();
    CHECK(zkd_no_module_for(10123), "the new daemon's map");
    free(ws);
    stop(&w);
}

// The racy timestamp rule: a scope file changed within a coarse clock tick could change again
// with the same inode, size and ctime, so no map is published for it until it is older.
static void fresh_scope_publishes_later(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate();
    char *sp = join(w.cfgdir, "scope.prop");
    put(sp, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(!zkd_no_module_for(10123), "a map for a file written just now");
    aged();
    publish();
    CHECK(zkd_no_module_for(10123), "an aged file publishes");
    free(sp);
    stop(&w);
}

// Skipped starts never reach ReadModulesUid; the sampled launch report keeps dormant.<id> current.
static void dormant_seen_without_read_modules(void) {
    struct world w = world();
    start(&w);
    zkd_shm_revalidate();
    scope_both(&w, "modA=+10999\nmodB=+10999\n");
    publish();
    CHECK(zkd_no_module_for(10123));
    char *dz = xasprintf("%s/modA/zygisk/dormant", w.modules), *ms = join(w.cfgdir, "modules.status");
    put(dz, "");
    zkd_report_launch_time(100 | 1u << 31);
    wait_file_has(ms, "\ndormant.modA=1\n", 3000);
    CHECK(unlink(dz) == 0);
    zkd_report_launch_time(100 | 1u << 31);
    struct fcheck gone = {ms, "dormant."};
    CHECK(wait_for(3000, file_lacks, &gone), "dormant line stayed:\n%s", get(ms));
    free(dz), free(ms);
    stop(&w);
}

struct acceptor {
    int fd;
    _Atomic int n;
};
static void *accept_and_close(void *p) {
    struct acceptor *a = p;
    for (int c; (c = accept(a->fd, NULL, NULL)) >= 0; close(c)) atomic_fetch_add(&a->n, 1);
    return NULL;
}

// A failed descriptor fetch (daemon still starting) is retried at the next fork, not taken as
// done for that socket: the flag cache and the skip map would stay off until Zygote restarts.
static void shm_fetch_failure_retried(void) {
    struct world w = world();
    struct acceptor a = {socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), 0};
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/cp64.sock", w.work);
    CHECK(bind(a.fd, (struct sockaddr *) &addr, sizeof(addr)) == 0 && listen(a.fd, 8) == 0);
    pthread_t t;
    CHECK(pthread_create(&t, NULL, accept_and_close, &a) == 0);
    zkd_shm_revalidate();
    zkd_shm_revalidate();
    shutdown(a.fd, SHUT_RDWR);
    pthread_join(t, NULL);
    close(a.fd);
    CHECK(atomic_load(&a.n) == 2, "fetches for one socket: %d", atomic_load(&a.n));
    unlink(addr.sun_path);
    stop(&w);
}

// Children of the daemon whose argv[0] starts with `prefix` (other cases run in parallel).
static unsigned status_key(const char *path, const char *key) {
    char *t = get(path), *at = t ? strstr(t, key) : NULL;
    unsigned v = at ? (unsigned) strtoul(at + strlen(key), NULL, 10) : 0;
    CHECK(at, "%s missing in %s", key, t ? t : "(none)");
    free(t);
    return v;
}

// Contract C-C: launch.status is written for the first 4 samples, then once per 16, and counts
// the daemon's requests and status writes.
static void launch_status_write_cadence(void) {
    struct world w = world();
    start(&w);
    char *ls = join(w.cfgdir, "launch.status"), *ws = join(w.cfgdir, "watcher.status");
    wait_file_has(ws, "last_result=initial", 3000); // the watcher's first write is not counted below
    for (int i = 0; i < 4; i++) zkd_report_launch_time(100);
    wait_file_has(ls, "samples=4\n", 3000);
    unsigned w4 = status_key(ls, "\nstatus_writes=");
    for (int i = 0; i < 60; i++) zkd_report_launch_time(100); // 64
    wait_file_has(ls, "samples=64\n", 3000);
    // Written at 8, 12, ..., 64 (not at 5-7 and so on); the count in the file is taken before its own write.
    CHECK(status_key(ls, "\nstatus_writes=") == w4 + 15, "writes %u after %u at sample 4", status_key(ls, "\nstatus_writes="), w4);
    CHECK(status_key(ls, "\nipc_total=") >= 64);
    free(ls), free(ws);
    stop(&w);
}

static int count_procs(pid_t parent, const char *prefix) {
    DIR *d = opendir("/proc");
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char p[64];
        snprintf(p, sizeof(p), "/proc/%s/stat", e->d_name);
        char *st = read_file(p, NULL, 0, NULL);
        const char *rp = st ? strrchr(st, ')') : NULL;
        int ppid = -1;
        if (rp) sscanf(rp + 2, "%*c %d", &ppid);
        free(st);
        if (ppid != parent) continue;
        snprintf(p, sizeof(p), "/proc/%s/cmdline", e->d_name);
        char *c = read_file(p, NULL, 0, NULL);
        if (c && strncmp(c, prefix, strlen(prefix)) == 0) n++;
        free(c);
    }
    closedir(d);
    return n;
}

static char *exchange(int fd, const char *msg) {
    if (msg) CHECK(write(fd, msg, strlen(msg)) == (ssize_t) strlen(msg));
    char buf[128];
    size_t n = 0;
    ssize_t r;
    while ((r = read(fd, buf + n, sizeof(buf) - 1 - n)) > 0) n += (size_t) r;
    buf[n] = '\0';
    return xstrdup(buf);
}

static void companion_roundtrip(void) {
    struct world w = world();
    start(&w);
    int fd = zkd_connect_companion(0);
    CHECK(fd >= 0, "no companion socket");
    char *a = exchange(fd, "ping");
    close(fd);
    CHECK(strncmp(a, "pong:modA:", 10) == 0, "%s", a);
    fd = zkd_connect_companion(0);
    CHECK(fd >= 0);
    char *b = exchange(fd, "ping");
    close(fd);
    CHECK(strcmp(a, b) == 0, "a second companion was started: %s vs %s", a, b);
    CHECK(count_procs(w.daemon, "kzc-modA") == 1, "companion arg0");
    CHECK(has_log(&w, "I kzc-modA: Companion process started with fd="));
    CHECK(zkd_connect_companion(7) < 0, "index out of range");
    CHECK(has_log(&w, "W kzd64: Module index 7 is out of range (2)"));
    free(a), free(b);
    stop(&w);
}

// Only the client's own socket may pass an exec from the companion.
static void companion_keeps_its_socket_from_helpers(void) {
    struct world w = world();
    start(&w);
    int fd = zkd_connect_companion(0);
    CHECK(fd >= 0, "no companion socket");
    char *a = exchange(fd, "exec");
    close(fd);
    CHECK(strcmp(a, "0") == 0, "%s descriptors would reach a helper", a);
    free(a);
    stop(&w);
}

static bool no_companion(void *p) { return count_procs(*(pid_t *) p, "kzc-modA") == 0; }
static bool one_companion(void *p) { return count_procs(*(pid_t *) p, "kzc-modA") == 1; }

// A companion that never answers is ended when the daemon gives up on it.
static void hung_companion_is_killed(void) {
    struct world w = world();
    setenv("ZD_TEST_HANG", "1", 1);
    start(&w);
    unsetenv("ZD_TEST_HANG");
    int fd = raw_connect(&w);
    CHECK(zkd_write_u8(fd, ZKD_REQUEST_COMPANION_SOCKET) && zkd_write_usize(fd, 0));
    CHECK(wait_for(3000, one_companion, &w.daemon), "the companion did not start");
    CHECK(wait_for(9000, no_companion, &w.daemon), "the hung companion was left running");
    CHECK(zkd_read_u8(fd) == 0);
    close(fd);
    stop(&w);
}

// Slower than an ordinary answer (3 s), within the daemon's own limit (5 s): the module gets it.
static void slow_companion_still_arrives(void) {
    struct world w = world();
    setenv("ZD_TEST_SLOW", "1", 1);
    start(&w);
    unsetenv("ZD_TEST_SLOW");
    int fd = zkd_connect_companion(0);
    CHECK(fd >= 0, "gave up on a companion that was starting");
    close(fd);
    stop(&w);
}

static void zn_companion_and_broker(void) {
    struct world w = world();
    start(&w);
    char *lib = xasprintf("%s/znmod/lib/libzn.so", w.modules);
    int fd = zkd_connect_zn_companion(lib, strlen(lib));
    CHECK(fd >= 0, "no ZN companion socket");
    char *a = exchange(fd, NULL);
    close(fd);
    CHECK(strcmp(a, "zn:zn") == 0, "%s", a);
    CHECK(count_procs(w.daemon, "kzc-zn") == 1);
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv) == 0);
    CHECK(zkd_register_zn_companion_broker(lib, strlen(lib), sv[0]));
    close(sv[0]);
    fd = zkd_connect_zn_companion_via_broker(sv[1]);
    CHECK(fd >= 0, "broker did not hand over");
    char *b = exchange(fd, NULL);
    close(fd);
    CHECK(strcmp(b, "zn:zn") == 0, "%s", b);
    CHECK(count_procs(w.daemon, "kzc-zn") == 1, "the companion is reused");
    // Not declared with `companion`, or not a module library at all: refused.
    CHECK(zkd_connect_zn_companion(w.lib, strlen(w.lib)) < 0);
    int sv2[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv2) == 0);
    CHECK(!zkd_register_zn_companion_broker(lib, strlen(lib), sv2[0]), "a stream broker was accepted");
    CHECK(has_log(&w, "I kzd64: Registered ZN companion broker for `"));
    free(a), free(b), free(lib);
    stop(&w);
}

static void refresh_and_zygote_restart(void) {
    struct world w = world();
    start(&w);
    const char *names[] = {"modA"};
    const uint8_t codes[] = {1};
    CHECK(zkd_report_module_loads("app", names, codes, NULL, 1));
    add_module(&w, "modC", w.lib);
    CHECK(zkd_refresh_modules());
    struct zkd_module *m;
    size_t n = zkd_read_modules(10123, &m);
    CHECK(n == 3, "%zu", n); // modA, modB (disabled, no fd), modC
    bool c = false;
    for (size_t i = 0; i < n; i++) c |= strcmp(m[i].name, "modC") == 0;
    CHECK(c);
    zkd_free_modules(m, n, true);
    CHECK(zkd_get_process_flags(10060) & F_WANT_REPORT, "a refresh asks for a report again");
    CHECK(has_log(&w, "I kzd64: Module snapshot refreshed: 3 module(s) ["));
    char buf[8192];
    ssize_t r;
    bool second = false;
    while ((r = recv_dgram(w.monitor, buf, sizeof(buf), 500)) > 0)
        if (strstr(buf + 8, "modules_count=3")) second = true;
    CHECK(second, "the refreshed list was not reported");
    // The call returns only with the new set in place: nothing below waits.
    add_module(&w, "modD", w.lib);
    zkd_zygote_restart();
    n = zkd_read_modules(10123, &m);
    CHECK(n == 4, "Zygote would run on the old module set: %zu", n);
    zkd_free_modules(m, n, true);
    char *state = join(w.work, "zn_modules_state");
    char *t = get(state);
    CHECK(strcmp(t, "\n") == 0, "%s", t);
    free(t), free(state);
    CHECK(has_log(&w, "I kzd64: Zygote restarted: resetting companions, namespaces and modules"));
    stop(&w);
}

static void crash_guard_suspends_module(void) {
    struct world w = world();
    start(&w);
    size_t n;
    char *data = read_file(w.lib, &n, 0, NULL);
    char bid[129];
    CHECK(zd_cg_elf_build_id((const uint8_t *) data, n, bid));
    free(data);
    char *t = xasprintf("pid: 1234, tid: 1240, name: main  >>> zygote64 <<<\nuid: 0\nsignal 11 (SIGSEGV), code 1\n"
                        "backtrace:\n      #00 pc 0000000000001000  /memfd:app-code-cache (deleted) (BuildId: %s)\n", bid);
    char *tomb = join(w.tombs, "tombstone_03"), *tmp = join(w.tombs, ".tmp3");
    put(tmp, t);
    CHECK(rename(tmp, tomb) == 0);
    char *ms = join(w.cfgdir, "modules.status"), *cg = join(w.cfgdir, "crash_protection.status");
    wait_file_has(ms, "module=modA|suspended\n", 4000);
    wait_file_has(cg, "suspended=modA\n", 1000);
    wait_file_has(cg, "event=modA|zygote64|11|tombstone_03\n", 1000);
    struct zkd_module *m;
    n = zkd_read_modules(10123, &m);
    CHECK(n == 1 && strcmp(m[0].name, "modB") == 0, "a suspended module is still served");
    zkd_free_modules(m, n, true);
    CHECK(has_log(&w, "W kzd64: Crash guard: `modA` crashed Zygote or system_server; suspended until reboot"));
    free(t), free(tomb), free(tmp), free(ms), free(cg);
    stop(&w);
}

static void bad_requests_fail_closed(void) {
    struct world w = world();
    start(&w);
    char c;
    int fd = raw_connect(&w);
    zkd_write_u8(fd, 200);
    CHECK(read(fd, &c, 1) == 0, "an invalid action got a reply");
    close(fd);
    fd = raw_connect(&w);
    zkd_write_u8(fd, ZKD_GET_MODULE_DIR);
    zkd_write_usize(fd, 99);
    CHECK(read(fd, &c, 1) == 0, "an out-of-range module dir got a reply");
    close(fd);
    fd = raw_connect(&w);
    zkd_write_u8(fd, ZKD_REQUEST_ZN_COMPANION_SOCKET);
    zkd_write_usize(fd, 70000);
    CHECK(read(fd, &c, 1) == 0, "an oversized string got a reply");
    close(fd);
    fd = raw_connect(&w);
    zkd_write_u8(fd, ZKD_REPORT_MODULE_LOADS);
    zkd_write_string(fd, "app", 3);
    zkd_write_usize(fd, 5000);
    CHECK(read(fd, &c, 1) == 0, "an implausible count got a reply");
    close(fd);
    fd = raw_connect(&w); // invalid UTF-8 fails the request
    zkd_write_u8(fd, ZKD_REQUEST_ZN_COMPANION_SOCKET);
    zkd_write_string(fd, "\xff\xfe", 2);
    CHECK(read(fd, &c, 1) == 0, "a non-UTF-8 string got a reply");
    close(fd);
    fd = raw_connect(&w); // a NUL inside a path is no path
    zkd_write_u8(fd, ZKD_REQUEST_ZN_COMPANION_SOCKET);
    char *lib = xasprintf("%s/znmod/lib/libzn.so", w.modules);
    struct sb s = {0};
    sb_add(&s, lib, strlen(lib));
    sb_add(&s, "\0x", 2);
    zkd_write_string(fd, s.p, s.len);
    CHECK(read(fd, &c, 1) == 1 && c == 0, "an interior NUL was accepted");
    close(fd);
    sb_free(&s);
    free(lib);
    fd = raw_connect(&w); // a stalled client is dropped after the 3 s I/O timeout
    zkd_write_u8(fd, ZKD_GET_PROCESS_FLAGS);
    struct timeval tv = {10, 0}; // the client's own 3 s timeout would race the daemon's
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint64_t t0 = mono_ns();
    CHECK(read(fd, &c, 1) == 0);
    CHECK(mono_ns() - t0 > 2500000000ull && mono_ns() - t0 < 6000000000ull, "timeout %llu ms",
          (unsigned long long) ((mono_ns() - t0) / 1000000));
    close(fd);
    struct zkd_module *m;
    size_t n = zkd_read_modules(10123, &m);
    CHECK(n == 2, "the daemon did not survive");
    zkd_free_modules(m, n, true);
    CHECK(has_log(&w, "W kzd64: Error handling connection: Invalid daemon action code: 200"));
    stop(&w);
}

static int run_wait(struct world *w, const char *a1, const char *a2, char *out, size_t on) {
    int p[2];
    CHECK(pipe2(p, O_CLOEXEC) == 0);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        dup2(p[1], 2);
        setenv("ZD_ROOT", w->root, 1);
        setenv("ZD_LOG", w->log, 1);
        execl(getenv("ZD_DAEMON"), "kzd64", a1, a2, (char *) NULL);
        _exit(127);
    }
    close(p[1]);
    size_t n = 0;
    ssize_t r;
    while (n + 1 < on && (r = read(p[0], out + n, on - 1 - n)) > 0) n += (size_t) r;
    out[n] = '\0';
    close(p[0]);
    int st;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

static void command_line_and_single_instance(void) {
    struct world w = world();
    char out[512];
    CHECK(run_wait(&w, "version", NULL, out, sizeof(out)) == 0);
    CHECK(strncmp(out, "KriZygisk daemon ", 17) == 0 && out[strlen(out) - 1] == '\n', "%s", out);
    CHECK(run_wait(&w, "bogus", NULL, out, sizeof(out)) == 1);
    CHECK(strcmp(out, "error: unknown argument 'bogus'\n") == 0, "%s", out);
    CHECK(run_wait(&w, "--workdir", NULL, out, sizeof(out)) == 1);
    CHECK(run_wait(&w, "companion", "x", out, sizeof(out)) == 0);
    CHECK(has_log(&w, "E kzd64: Companion: Invalid file descriptor provided."));
    start(&w);
    // The start-up lock is gone once the daemon serves: a held flock would list its PID in the
    // world-readable /proc/locks. The live listener turns the second instance away instead.
    char *locks = get("/proc/locks");
    char needle[32];
    snprintf(needle, sizeof(needle), " %d ", (int) w.daemon);
    CHECK(locks == NULL || strstr(locks, needle) == NULL, "daemon still holds a lock: %s", locks);
    free(locks);
    CHECK(run_wait(&w, "--workdir", w.work, out, sizeof(out)) == 0);
    CHECK(has_log(&w, "E kzd64: Zygiskd daemon failed: Failed to create the daemon socket"));
    CHECK(has_log(&w, "Address already in use"));
    struct zkd_module *m;
    size_t n = zkd_read_modules(10123, &m);
    CHECK(n == 2, "the first daemon was disturbed");
    zkd_free_modules(m, n, true);
    stop(&w);
}

static void module_dir_and_namespaces(void) {
    struct world w = world();
    start(&w);
    int d = zkd_get_module_dir(0);
    CHECK(d >= 0);
    struct stat st;
    CHECK(fstatat(d, "zygisk/x86_64.so", &st, 0) == 0, "not the module directory");
    close(d);
    CHECK(zkd_update_mount_namespace(ZKD_NS_CLEAN) < 0, "nothing cached yet");
    // Caching needs CAP_SYS_ADMIN (setns/unshare); either way it must answer, not hang, and
    // the answer says whether the snapshots are there.
    bool cached = zkd_cache_mount_namespace(getpid());
    int ns = zkd_update_mount_namespace(ZKD_NS_ROOT);
    CHECK(cached == (ns >= 0), "answered %d, Root ns %d", cached, ns);
    if (ns >= 0) {
        char p[64], l[64];
        snprintf(p, sizeof(p), "/proc/self/fd/%d", ns);
        ssize_t r = readlink(p, l, sizeof(l) - 1);
        l[r > 0 ? r : 0] = '\0';
        CHECK(strncmp(l, "mnt:[", 5) == 0, "%s", l);
        close(ns);
        fprintf(stderr, "mount namespaces cached (CAP_SYS_ADMIN present)\n");
    } else {
        fprintf(stderr, "mount namespaces not cached here (no CAP_SYS_ADMIN)\n");
    }
    stop(&w);
}

// AdAway lost its systemless hosts after KriZygisk replaced Zygisk Next (Bugs topic, 04.12):
// granted-root apps are switched to the cached Root namespace, and the daemon used to cache it
// by joining the requester's namespace. That namespace may still be Zygote's own, which Zygote
// strips of module mounts at its first app fork, so Root lost them too. The Root snapshot is
// now a copy: a mount the requester drops after caching stays visible in it.
static int root_ns_child(void) {
    if (unshare(CLONE_NEWNS) != 0 || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0) return 10;
    char dir[] = "/tmp/kz-rootns-XXXXXX";
    if (mkdtemp(dir) == NULL || mount("tmpfs", dir, "tmpfs", 0, "size=64k") != 0) return 11;
    char *f = xasprintf("%s/hosts", dir);
    put(f, "module hosts\n");
    // The answer comes once both snapshots exist (NyaZygisk 0840a99): no retry needed.
    if (!zkd_cache_mount_namespace(getpid())) return 17;
    int ns = zkd_update_mount_namespace(ZKD_NS_ROOT);
    if (ns < 0) return 12;
    struct stat a, b;
    if (fstat(ns, &a) != 0 || stat("/proc/self/ns/mnt", &b) != 0) return 13;
    if (a.st_ino == b.st_ino) return 14; // joined, not copied
    if (umount2(dir, MNT_DETACH) != 0) return 15; // Zygote strips the module mount
    pid_t c = fork();
    if (c == 0) _exit(setns(ns, CLONE_NEWNS) == 0 && access(f, R_OK) == 0 ? 0 : 1);
    int st = 0;
    waitpid(c, &st, 0);
    rmdir(dir);
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 16;
}

static void root_namespace_is_a_snapshot(void) {
    if (geteuid() != 0) {
        fprintf(stderr, "root namespace snapshot: skipped (needs root for unshare/mount)\n");
        return;
    }
    struct world w = world();
    start(&w);
    pid_t c = fork();
    if (c == 0) _exit(root_ns_child());
    int st = 0;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child status %d (14: Root ns joined, 16: module mount lost)",
          WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    stop(&w);
}

// The Clean snapshot detaches module mounts in its own copy. A copy of a shared mount is a
// peer of the original, so without MS_SLAVE in the helper that unmount reached the requester's
// namespace too (NyaZygisk 0840a99): here the requester's "magisk" mount must survive.
static int clean_ns_child(void) {
    if (unshare(CLONE_NEWNS) != 0 || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0) return 10;
    // Unmounts propagate through the parent: the module mount sits on a shared parent.
    char dir[] = "/tmp/kz-cleanns-XXXXXX";
    if (mkdtemp(dir) == NULL || mount("tmpfs", dir, "tmpfs", 0, "size=64k") != 0) return 11;
    char *sub = xasprintf("%s/m", dir), *f = xasprintf("%s/m/su", dir);
    if (mount(NULL, dir, NULL, MS_SHARED, NULL) != 0 || mkdir(sub, 0755) != 0 ||
        mount("magisk", sub, "tmpfs", 0, "size=64k") != 0)
        return 12;
    put(f, "module file\n");
    if (!zkd_cache_mount_namespace(getpid())) return 13;
    int ns = zkd_update_mount_namespace(ZKD_NS_CLEAN);
    if (ns < 0) return 14;
    pid_t c = fork();
    if (c == 0) _exit(setns(ns, CLONE_NEWNS) == 0 && access(f, F_OK) != 0 ? 0 : 1);
    int st = 0;
    waitpid(c, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return 15; // still mounted in the Clean copy
    int r = access(f, R_OK) == 0 ? 0 : 16;                 // gone from the requester as well
    umount2(sub, MNT_DETACH);
    umount2(dir, MNT_DETACH);
    rmdir(dir);
    return r;
}

static void clean_namespace_unmount_stays_inside(void) {
    if (geteuid() != 0) {
        fprintf(stderr, "clean namespace propagation: skipped (needs root for unshare/mount)\n");
        return;
    }
    struct world w = world();
    start(&w);
    pid_t c = fork();
    if (c == 0) _exit(clean_ns_child());
    int st = 0;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child status %d (15: not detached in Clean, 16: detached in the requester)",
          WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    stop(&w);
}

// NyaZygisk 8a8e7bc: a module mount that "init" (here the test child, ZD_INIT_PID) gains after
// Clean was cached is detached from Clean when Clean is next handed out, and only there.
static int late_mount_child(int ready, int go) {
    if (unshare(CLONE_NEWNS) != 0 || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0) return 10;
    char dir[] = "/tmp/kz-latens-XXXXXX";
    if (mkdtemp(dir) == NULL || mount("tmpfs", dir, "tmpfs", 0, "size=64k") != 0) return 11;
    char *late = xasprintf("%s/late", dir), *f = xasprintf("%s/late/x", dir);
    if (mount(NULL, dir, NULL, MS_SHARED, NULL) != 0 || mkdir(late, 0755) != 0) return 12;
    char c = 0;
    if (write(ready, &c, 1) != 1 || read(go, &c, 1) != 1) return 13;
    if (!zkd_cache_mount_namespace(getpid())) return 14;
    int ns = zkd_update_mount_namespace(ZKD_NS_CLEAN);
    if (ns < 0) return 15;
    close(ns);
    if (mount("KSU", late, "tmpfs", 0, "size=64k") != 0) return 16;
    put(f, "late module file\n");
    ns = zkd_update_mount_namespace(ZKD_NS_CLEAN);
    if (ns < 0) return 17;
    pid_t k = fork();
    if (k == 0) _exit(setns(ns, CLONE_NEWNS) == 0 && access(f, F_OK) != 0 ? 0 : 1);
    int st = 0;
    waitpid(k, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return 18; // the late mount is still in Clean
    int r = access(f, R_OK) == 0 ? 0 : 19;                 // gone from "init" as well
    umount2(late, MNT_DETACH);
    umount2(dir, MNT_DETACH);
    rmdir(dir);
    return r;
}

static void clean_namespace_drops_late_mounts(void) {
    if (geteuid() != 0) {
        fprintf(stderr, "clean namespace refresh: skipped (needs root for unshare/mount)\n");
        return;
    }
    int ready[2], go[2];
    CHECK(pipe(ready) == 0 && pipe(go) == 0);
    struct world w = world(); // the client's work dir, inherited by the child
    pid_t c = fork();
    if (c == 0) _exit(late_mount_child(ready[1], go[0]));
    char b;
    CHECK(read(ready[0], &b, 1) == 1, "child set up");
    char pid[16];
    snprintf(pid, sizeof(pid), "%d", c);
    setenv("ZD_INIT_PID", pid, 1);
    start(&w);
    unsetenv("ZD_INIT_PID");
    CHECK(write(go[1], &b, 1) == 1);
    int st = 0;
    waitpid(c, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0,
          "child status %d (18: late mount still in Clean, 19: detached in init)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    stop(&w);
    close(ready[0]), close(ready[1]), close(go[0]), close(go[1]);
}

const struct test_case tests_e2e[] = {
        {"e2e::startup_reports_and_status_files", startup_reports_and_status_files},
        {"e2e::read_modules_memfd_sealed", read_modules_memfd_sealed},
        {"e2e::read_modules_no_memfd_fallback", read_modules_no_memfd_fallback},
        {"e2e::process_flags_and_shared_cache", process_flags_and_shared_cache},
        {"e2e::magisk_db_change_clears_cached_flags", magisk_db_change_clears_cached_flags},
        {"e2e::root_policy_change_clears_cached_flags", root_policy_change_clears_cached_flags},
        {"e2e::apd_left_behind_is_not_a_second_root", apd_left_behind_is_not_a_second_root},
        {"e2e::apd_fixed_path_is_asked_under_apatch", apd_fixed_path_is_asked_under_apatch},
        {"e2e::several_root_solutions_are_named", several_root_solutions_are_named},
        {"e2e::unread_magisk_db_is_not_cached", unread_magisk_db_is_not_cached},
        {"e2e::report_module_loads_writes_status", report_module_loads_writes_status},
        {"e2e::report_module_loads_keeps_system_server", report_module_loads_keeps_system_server},
        {"e2e::report_module_loads_names_the_reject_cause", report_module_loads_names_the_reject_cause},
        {"e2e::report_module_loads_notes_once", report_module_loads_notes_once},
        {"e2e::module_scope_and_hot_enable", module_scope_and_hot_enable},
        {"e2e::module_cost_and_events", module_cost_and_events},
        {"e2e::untrusted_peer_is_refused", untrusted_peer_is_refused},
        {"e2e::zn_plan_and_report", zn_plan_and_report},
        {"e2e::zygisk_only_empties_zn_plan", zygisk_only_empties_zn_plan},
        {"e2e::zn_file_plan_needs_zn_services", zn_file_plan_needs_zn_services},
        {"e2e::launch_time_status", launch_time_status},
        {"e2e::launch_status_write_cadence", launch_status_write_cadence},
        {"e2e::skip_happens_without_ipc", skip_happens_without_ipc},
        {"e2e::scope_edit_reaches_the_next_launch", scope_edit_reaches_the_next_launch},
        {"e2e::unscoped_module_no_skip", unscoped_module_no_skip},
        {"e2e::refresh_invalidates_the_map", refresh_invalidates_the_map},
        {"e2e::denylisted_app_unchanged", denylisted_app_unchanged},
        {"e2e::daemon_restart_remaps", daemon_restart_remaps},
        {"e2e::fresh_scope_publishes_later", fresh_scope_publishes_later},
        {"e2e::dormant_seen_without_read_modules", dormant_seen_without_read_modules},
        {"e2e::shm_fetch_failure_retried", shm_fetch_failure_retried},
        {"e2e::companion_roundtrip", companion_roundtrip},
        {"e2e::companion_keeps_its_socket_from_helpers", companion_keeps_its_socket_from_helpers},
        {"e2e::hung_companion_is_killed", hung_companion_is_killed},
        {"e2e::slow_companion_still_arrives", slow_companion_still_arrives},
        {"e2e::zn_companion_and_broker", zn_companion_and_broker},
        {"e2e::refresh_and_zygote_restart", refresh_and_zygote_restart},
        {"e2e::crash_guard_suspends_module", crash_guard_suspends_module},
        {"e2e::bad_requests_fail_closed", bad_requests_fail_closed},
        {"e2e::command_line_and_single_instance", command_line_and_single_instance},
        {"e2e::module_dir_and_namespaces", module_dir_and_namespaces},
        {"e2e::root_namespace_is_a_snapshot", root_namespace_is_a_snapshot},
        {"e2e::clean_namespace_unmount_stays_inside", clean_namespace_unmount_stays_inside},
        {"e2e::clean_namespace_drops_late_mounts", clean_namespace_drops_late_mounts},
        {NULL, NULL},
};
