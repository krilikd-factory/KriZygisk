// kernel_hiding.rs: who owns per-app module unmounting, the kernel (KRILIKD + SUSFS) or
// KriZygisk. `kernel_hiding` in config.prop: auto (default) hands the work to the kernel only on
// KernelSU when a SUSFS userspace tool reports a version, and the injector then detaches the
// OEM-rooted binds the kernel's fixed path list misses; on forces it on KernelSU; off keeps
// KriZygisk's own unmounting. An unset or unrecognized value means auto. Other root stacks always
// keep KriZygisk's own unmounting.
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "zd.h"

#define PROBE_TIMEOUT_MS 2000

uint8_t zd_kh_parse_mode(const char *cfg, size_t n) {
    const char *cur = cfg, *end = cfg + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim_end_crst(&l, &len);
        if (eq_lit(l, len, "kernel_hiding=auto")) return KH_AUTO;
        if (eq_lit(l, len, "kernel_hiding=on") || eq_lit(l, len, "kernel_hiding=1")) return KH_ON;
        if (eq_lit(l, len, "kernel_hiding=off") || eq_lit(l, len, "kernel_hiding=0")) return KH_OFF;
    }
    return KH_AUTO;  // unset or unrecognized: let the kernel own unmounting where it can
}

static bool digits(const char *s, size_t n) {
    if (n == 0 || n > 4) return false;
    for (size_t i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

static bool is_sep(char c) { return c == '.' || c == '-' || c == '_'; }

bool zd_kh_parse_susfs_version(const char *out, size_t n, char version[33]) {
    const char *cur = out, *end = out + n, *l = NULL;
    size_t len = 0;
    bool found = false;
    while (next_line(&cur, end, &l, &len)) {
        trim(&l, &len);
        if (len) {
            found = true;
            break;
        }
    }
    if (!found) return false;
    const char *body = l;
    size_t bl = len;
    if (body[0] == 'v' || body[0] == 'V') body++, bl--;
    size_t i = 0;
    while (i < bl && !is_sep(body[i])) i++;
    const char *major = body;
    size_t majl = i;
    if (i >= bl) return false; // no second part
    const char *minor = body + i + 1;
    size_t k = 0;
    while (i + 1 + k < bl && !is_sep(minor[k])) k++;
    if (!digits(major, majl) || !digits(minor, k) || len > 32) return false;
    for (size_t j = 0; j < len; j++) {
        char c = l[j];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_sep(c)))
            return false;
    }
    memcpy(version, l, len);
    version[len] = '\0';
    return true;
}

bool zd_kh_decide(uint8_t mode, bool is_ksu, uint8_t susfs) {
    if (!is_ksu) return false;
    if (mode == KH_OFF) return false;
    if (mode == KH_ON) return true;
    return susfs == SUSFS_DETECTED;
}

// `<bin> show version` with a deadline; the output is read only after the child exited.
static char *run_with_timeout(const char *bin, size_t *len) {
    char *argv[] = {(char *) bin, "show", "version", NULL};
    struct zd_spawn sp = {bin, argv, -1, STDIO_NULL, STDIO_PIPE, STDIO_NULL};
    int fd;
    pid_t pid = zd_spawn(&sp, &fd);
    if (pid < 0) return NULL;
    uint64_t start = mono_ns();
    // The tool answers in about a millisecond, and the first look comes before it has even
    // exec'd: wait 1, 2, 4, 8, 16 ms and only then in 20 ms steps. The deadline is unchanged.
    int step_ms = 1;
    for (;;) {
        pid_t r = waitpid(pid, NULL, WNOHANG);
        if (r == pid) break;
        if (r == 0 && mono_ns() - start < (uint64_t) PROBE_TIMEOUT_MS * 1000000) {
            sleep_ms(step_ms);
            step_ms = step_ms < 16 ? step_ms * 2 : 20;
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        kill(pid, SIGKILL);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
        }
        close(fd);
        return NULL;
    }
    char buf[4096];
    size_t n = 0;
    while (n < sizeof(buf)) {
        ssize_t r = read(fd, buf + n, sizeof(buf) - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (size_t) r;
    }
    close(fd);
    if (!utf8_valid(buf, n)) return NULL;
    *len = n;
    return xstrndup(buf, n);
}

void zd_kh_probe_susfs(const char *const *bins, size_t n, struct zd_kh *d) {
    bool any = false;
    for (size_t i = 0; i < n; i++) {
        if (!path_is_file(bins[i])) continue;
        any = true;
        size_t len;
        char *out = run_with_timeout(bins[i], &len);
        if (out != NULL) {
            bool ok = zd_kh_parse_susfs_version(out, len, d->version);
            free(out);
            if (ok) {
                d->susfs = SUSFS_DETECTED;
                return;
            }
        }
    }
    d->version[0] = '\0';
    d->susfs = any ? SUSFS_NO_ANSWER : SUSFS_ABSENT;
}

static struct zd_kh g_decision;
static atomic_bool g_decided;
static pthread_mutex_t g_decide_lock = PTHREAD_MUTEX_INITIALIZER;

const struct zd_kh *zd_kh_init(const char *config_path, bool is_ksu) {
    pthread_mutex_lock(&g_decide_lock);
    if (!atomic_load(&g_decided)) {
        size_t n = 0;
        char *cfg = read_text(config_path, &n);
        struct zd_kh d;
        memset(&d, 0, sizeof(d));
        d.mode = zd_kh_parse_mode(cfg ? cfg : "", cfg ? n : 0);
        free(cfg);
        static const char *const bins[] = {"/data/adb/ksu/bin/ksu_susfs", "/data/adb/ksu/bin/susfs"};
        if (is_ksu && d.mode != KH_OFF) zd_kh_probe_susfs(bins, 2, &d);
        else d.susfs = SUSFS_NOT_PROBED;
        d.kernel_owns = zd_kh_decide(d.mode, is_ksu, d.susfs);
        g_decision = d;
        atomic_store(&g_decided, true);
    }
    pthread_mutex_unlock(&g_decide_lock);
    return &g_decision;
}

bool zd_kh_kernel_owns(void) { return atomic_load(&g_decided) && g_decision.kernel_owns; }

static const char *susfs_code(uint8_t s) {
    return zd_nth("detected\0absent\0no_answer\0not_probed", s < 4 ? s : 3);
}

char *zd_kh_status_text(const struct zd_kh *d) {
    return xasprintf("schema=1\nmode=%s\nsusfs=%s\nsusfs_version=%s\nunmount_owner=%s\n",
                     zd_nth("auto\0on\0off", d->mode), susfs_code(d->susfs),
                     d->susfs == SUSFS_DETECTED ? d->version : "",
                     d->kernel_owns ? "kernel" : "krizygisk");
}

void zd_kh_write_status(const char *dir, const struct zd_kh *d) {
    char *text = zd_kh_status_text(d);
    write_replace(dir, "kernel_hiding.status", text, strlen(text));
    free(text);
}

void zd_kh_susfs_debug(struct sb *b, const struct zd_kh *d) {
    sb_adds(b, zd_nth("Detected\0Absent\0NoAnswer\0NotProbed", d->susfs < 4 ? d->susfs : 3));
    if (d->susfs == SUSFS_DETECTED) {
        sb_addc(b, '(');
        sb_add_debug_str(b, d->version);
        sb_addc(b, ')');
    }
}
