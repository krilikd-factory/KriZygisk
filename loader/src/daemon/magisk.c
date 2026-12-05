// root_impl/magisk.rs: Magisk detection and its answers about uids, from one snapshot of
// magisk.db and packages.list (NyaZygisk f1e7add).
//
// The snapshot is the output of three `magisk --sqlite` queries (the requester package, the
// uids granted root, the DenyList packages) and the DenyList app ids packages.list gives them
// (the exclusion list's resolver), taken again only when one of their files changed (stat
// fingerprints, compared per request and on each watcher batch). A request used to start
// `magisk` up to three times and `pm` (a Java VM) once per uid, which at boot could keep Zygote
// waiting past the client's 3 s timeout. A query that fails (non-zero exit) keeps the last good
// snapshot; before the first one nothing goes into the shared cache (zd_mg_loaded).
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "zd.h"

// The manager packages of Magisk and its variants (official, alpha, kitsune).
static const char *const pkgs[] = {"com.topjohnwu.magisk", "io.github.vvb2060.magisk",
                                   "io.github.huskydg.magisk"};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct strv g_v[3];  // the requester, the uids granted root, the DenyList packages
static uint8_t g_denied[ZD_APP_ID_BITS / 8];
static struct zd_fp g_fp[3]; // magisk.db, -wal, packages.list
static _Atomic bool g_loaded;
static int g_variant;
static _Atomic uint64_t g_gen;

// The values of `magisk --sqlite` output (one column: a `<column>=<value>` line per row) into
// `out`; frees `text`.
static void values(char *text, struct strv *out) {
    const char *cur = text ? text : "", *end = cur + strlen(cur), *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        const char *eq = memchr(l, '=', len);
        if (eq) strv_push_n(out, eq + 1, len - (size_t) (eq + 1 - l));
    }
    free(text);
}

static char *magisk(char *const *argv) { return zd_run_capture("magisk", argv, STDIO_NULL, NULL); }

int zd_mg_detect(void) {
    char *argv[] = {"magisk", "-V", NULL};
    char *out = magisk(argv);
    if (out == NULL) return ZD_V_NONE;
    const char *p = out;
    size_t n = strlen(out);
    trim(&p, &n);
    int64_t v;
    bool ok = parse_int(p, n, INT32_MIN, INT32_MAX, &v);
    free(out);
    if (!ok) return ZD_V_NONE;
    // As a side effect of a successful version check, the variant is cached.
    char *argv2[] = {"magisk", "-v", NULL};
    char *var = magisk(argv2);
    g_variant = var && strstr(var, "alpha") ? 1 : var && strstr(var, "kitsune") ? 2 : 0;
    free(var);
    LOGI("Detected Magisk variant: %s", pkgs[g_variant]);
    return v >= MIN_MAGISK_VERSION ? ZD_V_SUPPORTED : ZD_V_TOO_OLD;
}

bool zd_mg_refresh(void) {
    // A rollback journal ends in a write of magisk.db itself; WAL mode writes the -wal file.
    const char *files[] = {ZD_MAGISK_DB, ZD_MAGISK_WAL, ZD_PACKAGES_LIST_PATH};
    struct zd_fp fp[3];
    for (int i = 0; i < 3; i++) fp[i] = zd_fingerprint(files[i]);
    pthread_mutex_lock(&g_lock);
    bool changed = false;
    if (!g_loaded || memcmp(fp, g_fp, 2 * sizeof(*fp)) != 0) {
        static const char *const q[] = {"SELECT value FROM strings WHERE key=\"requester\" LIMIT 1",
                                         "SELECT uid FROM policies WHERE policy=2",
                                         "SELECT package_name FROM denylist"};
        char *out[3] = {NULL, NULL, NULL};
        // Each query needs the one before it; a fork without a denylist table still answers.
        for (int i = 0; i < 3 && (i == 0 || out[i == 1 ? 0 : 1]); i++) {
            char *argv[] = {"magisk", "--sqlite", (char *) q[i], NULL};
            out[i] = magisk(argv);
        }
        // A database change counts as a change: it is a user's action, and rare.
        changed = out[1] != NULL;
        if (!changed) LOGW("magisk.db unreadable; keeping the last answers");
        for (int i = 0; i < 3; i++) {
            if (!changed) {
                free(out[i]);
                continue;
            }
            strv_free(&g_v[i]);
            values(out[i], &g_v[i]);
        }
        if (changed) memcpy(g_fp, fp, 2 * sizeof(*fp));
        strv_sort(&g_v[2]);
    }
    if (changed || (g_loaded && memcmp(&fp[2], &g_fp[2], sizeof(*fp)) != 0)) {
        // One package of a shared uid on the DenyList puts the uid on it, in every user.
        uint8_t bits[sizeof(g_denied)];
        if (zd_resolve_app_ids(&g_v[2], ZD_PACKAGES_LIST_PATH, bits, true) == LE_NONE) {
            g_fp[2] = fp[2];
            changed |= memcmp(bits, g_denied, sizeof(bits)) != 0;
            memcpy(g_denied, bits, sizeof(bits));
            g_loaded = true;
        }
    }
    if (changed) atomic_fetch_add(&g_gen, 1);
    pthread_mutex_unlock(&g_lock);
    return changed;
}

bool zd_mg_loaded(void) { return atomic_load(&g_loaded); }

uint64_t zd_mg_generation(void) { return atomic_load(&g_gen); }

// The owner of package p's data directory, or -1 when it is not installed.
static int64_t pkg_uid(const char *p) {
    char *path = xasprintf("%s/%s", ZD_USER_DE, p);
    struct stat st;
    int r = stat(path, &st);
    free(path);
    return r == 0 ? (int64_t) st.st_uid : -1;
}

static bool answer(int what, int32_t uid) {
    if (what == ZD_MG_GRANTED) {
        int64_t v;
        for (size_t i = 0; i < g_v[1].n; i++)
            if (parse_int(g_v[1].v[i], strlen(g_v[1].v[i]), INT32_MIN, INT32_MAX, &v) && v == uid)
                return true;
        return false;
    }
    if (what == ZD_MG_DENIED) {
        uint32_t id = (uint32_t) uid % 100000u - 10000u;
        return uid >= 0 && id < ZD_APP_ID_BITS && g_denied[id / 8] >> (id % 8) & 1;
    }
    // The requester recorded in magisk.db while it is installed, else the detected variant's
    // package, else any known manager package (a fork whose `magisk -v` names no variant).
    int64_t u = g_v[0].n && *g_v[0].v[0] ? pkg_uid(g_v[0].v[0]) : -1;
    if (u < 0) u = pkg_uid(pkgs[g_variant]);
    for (int i = 0; u < 0 && i < 3; i++)
        if (pkg_uid(pkgs[i]) == uid) return true;
    if (u < 0) LOGD("Could not determine Magisk manager UID.");
    return u == uid;
}

bool zd_mg_query(int what, int32_t uid) {
    pthread_mutex_lock(&g_lock);
    bool r = answer(what, uid);
    pthread_mutex_unlock(&g_lock);
    return r;
}
