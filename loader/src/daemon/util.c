// Strings, text with Rust str semantics, files, paths, threads and processes.
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "zd.h"

// ---------------------------------------------------------------------------------------------
// Allocation: the daemon has no recovery path for a failed small allocation (Rust aborts on
// it as well), so these abort instead of returning NULL.

static void *xrealloc(void *p, size_t n) {
    void *r = realloc(p, n ? n : 1);
    if (r == NULL) abort();
    return r;
}

char *xstrndup(const char *s, size_t n) {
    char *r = xrealloc(NULL, n + 1);
    memcpy(r, s, n);
    r[n] = '\0';
    return r;
}

char *xstrdup(const char *s) { return xstrndup(s, strlen(s)); }

char *xasprintf(const char *fmt, ...) {
    struct sb b = {0};
    va_list ap;
    va_start(ap, fmt);
    char tmp[256];
    va_list aq;
    va_copy(aq, ap);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, aq);
    va_end(aq);
    if (n < 0) n = 0;
    if ((size_t) n < sizeof(tmp)) {
        sb_add(&b, tmp, (size_t) n);
    } else {
        char *big = xrealloc(NULL, (size_t) n + 1);
        vsnprintf(big, (size_t) n + 1, fmt, ap);
        b.p = big;
        b.len = b.cap = (size_t) n;
    }
    va_end(ap);
    return sb_take(&b);
}

// ---------------------------------------------------------------------------------------------
// sb

static void sb_reserve(struct sb *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t cap = b->cap ? b->cap * 2 : 64;
    while (cap < b->len + extra + 1) cap *= 2;
    b->p = xrealloc(b->p, cap);
    b->cap = cap;
}

void sb_add(struct sb *b, const void *s, size_t n) {
    sb_reserve(b, n);
    if (n) memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

void sb_adds(struct sb *b, const char *s) { sb_add(b, s, strlen(s)); }

void sb_addc(struct sb *b, char c) { sb_add(b, &c, 1); }

void sb_addf(struct sb *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list aq;
    va_copy(aq, ap);
    int n = vsnprintf(NULL, 0, fmt, aq);
    va_end(aq);
    if (n > 0) {
        sb_reserve(b, (size_t) n);
        vsnprintf(b->p + b->len, (size_t) n + 1, fmt, ap);
        b->len += (size_t) n;
    }
    va_end(ap);
}

const char *sb_str(struct sb *b) { return b->p ? b->p : ""; }

char *sb_take(struct sb *b) {
    char *r = b->p ? b->p : xstrdup("");
    b->p = NULL;
    b->len = b->cap = 0;
    return r;
}

void sb_free(struct sb *b) {
    free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
}

// ---------------------------------------------------------------------------------------------
// strv

void strv_push_n(struct strv *s, const char *str, size_t n) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 8;
        s->v = xrealloc(s->v, s->cap * sizeof(char *));
    }
    s->v[s->n++] = xstrndup(str, n);
}

void strv_push(struct strv *s, const char *str) { strv_push_n(s, str, strlen(str)); }

void strv_remove0(struct strv *s) {
    if (s->n == 0) return;
    free(s->v[0]);
    memmove(s->v, s->v + 1, (s->n - 1) * sizeof(char *));
    s->n--;
}

size_t strv_find(const struct strv *s, const char *str) {
    size_t i = 0;
    while (i < s->n && strcmp(s->v[i], str) != 0) i++;
    return i;
}

void strv_free(struct strv *s) {
    for (size_t i = 0; i < s->n; i++) free(s->v[i]);
    free(s->v);
    s->v = NULL;
    s->n = s->cap = 0;
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *) a, *(char *const *) b);
}

void strv_sort(struct strv *s) {
    if (s->n > 1) qsort(s->v, s->n, sizeof(char *), cmp_str);
}

// ---------------------------------------------------------------------------------------------
// UTF-8 and whitespace

// Decodes one code point; returns its length, or 0 for an invalid sequence.
static size_t utf8_decode(const unsigned char *p, const unsigned char *end, uint32_t *cp) {
    unsigned c = p[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    size_t len;
    uint32_t v, min;
    if (c >= 0xc2 && c <= 0xdf) {
        len = 2, v = c & 0x1f, min = 0x80;
    } else if (c >= 0xe0 && c <= 0xef) {
        len = 3, v = c & 0x0f, min = 0x800;
    } else if (c >= 0xf0 && c <= 0xf4) {
        len = 4, v = c & 0x07, min = 0x10000;
    } else {
        return 0;
    }
    if ((size_t) (end - p) < len) return 0;
    for (size_t i = 1; i < len; i++) {
        if ((p[i] & 0xc0) != 0x80) return 0;
        v = (v << 6) | (p[i] & 0x3f);
    }
    if (v < min || v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff)) return 0;
    *cp = v;
    return len;
}

bool utf8_valid(const char *s, size_t n) {
    const unsigned char *p = (const unsigned char *) s, *end = p + n;
    while (p < end) {
        if (*p < 0x80) {
            p++;
            continue;
        }
        uint32_t cp;
        size_t l = utf8_decode(p, end, &cp);
        if (l == 0) return false;
        p += l;
    }
    return true;
}

static bool is_ws_cp(uint32_t c) {
    return (c >= 0x09 && c <= 0x0d) || c == 0x20 || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f ||
           c == 0x205f || c == 0x3000;
}

size_t ws_at(const char *p, const char *end) {
    if (p >= end) return 0;
    uint32_t cp;
    size_t l = utf8_decode((const unsigned char *) p, (const unsigned char *) end, &cp);
    return l && is_ws_cp(cp) ? l : 0;
}

// Length of the whitespace character that ends right before `p`.
static size_t ws_before(const char *start, const char *p) {
    for (size_t l = 1; l <= 3 && (size_t) (p - start) >= l; l++) {
        if (ws_at(p - l, p) == l) return l;
    }
    return 0;
}

void trim_start(const char **s, size_t *n) {
    const char *end = *s + *n;
    size_t l;
    while ((l = ws_at(*s, end)) != 0) {
        *s += l;
        *n -= l;
    }
}

void trim_end(const char **s, size_t *n) {
    size_t l;
    while ((l = ws_before(*s, *s + *n)) != 0) *n -= l;
}

void trim(const char **s, size_t *n) {
    trim_start(s, n);
    trim_end(s, n);
}

void trim_end_crst(const char **s, size_t *n) {
    while (*n && ((*s)[*n - 1] == '\r' || (*s)[*n - 1] == ' ' || (*s)[*n - 1] == '\t')) (*n)--;
}

bool next_line(const char **cur, const char *end, const char **line, size_t *len) {
    if (*cur >= end) return false;
    const char *nl = memchr(*cur, '\n', (size_t) (end - *cur));
    *line = *cur;
    if (nl == NULL) {
        *len = (size_t) (end - *cur);
        *cur = end;
        return true;
    }
    *len = (size_t) (nl - *cur);
    if (*len && (*line)[*len - 1] == '\r') (*len)--;
    *cur = nl + 1;
    return true;
}

bool next_token(const char **cur, const char *end, const char **tok, size_t *len) {
    size_t l;
    while ((l = ws_at(*cur, end)) != 0) *cur += l;
    if (*cur >= end) return false;
    *tok = *cur;
    while (*cur < end && ws_at(*cur, end) == 0) (*cur)++;
    *len = (size_t) (*cur - *tok);
    return true;
}

bool eq_lit(const char *s, size_t n, const char *lit) {
    size_t l = strlen(lit);
    return n == l && memcmp(s, lit, l) == 0;
}

bool starts_lit(const char *s, size_t n, const char *lit) {
    size_t l = strlen(lit);
    return n >= l && memcmp(s, lit, l) == 0;
}

bool parse_int(const char *s, size_t n, int64_t min, uint64_t max, int64_t *out) {
    bool neg = false;
    if (n && (s[0] == '+' || (s[0] == '-' && min < 0))) {
        neg = s[0] == '-';
        s++, n--;
    }
    if (n == 0) return false;
    uint64_t v = 0;
    uint64_t lim = neg ? (uint64_t) (-(min + 1)) + 1 : max;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        unsigned d = (unsigned) (s[i] - '0');
        if (d > lim || v > (lim - d) / 10) return false;
        v = v * 10 + d;
    }
    *out = neg ? (int64_t) (0 - v) : (int64_t) v;
    return true;
}

void sb_add_debug_str(struct sb *b, const char *s) {
    sb_addc(b, '"');
    const unsigned char *p = (const unsigned char *) s, *end = p + strlen(s);
    while (p < end) {
        uint32_t cp;
        size_t l = utf8_decode(p, end, &cp);
        if (l == 0) l = 1, cp = 0xfffd;
        switch (cp) {
            case '"': sb_adds(b, "\\\""); break;
            case '\\': sb_adds(b, "\\\\"); break;
            case '\n': sb_adds(b, "\\n"); break;
            case '\r': sb_adds(b, "\\r"); break;
            case '\t': sb_adds(b, "\\t"); break;
            case 0: sb_adds(b, "\\0"); break;
            default:
                if (cp < 0x20 || cp == 0x7f) sb_addf(b, "\\u{%x}", cp);
                else sb_add(b, p, l);
        }
        p += l;
    }
    sb_addc(b, '"');
}

void sb_add_debug_list(struct sb *b, char *const *v, size_t n) {
    sb_addc(b, '[');
    for (size_t i = 0; i < n; i++) {
        if (i) sb_adds(b, ", ");
        sb_add_debug_str(b, v[i]);
    }
    sb_addc(b, ']');
}

// ---------------------------------------------------------------------------------------------
// Files

char *read_file(const char *path, size_t *len, size_t limit, bool *too_large) {
    if (too_large) *too_large = false;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    size_t cap = 4096, n = 0;
    char *buf = xrealloc(NULL, cap + 1);
    for (;;) {
        if (limit && n > limit) break;
        if (n == cap) {
            cap *= 2;
            buf = xrealloc(buf, cap + 1);
        }
        size_t want = cap - n;
        if (limit && want > limit + 1 - n) want = limit + 1 - n;
        ssize_t r = read(fd, buf + n, want);
        if (r < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            close(fd);
            free(buf);
            errno = e;
            return NULL;
        }
        if (r == 0) break;
        n += (size_t) r;
    }
    close(fd);
    if (limit && n > limit) {
        if (too_large) *too_large = true;
        n = limit + 1;
    }
    buf[n] = '\0';
    if (len) *len = n;
    return buf;
}

char *read_text(const char *path, size_t *len) {
    size_t n = 0;
    char *t = read_file(path, &n, 0, NULL);
    if (t && !utf8_valid(t, n)) {
        free(t);
        errno = EILSEQ;
        return NULL;
    }
    if (len) *len = t ? n : 0;
    return t;
}

bool write_file(const char *path, const char *data, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            close(fd);
            errno = e;
            return false;
        }
        off += (size_t) w;
    }
    close(fd);
    return true;
}

atomic_uint zd_status_writes;

bool write_replace(const char *dir, const char *name, const char *data, size_t len) {
    char *dst = path_join(dir, name);
    char *tmp = xasprintf("%s.tmp", dst);
    bool ok = write_file(tmp, data, len) && rename(tmp, dst) == 0;
    free(tmp);
    free(dst);
    if (ok) atomic_fetch_add_explicit(&zd_status_writes, 1, memory_order_relaxed);
    return ok;
}

bool path_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

bool path_is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

bool path_is_file(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

char *path_join(const char *a, const char *b) {
    if (b[0] == '/' || a[0] == '\0') return xstrdup(b);
    size_t la = strlen(a);
    return xasprintf("%s%s%s", a, a[la - 1] == '/' ? "" : "/", b);
}

char *path_parent(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') n--;
    if (n == 0 || (n == 1 && p[0] == '/')) return NULL;
    const char *slash = NULL;
    for (size_t i = n; i-- > 0;)
        if (p[i] == '/') {
            slash = p + i;
            break;
        }
    if (slash == NULL) return xstrdup("");
    size_t k = (size_t) (slash - p);
    while (k > 1 && p[k - 1] == '/') k--;
    if (k == 0) k = 1; // "/x" -> "/"
    return xstrndup(p, k);
}

const char *path_file_name(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

bool path_starts_with(const char *p, const char *base) {
    size_t n = strlen(base);
    while (n > 1 && base[n - 1] == '/') n--;
    if (n == 1 && base[0] == '/') return p[0] == '/';
    return strncmp(p, base, n) == 0 && (p[n] == '\0' || p[n] == '/');
}

char *canonicalize_n(const char *p, size_t n) {
    if (memchr(p, '\0', n) != NULL) {
        errno = EINVAL;
        return NULL;
    }
    char *s = xstrndup(p, n);
    char *r = realpath(s, NULL);
    free(s);
    return r;
}

uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000000000ULL + (uint64_t) ts.tv_nsec;
}

void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (long) (ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

// ---------------------------------------------------------------------------------------------
// Threads

struct thread_start {
    void *(*fn)(void *);
    void *arg;
    char name[16];
};

static void *thread_trampoline(void *p) {
    struct thread_start st = *(struct thread_start *) p;
    free(p);
    if (st.name[0]) prctl(PR_SET_NAME, st.name, 0, 0, 0);
    return st.fn(st.arg);
}

bool zd_thread(void *(*fn)(void *), void *arg, size_t stack, const char *name) {
    struct thread_start *st = xrealloc(NULL, sizeof(*st));
    st->fn = fn;
    st->arg = arg;
    st->name[0] = '\0';
    // Thread names are cut to 15 bytes (TASK_COMM_LEN), as std::thread does.
    if (name) snprintf(st->name, sizeof(st->name), "%s", name);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, stack ? stack : 2 * 1024 * 1024);
    pthread_t t;
    int r = pthread_create(&t, &attr, thread_trampoline, st);
    pthread_attr_destroy(&attr);
    if (r != 0) {
        free(st);
        errno = r;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Processes

pid_t zd_spawn(const struct zd_spawn *s, int *out_fd) {
    int errp[2], outp[2] = {-1, -1}, devnull = -1;
    if (out_fd) *out_fd = -1;
    if (pipe2(errp, O_CLOEXEC) != 0) return -1;
    if (s->out == STDIO_PIPE && pipe2(outp, O_CLOEXEC) != 0) goto fail_pipes;
    if (s->in == STDIO_NULL || s->out == STDIO_NULL || s->err == STDIO_NULL) {
        devnull = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (devnull < 0) goto fail_pipes;
    }
    pid_t pid = fork();
    if (pid == 0) {
        // Async-signal-safe calls only: the daemon is multi-threaded.
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        signal(SIGPIPE, SIG_DFL);
        if (s->in == STDIO_NULL && dup2(devnull, 0) < 0) goto child_fail;
        if (s->out == STDIO_NULL && dup2(devnull, 1) < 0) goto child_fail;
        if (s->out == STDIO_PIPE && dup2(outp[1], 1) < 0) goto child_fail;
        if (s->err == STDIO_NULL && dup2(devnull, 2) < 0) goto child_fail;
        if (s->keep_fd >= 0 && fcntl(s->keep_fd, F_SETFD, 0) == -1) goto child_fail;
        execvp(s->path, s->argv);
    child_fail: {
        int e = errno;
        (void) !write(errp[1], &e, sizeof(e));
        _exit(127);
    }
    }
    int saved = errno;
    close(errp[1]);
    if (devnull >= 0) close(devnull);
    if (outp[1] >= 0) close(outp[1]);
    if (pid < 0) {
        close(errp[0]);
        if (outp[0] >= 0) close(outp[0]);
        errno = saved;
        return -1;
    }
    int child_errno = 0;
    ssize_t r;
    do {
        r = read(errp[0], &child_errno, sizeof(child_errno));
    } while (r < 0 && errno == EINTR);
    close(errp[0]);
    if (r == (ssize_t) sizeof(child_errno)) {
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
        }
        if (outp[0] >= 0) close(outp[0]);
        errno = child_errno;
        return -1;
    }
    if (out_fd) *out_fd = outp[0];
    else if (outp[0] >= 0) close(outp[0]);
    return pid;

fail_pipes:
    saved = errno;
    close(errp[0]);
    close(errp[1]);
    if (outp[0] >= 0) close(outp[0]), close(outp[1]);
    errno = saved;
    return -1;
}

char *zd_run_capture(const char *prog, char *const *argv, uint8_t err, size_t *len) {
    struct zd_spawn sp = {prog, argv, -1, STDIO_INHERIT, STDIO_PIPE, err};
    int fd;
    pid_t pid = zd_spawn(&sp, &fd);
    if (pid < 0) return NULL;
    // The output of these tools is a few lines; keep at most 1 MiB and drain the rest so the
    // child is never blocked on a full pipe.
    struct sb b = {0};
    char buf[1024];
    for (;;) {
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        if (b.len < 1024 * 1024) sb_add(&b, buf, (size_t) r);
    }
    close(fd);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    // A tool that failed (non-zero exit, killed) has no answer (NyaZygisk f1e7add).
    if (st != 0 || !utf8_valid(sb_str(&b), b.len)) {
        sb_free(&b);
        return NULL;
    }
    if (len) *len = b.len;
    return sb_take(&b);
}

void release_free_memory(void) {
    typedef int (*mallopt_fn)(int, int);
    mallopt_fn f = (mallopt_fn) dlsym(RTLD_DEFAULT, "mallopt");
    if (f == NULL) return;
    if (f(-104 /* M_PURGE_ALL */, 0) == 0) f(-101 /* M_PURGE */, 0);
}

bool zd_16kb_appcompat(long page_size) {
    if (page_size != 16384) return false;
    typedef void (*compat_fn)(bool);
    compat_fn f = (compat_fn) dlsym(RTLD_DEFAULT, "__loader_android_set_16kb_appcompat_mode");
    if (f == NULL) return false;
    f(true);
    return true;
}
