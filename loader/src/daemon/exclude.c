// exclude.rs: the per-app exclusion list (exclude_apps / exclude_unmount in config.prop), as
// a transactional store.
//
// A reload reads the file (size-bounded), checks it (UTF-8, no NUL, every non-comment line
// key=value, valid package names, exclude_unmount 0 or 1) and resolves the app ids from
// packages.list before anything replaces the active snapshot. A failure keeps the last good
// snapshot and the generation, and is reported as a sanitized code only. A missing config.prop
// is a valid state (no exclusions, exclude_unmount=1); `exclude_apps=` is a deliberate clear.
// The generation rises only when the effective answer changes. The lazy check in lookup stays
// as the fallback for a packages.list watch that is unavailable or not due yet, and as the
// per-request read while the watcher is down.
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "zd.h"

#define MAX_PACKAGES_LIST_BYTES (32 * 1024 * 1024)
#define MAX_PACKAGE_NAME 255
#define PER_USER_RANGE 100000u
#define AID_APP_START 10000u
#define AID_APP_END 19999u

const char *zd_load_error_code(uint8_t e) {
    static const char *const codes[] = {"none",      "io",          "permission",
                                        "too_large", "not_utf8",    "nul",
                                        "malformed", "bad_package", "bad_value",
                                        "packages_list"};
    return e < sizeof(codes) / sizeof(*codes) ? codes[e] : "none";
}

const char *zd_rc_code(struct zd_rc r) {
    switch (r.kind) {
        case RC_INITIAL: return "initial";
        case RC_APPLIED: return "applied";
        case RC_ERROR: return "error";
        default: return "unchanged"; // RC_UNCHANGED, RC_SKIPPED
    }
}

static bool valid_package(const char *s, size_t n) {
    if (n == 0 || n > MAX_PACKAGE_NAME) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              c == '.' || c == '_'))
            return false;
    }
    return true;
}

static void dedup_sorted(struct strv *s) {
    strv_sort(s);
    size_t w = 0;
    for (size_t i = 0; i < s->n; i++) {
        if (w > 0 && strcmp(s->v[w - 1], s->v[i]) == 0) {
            free(s->v[i]);
            continue;
        }
        s->v[w++] = s->v[i];
    }
    s->n = w;
}

void zd_excl_config_free(struct zd_excl_config *c) { strv_free(&c->pkgs); }

uint8_t zd_parse_config(const char *bytes, size_t n, struct zd_excl_config *out) {
    memset(out, 0, sizeof(*out));
    out->unmount = true;
    if (n > ZD_MAX_CONFIG_BYTES) return LE_TOO_LARGE;
    if (memchr(bytes, '\0', n) != NULL) return LE_NUL;
    if (!utf8_valid(bytes, n)) return LE_NOT_UTF8;
    const char *cur = bytes, *end = bytes + n;
    while (cur <= end) {
        const char *nl = memchr(cur, '\n', (size_t) (end - cur));
        const char *line = cur;
        size_t len = nl ? (size_t) (nl - cur) : (size_t) (end - cur);
        cur = nl ? nl + 1 : end + 1;
        trim(&line, &len);
        if (len == 0 || line[0] == '#') continue;
        const char *eq = memchr(line, '=', len);
        if (eq == NULL) goto malformed;
        const char *key = line, *val = eq + 1;
        size_t kl = (size_t) (eq - line), vl = len - kl - 1;
        trim(&key, &kl);
        if (kl == 0) goto malformed;
        if (eq_lit(key, kl, "exclude_apps")) {
            struct strv pk = {0};
            const char *vc = val, *ve = val + vl;
            while (vc <= ve) {
                const char *comma = memchr(vc, ',', (size_t) (ve - vc));
                const char *p = vc;
                size_t pl = comma ? (size_t) (comma - vc) : (size_t) (ve - vc);
                vc = comma ? comma + 1 : ve + 1;
                trim(&p, &pl);
                if (pl == 0) continue;
                if (!valid_package(p, pl)) {
                    strv_free(&pk);
                    zd_excl_config_free(out);
                    return LE_BAD_PACKAGE;
                }
                strv_push_n(&pk, p, pl);
            }
            dedup_sorted(&pk);
            strv_free(&out->pkgs);
            out->pkgs = pk;
        } else if (eq_lit(key, kl, "exclude_unmount")) {
            trim(&val, &vl);
            if (eq_lit(val, vl, "0")) out->unmount = false;
            else if (eq_lit(val, vl, "1")) out->unmount = true;
            else {
                zd_excl_config_free(out);
                return LE_BAD_VALUE;
            }
        }
    }
    return LE_NONE;
malformed:
    zd_excl_config_free(out);
    return LE_MALFORMED;
}

static uint8_t io_error(int e) { return e == EACCES || e == EPERM ? LE_PERMISSION : LE_IO; }

// 0: missing; 1: read; -1: error (code in *err).
static int read_bounded(const char *path, size_t limit, char **buf, size_t *len, uint8_t *err) {
    bool big = false;
    *buf = read_file(path, len, limit, &big);
    if (*buf == NULL) {
        if (errno == ENOENT) return 0;
        *err = io_error(errno);
        return -1;
    }
    if (big) {
        free(*buf);
        *buf = NULL;
        *err = LE_TOO_LARGE;
        return -1;
    }
    return 1;
}

static bool pkg_in(const struct strv *pkgs, const char *s, size_t n) {
    size_t lo = 0, hi = pkgs->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const char *m = pkgs->v[mid];
        size_t ml = strlen(m);
        int c = memcmp(m, s, ml < n ? ml : n);
        if (c == 0) c = ml < n ? -1 : (ml > n ? 1 : 0);
        if (c == 0) return true;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return false;
}

static uint8_t resolve_app_ids(const struct strv *pkgs, const char *list, uint8_t *bits) {
    memset(bits, 0, ZD_APP_ID_BITS / 8);
    if (pkgs->n == 0) return LE_NONE;
    char *text;
    size_t n;
    uint8_t e;
    if (read_bounded(list, MAX_PACKAGES_LIST_BYTES, &text, &n, &e) != 1) return LE_PACKAGES_LIST;
    // packages.list: "<package> <uid> <debuggable> <dataDir> <seinfo> <gids>". Packages sharing
    // one uid are all excluded or none is.
    uint32_t *total = calloc(ZD_APP_ID_BITS, sizeof(uint32_t));
    uint32_t *excluded = calloc(ZD_APP_ID_BITS, sizeof(uint32_t));
    if (total == NULL || excluded == NULL) abort();
    const char *cur = text, *end = text + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        const char *tc = l, *te = l + len, *name, *uid;
        size_t nl, ul;
        int64_t u;
        if (!next_token(&tc, te, &name, &nl) || !next_token(&tc, te, &uid, &ul)) continue;
        if (!parse_int(uid, ul, 0, UINT32_MAX, &u)) continue;
        uint32_t app_id = (uint32_t) u % PER_USER_RANGE;
        if (app_id < AID_APP_START || app_id > AID_APP_END) continue;
        total[app_id - AID_APP_START]++;
        if (pkg_in(pkgs, name, nl)) excluded[app_id - AID_APP_START]++;
    }
    for (size_t i = 0; i < ZD_APP_ID_BITS; i++)
        if (excluded[i] > 0 && total[i] == excluded[i]) bits[i / 8] |= (uint8_t) (1u << (i % 8));
    free(total);
    free(excluded);
    free(text);
    return LE_NONE;
}

static bool monotonic_ms(uint64_t *out) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return false;
    *out = (uint64_t) ts.tv_sec * 1000 + (uint64_t) ts.tv_nsec / 1000000;
    return true;
}

// Inode, size and both times: the gate that keeps a lookup from re-reading unchanged files.
static struct zd_fp fingerprint(const char *path) {
    struct zd_fp f;
    memset(&f, 0, sizeof(f));
    struct stat st;
    if (stat(path, &st) != 0) return f;
    f.some = true;
    f.dev = (uint64_t) st.st_dev;
    f.ino = (uint64_t) st.st_ino;
    f.size = (uint64_t) st.st_size;
    f.mtime_s = (int64_t) st.st_mtim.tv_sec;
    f.mtime_ns = (int64_t) st.st_mtim.tv_nsec;
    f.ctime_s = (int64_t) st.st_ctim.tv_sec;
    f.ctime_ns = (int64_t) st.st_ctim.tv_nsec;
    return f;
}

static bool fp_eq(const struct zd_fp *a, const struct zd_fp *b) {
    return a->some == b->some &&
           (!a->some || (a->dev == b->dev && a->ino == b->ino && a->size == b->size &&
                         a->mtime_s == b->mtime_s && a->mtime_ns == b->mtime_ns &&
                         a->ctime_s == b->ctime_s && a->ctime_ns == b->ctime_ns));
}

static bool config_eq(const struct zd_excl_config *a, const struct zd_excl_config *b) {
    if (a->unmount != b->unmount || a->pkgs.n != b->pkgs.n) return false;
    for (size_t i = 0; i < a->pkgs.n; i++)
        if (strcmp(a->pkgs.v[i], b->pkgs.v[i]) != 0) return false;
    return true;
}

struct zd_store *zd_store_new(const char *config, const char *list) {
    struct zd_store *s = calloc(1, sizeof(*s));
    if (s == NULL) abort();
    s->config = xstrdup(config);
    s->list = xstrdup(list);
    pthread_mutex_init(&s->lock, NULL);
    s->active.unmount = true;
    atomic_init(&s->generation, 0);
    atomic_init(&s->degraded, false);
    return s;
}

void zd_store_free(struct zd_store *s) {
    if (s == NULL) return;
    zd_excl_config_free(&s->active);
    pthread_mutex_destroy(&s->lock);
    free(s->config);
    free(s->list);
    free(s);
}

uint64_t zd_store_generation(struct zd_store *s) { return atomic_load(&s->generation); }

struct zd_excl_stats zd_store_stats(struct zd_store *s) {
    pthread_mutex_lock(&s->lock);
    struct zd_excl_stats st = s->stats;
    pthread_mutex_unlock(&s->lock);
    return st;
}

void zd_store_set_degraded(struct zd_store *s, bool on) { atomic_store(&s->degraded, on); }

bool zd_store_degraded(struct zd_store *s) { return atomic_load(&s->degraded); }

static struct zd_rc reconcile_locked(struct zd_store *s, bool force) {
    struct zd_fp cfg_fp = fingerprint(s->config);
    struct zd_fp list_fp =
            s->active.pkgs.n == 0 && s->initialized ? s->list_fp : fingerprint(s->list);
    if (!force && s->initialized) {
        bool list_same = s->active.pkgs.n == 0 || fp_eq(&list_fp, &s->list_fp);
        if ((fp_eq(&cfg_fp, &s->config_fp) && list_same) ||
            (s->has_failed && fp_eq(&s->failed_fp, &cfg_fp) && list_same))
            return (struct zd_rc){RC_SKIPPED, 0};
    }

    s->stats.reload_total++;
    s->stats.has_last_reload_ms = monotonic_ms(&s->stats.last_reload_ms);
    struct zd_excl_config cfg;
    uint8_t err = LE_NONE;
    char *bytes;
    size_t n;
    int r = read_bounded(s->config, ZD_MAX_CONFIG_BYTES, &bytes, &n, &err);
    if (r == 0) {
        memset(&cfg, 0, sizeof(cfg));
        cfg.unmount = true;
    } else if (r == 1) {
        err = zd_parse_config(bytes, n, &cfg);
        free(bytes);
    }
    uint8_t bits[ZD_APP_ID_BITS / 8];
    struct zd_fp list_fp_now;
    if (err == LE_NONE) {
        list_fp_now = fingerprint(s->list);
        err = resolve_app_ids(&cfg.pkgs, s->list, bits);
        if (err != LE_NONE) zd_excl_config_free(&cfg);
    }
    struct zd_rc result;
    if (err != LE_NONE) {
        s->has_failed = true;
        s->failed_fp = cfg_fp;
        s->stats.reload_error++;
        s->stats.last_error = err;
        LOGW("exclude: reload refused (%s); keeping the last good list", zd_load_error_code(err));
        result = (struct zd_rc){RC_ERROR, err};
    } else {
        s->config_fp = cfg_fp;
        s->list_fp = list_fp_now;
        s->has_failed = false;
        if (!s->initialized) result.kind = RC_INITIAL;
        else if (config_eq(&cfg, &s->active) && memcmp(bits, s->app_ids, sizeof(bits)) == 0)
            result.kind = RC_UNCHANGED;
        else result.kind = RC_APPLIED;
        result.err = 0;
        s->initialized = true;
        if (result.kind == RC_UNCHANGED) {
            s->stats.reload_unchanged++;
            zd_excl_config_free(&cfg);
        } else {
            s->stats.reload_success++;
            zd_excl_config_free(&s->active);
            s->active = cfg;
            memcpy(s->app_ids, bits, sizeof(bits));
            // Published under the state lock: a reader that saw the old generation computed
            // its answer from the old snapshot.
            atomic_fetch_add(&s->generation, 1);
        }
#ifdef ZYGISK_DEBUG
        size_t ids = 0;
        for (size_t i = 0; i < sizeof(s->app_ids); i++) ids += (size_t) __builtin_popcount(s->app_ids[i]);
        LOGD("exclude: %s (%zu package(s), %zu app id(s), unmount=%s)", zd_rc_code(result),
             s->active.pkgs.n, ids, s->active.unmount ? "true" : "false");
#endif
    }
    s->stats.has_last_result = true;
    s->stats.last_result = result;
    return result;
}

struct zd_rc zd_store_reconcile(struct zd_store *s) {
    pthread_mutex_lock(&s->lock);
    struct zd_rc r = reconcile_locked(s, true);
    pthread_mutex_unlock(&s->lock);
    return r;
}

struct zd_lookup zd_store_lookup(struct zd_store *s, uint32_t uid) {
    uint32_t app_id = uid % PER_USER_RANGE;
    struct zd_lookup lk = {-1, 0, {RC_SKIPPED, 0}};
    if (app_id < AID_APP_START || app_id > AID_APP_END) {
        lk.generation = zd_store_generation(s);
        return lk;
    }
    pthread_mutex_lock(&s->lock);
    bool force = !s->initialized || zd_store_degraded(s);
    lk.result = reconcile_locked(s, force);
    uint32_t i = app_id - AID_APP_START;
    if (s->app_ids[i / 8] & (1u << (i % 8))) lk.unmount = s->active.unmount ? 1 : 0;
    lk.generation = zd_store_generation(s);
    pthread_mutex_unlock(&s->lock);
    return lk;
}

static struct zd_store *g_store;
static pthread_once_t g_store_once = PTHREAD_ONCE_INIT;

static void store_init(void) { g_store = zd_store_new(ZD_CONFIG_PATH, ZD_PACKAGES_LIST_PATH); }

struct zd_store *zd_excl(void) {
    pthread_once(&g_store_once, store_init);
    return g_store;
}

bool zd_cache_insert_if_current(pthread_mutex_t *lock, uint64_t computed,
                                uint64_t (*current)(void *), bool (*allowed)(void *),
                                void (*insert)(void *), void *ctx) {
    pthread_mutex_lock(lock);
    bool ok = allowed(ctx) && current(ctx) == computed;
    if (ok) insert(ctx);
    pthread_mutex_unlock(lock);
    return ok;
}

void zd_cache_invalidate(pthread_mutex_t *lock, void (*clear)(void *), void *ctx) {
    pthread_mutex_lock(lock);
    clear(ctx);
    pthread_mutex_unlock(lock);
}
