// settings.rs (config.prop switches, modules.status, modules_list JSON), zn_targets.rs and
// mountinfo.rs: pure text functions; module scope rules and events.log (a small file helper).
#include <elf.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "zd.h"

// ---------------------------------------------------------------------------------------------
// settings.rs

// Index of the first line of config.prop that is exactly one of `alts` (trailing CR, spaces
// and tabs ignored), or -1. One scanner for every daemon switch; `alts` holds the accepted
// lines one after another, each NUL-terminated (one string, no pointer table to relocate).
const char *zd_nth(const char *s, unsigned i) {
    while (i--) s += strlen(s) + 1;
    return s;
}

int zd_cfg_pick(const char *cfg, size_t n, const char *alts) {
    const char *cur = cfg, *end = cfg + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim_end_crst(&l, &len);
        int i = 0;
        for (const char *a = alts; *a; a += strlen(a) + 1, i++)
            if (eq_lit(l, len, a)) return i;
    }
    return -1;
}

uint8_t zd_parse_denylist_mode(const char *cfg, size_t n) {
    // DENYLIST_IGNORE, _UNMOUNT_SKIP, _UNMOUNT_LOAD are 0, 1, 2: the index is the mode.
    int i = zd_cfg_pick(cfg, n, "denylist_mode=0\0denylist_mode=1\0denylist_mode=2\0");
    return i < 0 ? DENYLIST_UNMOUNT_LOAD : (uint8_t) i;
}

bool zd_parse_dmesg_log(const char *cfg, size_t n) {
    return (unsigned) zd_cfg_pick(cfg, n, "dmesg_log=1\0dmesg_log=on\0dmesg_log=0\0dmesg_log=off\0") < 2;
}

// K21: "Zygisk only" - no Zygisk Next module is planned for any process.
bool zd_parse_zygisk_only(const char *cfg, size_t n) {
    return zd_cfg_pick(cfg, n, "zygisk_only=1\0") == 0;
}

// zn_services=1 (off by default): ZN modules may also be loaded into the native services named
// in zn_modules.txt (NyaZygisk b0e1477, TraceMode::ZN_OTHER).
bool zd_parse_zn_services(const char *cfg, size_t n) {
    return zd_cfg_pick(cfg, n, "zn_services=1\0") == 0;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *) a, y = *(const uint32_t *) b;
    return (x > y) - (x < y);
}

// K13: launch.status from the last `total` (at most ZD_LAUNCH_WINDOW) samples of a ring.
// Nearest rank: median_us is the lower middle value, p90_us the smallest value with at least
// 90 % of the window at or below it.
char *zd_launch_status_text(const uint32_t *ring, uint32_t total) {
    uint32_t n = total < ZD_LAUNCH_WINDOW ? total : ZD_LAUNCH_WINDOW, v[ZD_LAUNCH_WINDOW];
    if (n == 0) return xasprintf("schema=1\nsamples=0\n");
    memcpy(v, ring, n * sizeof(*v));
    qsort(v, n, sizeof(*v), cmp_u32);
    return xasprintf("schema=1\nsamples=%u\nwindow=%u\nmedian_us=%u\np90_us=%u\nmax_us=%u\n", total, n,
                     v[(n - 1) / 2], v[(9 * n + 9) / 10 - 1], v[n - 1]);
}

// One NUL-separated table, in code order (LOAD_LOADED = 1 first); codes past it are unknown.
const char *zd_load_result_str(uint8_t code) {
    return code >= LOAD_LOADED && code <= LOAD_SKIPPED
               ? zd_nth("loaded\0dlopen_failed\0no_entry\0rejected\0rejected_api\0rejected_unregistered\0"
                        "rejected_incomplete\0skipped",
                        code - LOAD_LOADED)
               : NULL;
}

// ASCII alphanumerics and "._-+@", at most 128 of them. Bytes of multi-byte UTF-8 characters
// never match, so filtering bytes is filtering characters.
static void clean_name(struct sb *b, const char *s) {
    size_t kept = 0;
    for (; *s && kept < 128; s++) {
        char c = *s;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            strchr("._-+@", c) != NULL) {
            sb_addc(b, c);
            kept++;
        }
    }
}

char *zd_server_status_text(const struct zd_load_entry *r, size_t nr) {
    struct sb b = {0};
    sb_adds(&b, "");
    for (size_t i = 0; i < nr; i++) {
        struct sb id = {0};
        clean_name(&id, r[i].name);
        char *s = sb_take(&id);
        if (s && *s) sb_addf(&b, "server.%s=%s\n", s, zd_load_result_str(r[i].code));
        free(s);
    }
    return sb_take(&b);
}

char *zd_modules_status_text(const char *process, const struct zd_load_entry *r, size_t nr,
                             const struct strv *suspended, const struct strv *dormant) {
    struct sb b = {0};
    sb_adds(&b, "schema=1\nreporter=");
    clean_name(&b, process);
    sb_addc(&b, '\n');
    for (size_t i = 0; i < nr + (suspended ? suspended->n : 0); i++) {
        size_t mark = b.len;
        sb_adds(&b, "module=");
        size_t at = b.len;
        clean_name(&b, i < nr ? r[i].name : suspended->v[i - nr]);
        if (b.len == at) {
            b.len = mark;
            b.p[mark] = '\0';
            continue;
        }
        sb_addc(&b, '|');
        sb_adds(&b, i < nr ? zd_load_result_str(r[i].code) : "suspended");
        sb_addc(&b, '\n');
    }
    for (size_t i = 0; i < nr; i++) {
        if (!r[i].us) continue;
        sb_adds(&b, "cost.");
        clean_name(&b, r[i].name);
        sb_addf(&b, "=%u\n", r[i].us);
    }
    for (size_t i = 0; i < nr; i++) {
        if (!r[i].kb || r[i].code != LOAD_LOADED) continue; // no badge for a module that costs nothing
        sb_adds(&b, "mem.");
        clean_name(&b, r[i].name);
        sb_addf(&b, "=%u\n", r[i].kb);
    }
    for (size_t i = 0; dormant && i < dormant->n; i++) {
        sb_adds(&b, "dormant.");
        clean_name(&b, dormant->v[i]);
        sb_adds(&b, "=1\n");
    }
    return sb_take(&b);
}

uint32_t zd_elf_dirty_kb(int fd, size_t page, bool whole) {
    Elf64_Ehdr eh;
    Elf64_Phdr ph[64];
    if (pread(fd, &eh, sizeof(eh), 0) != (ssize_t) sizeof(eh) || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 ||
        eh.e_ident[EI_CLASS] != ELFCLASS64 || eh.e_phentsize != sizeof(Elf64_Phdr) || eh.e_phnum > 64 ||
        page == 0 || (page & (page - 1)) != 0)
        return 0;
    size_t sz = eh.e_phnum * sizeof(Elf64_Phdr);
    if (pread(fd, ph, sz, (off_t) eh.e_phoff) != (ssize_t) sz) return 0;
    uint64_t total = 0;
    for (size_t i = 0; i < eh.e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD || (!whole && !(ph[i].p_flags & PF_W))) continue;
        if (ph[i].p_memsz > (1ULL << 32) || ph[i].p_vaddr > (1ULL << 40)) return 0; // not a real library
        total += ((ph[i].p_vaddr + ph[i].p_memsz + page - 1) & ~(uint64_t) (page - 1)) -
                 (ph[i].p_vaddr & ~(uint64_t) (page - 1));
    }
    return (uint32_t) (total / 1024);
}

bool zd_scope_allows(const char *t, size_t n, const char *id, uint32_t app) {
    size_t il = strlen(id);
    for (const char *p = t, *e = t + n, *nl; p < e; p = nl + 1) {
        nl = memchr(p, '\n', (size_t) (e - p));
        if (nl == NULL) nl = e;
        if ((size_t) (nl - p) <= il || memcmp(p, id, il) != 0 || p[il] != '=') continue;
        bool plus = false, hit = false;
        for (const char *q = p + il + 1, *c; q < nl; q = c + 1) {
            c = memchr(q, ',', (size_t) (nl - q));
            if (c == NULL) c = nl;
            uint64_t v = 0;
            bool ok = c - q > 1 && c - q <= 10 && (*q == '+' || *q == '-');
            for (const char *d = q + 1; ok && d < c; d++) ok = *d >= '0' && *d <= '9', v = v * 10 + (uint64_t) (*d - '0');
            if (!ok) continue; // a malformed token says nothing
            if (*q == '-' && v == app) return false;
            if (*q == '+') plus = true, hit |= v == app;
        }
        if (plus && !hit) return false;
    }
    return true;
}

static bool any_module_allows(const char *const *names, size_t n, char *const sc[2], const size_t scn[2], uint32_t app) {
    for (size_t m = 0; m < n; m++) {
        bool ok = true;
        for (int i = 0; ok && i < 2; i++)
            if (sc[i]) ok = zd_scope_allows(sc[i], scn[i], names[m], app);
        if (ok) return true;
    }
    return false;
}

bool zd_scope_skip_bits(const char *const *names, size_t n, char *const sc[2], const size_t scn[2], uint8_t *bits) {
    // An app id no token names gets the answer of one no token can name (a token has at most 9
    // digits). Every id after a sign is evaluated on its own: a superset of the valid tokens.
    uint8_t seen[12500] = {0};
    size_t ids = 0;
    for (int i = 0; i < 2; i++)
        for (size_t k = 0; sc[i] && k < scn[i]; k++) {
            if (sc[i][k] != '+' && sc[i][k] != '-') continue;
            uint32_t v = 0, d = 0;
            while (k + 1 < scn[i] && sc[i][k + 1] >= '0' && sc[i][k + 1] <= '9' && d < 10) v = v * 10 + (uint32_t) (sc[i][++k] - '0'), d++;
            if (d == 0 || d > 9 || v >= 100000 || seen[v >> 3] & 1u << (v & 7)) continue;
            seen[v >> 3] |= (uint8_t) (1u << (v & 7)), ids++;
        }
    // shortcut: each answer rescans both files per module; past this the daemon keeps asking
    // (no map), which only costs the IPC it costs today. Parse each module's lines once if needed.
    if ((uint64_t) (ids + 1) * (n ? n : 1) * (scn[0] + scn[1] + 1) > (64u << 20)) return false; // 64-bit: size_t is 32 on v7a
    memset(bits, any_module_allows(names, n, sc, scn, UINT32_MAX) ? 0 : 0xFF, 12500);
    for (uint32_t v = 0; v < 100000; v++) {
        if (!(seen[v >> 3] & 1u << (v & 7))) continue;
        if (any_module_allows(names, n, sc, scn, v)) bits[v >> 3] &= (uint8_t) ~(1u << (v & 7));
        else bits[v >> 3] |= (uint8_t) (1u << (v & 7));
    }
    return true;
}

void zd_event_append(const char *dir, const char *line, uint64_t now) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    char *p = path_join(dir, "events.log"), *rec = xasprintf("%llu %s", (unsigned long long) now, line);
    pthread_mutex_lock(&lock);
    int fd = open(p, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        (void) !write(fd, rec, strlen(rec));
        off_t size = lseek(fd, 0, SEEK_END);
        close(fd);
        size_t n = 0;
        char *t = size > 32768 ? read_file(p, &n, 0, NULL) : NULL;
        const char *k = t && n > 16384 ? memchr(t + n - 16384, '\n', 16384) : NULL;
        if (k) write_replace(dir, "events.log", k + 1, (size_t) (t + n - k - 1));
        free(t);
    }
    pthread_mutex_unlock(&lock);
    free(rec), free(p);
}

void zd_json_str(struct sb *b, const char *s) {
    sb_addc(b, '"');
    for (; *s; s++) {
        unsigned char c = (unsigned char) *s;
        switch (c) {
            case '"': sb_adds(b, "\\\""); break;
            case '\\': sb_adds(b, "\\\\"); break;
            case '\n': sb_adds(b, "\\n"); break;
            case '\r': sb_adds(b, "\\r"); break;
            case '\t': sb_adds(b, "\\t"); break;
            default:
                if (c < 0x20) sb_addf(b, "\\u%04x", c);
                else sb_addc(b, (char) c);
        }
    }
    sb_addc(b, '"');
}

void zd_module_json(struct sb *b, const char *name, const char *kind, const char *target,
                    bool companion) {
    sb_adds(b, companion ? "{\"companion\":true,\"name\":" : "{\"companion\":false,\"name\":");
    zd_json_str(b, name);
    sb_adds(b, ",\"target\":");
    zd_json_str(b, target);
    sb_adds(b, ",\"type\":");
    zd_json_str(b, kind);
    sb_addc(b, '}');
}

// ---------------------------------------------------------------------------------------------
// zn_targets.rs: which zn_modules.txt targets KriZygisk serves (Zygote and hyos_spawner only).

// s is one of the NUL-separated strings of alts (ended by an empty one).
static bool in_list(const char *s, size_t n, const char *alts) {
    for (; *alts; alts += strlen(alts) + 1)
        if (eq_lit(s, n, alts)) return true;
    return false;
}

int zd_zn_classify(const char *t, size_t n) {
    if (starts_lit(t, n, "name=")) {
        if (in_list(t + 5, n - 5, "zygote\0zygote64\0zygote32\0app_process\0app_process32\0app_process64\0"))
            return ZN_TARGET_ZYGOTE;
        if (eq_lit(t + 5, n - 5, "hyos_spawner")) return ZN_TARGET_HYOS;
    } else if (starts_lit(t, n, "path=")) {
        if (in_list(t + 5, n - 5, "/system/bin/app_process\0/system/bin/app_process32\0/system/bin/app_process64\0"))
            return ZN_TARGET_ZYGOTE;
        if (in_list(t + 5, n - 5, "/system_ext/bin/hyos_spawner\0/system/bin/hyos_spawner\0")) return ZN_TARGET_HYOS;
    }
    return ZN_TARGET_UNSUPPORTED;
}

// With zn_services=1 every other program is a native service KriZygisk can serve too
// (TraceMode::ZN_OTHER), except init itself, which no module is ever loaded into.
bool zd_zn_is_init_target(const char *t, size_t n) {
    return eq_lit(t, n, "name=init") || eq_lit(t, n, "path=/init") || eq_lit(t, n, "path=/system/bin/init");
}

char *zd_zn_describe_ex(const char *content, size_t n, bool services, struct strv *unsupported) {
    struct sb b = {0};
    bool any = false;
    const char *cur = content, *end = content + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        const char *tc = l, *te = l + len, *first, *second;
        size_t fl, sl;
        if (!next_token(&tc, te, &first, &fl) || !next_token(&tc, te, &second, &sl)) continue;
        if (any) sb_adds(&b, ", ");
        any = true;
        sb_add(&b, first, fl);
        if (zd_zn_classify(first, fl) != ZN_TARGET_UNSUPPORTED) continue;
        if (services && !zd_zn_is_init_target(first, fl)) {
            sb_adds(&b, " (native service)");
            continue;
        }
        sb_adds(&b, services ? " (unsupported: init)"
                             : " (unsupported: not a Zygote or hyos_spawner process; see zn_services)");
        if (unsupported) strv_push_n(unsupported, first, fl);
    }
    if (!any) sb_adds(&b, "unknown");
    return sb_take(&b);
}

char *zd_zn_describe(const char *content, size_t n, struct strv *unsupported) {
    return zd_zn_describe_ex(content, n, false, unsupported);
}

// ---------------------------------------------------------------------------------------------
// mountinfo.rs: the fields the daemon uses, paths with their \ooo escapes decoded (NyaZygisk
// 8a8e7bc: umount2 needs the real path); a malformed line fails the whole read.

// In place: \ooo (three octal digits, first 0-3) becomes the byte.
static char *unescape_dup(const char *f, size_t n) {
    char *s = xstrndup(f, n), *w = s;
    for (const char *r = s; *r;) {
        if (r[0] == '\\' && r[1] >= '0' && r[1] <= '3' && r[2] >= '0' && r[2] <= '7' && r[3] >= '0' &&
            r[3] <= '7') {
            *w++ = (char) (((r[1] - '0') << 6) | ((r[2] - '0') << 3) | (r[3] - '0'));
            r += 4;
        } else {
            *w++ = *r++;
        }
    }
    *w = 0;
    return s;
}

static bool is_adb_path(const char *f, size_t n) {
    char *p = unescape_dup(f, n);
    bool hit = strcmp(p, "/data/adb") == 0 || strncmp(p, "/data/adb/", 10) == 0;
    free(p);
    return hit;
}

// An overlayfs with a layer under /data/adb: a module overlay (NyaZygisk 8a8e7bc). Paths with
// a backslash-escaped ',' or ':' are not split correctly and so not recognized.
static bool adb_overlay(const char *type, size_t tn, const char *o, size_t on) {
    if (!eq_lit(type, tn, "overlay") && !eq_lit(type, tn, "overlayfs")) return false;
    for (const char *end = o + on; o < end;) {
        const char *c = memchr(o, ',', (size_t) (end - o)), *oe = c ? c : end;
        const char *eq = memchr(o, '=', (size_t) (oe - o));
        if (eq != NULL) {
            size_t kn = (size_t) (eq - o);
            const char *v = eq + 1;
            if (eq_lit(o, kn, "lowerdir")) {
                while (v < oe) {
                    const char *k = memchr(v, ':', (size_t) (oe - v)), *ve = k ? k : oe;
                    if (is_adb_path(v, (size_t) (ve - v))) return true;
                    v = ve + 1;
                }
            } else if ((eq_lit(o, kn, "lowerdir+") || eq_lit(o, kn, "datadir+") || eq_lit(o, kn, "upperdir") ||
                        eq_lit(o, kn, "workdir")) &&
                       is_adb_path(v, (size_t) (oe - v))) {
                return true;
            }
        }
        o = oe + 1;
    }
    return false;
}

static bool next_field(const char **cur, const char *end, const char **f, size_t *n) {
    if (*cur > end) return false;
    const char *sp = memchr(*cur, ' ', (size_t) (end - *cur));
    *f = *cur;
    *n = sp ? (size_t) (sp - *cur) : (size_t) (end - *cur);
    *cur = sp ? sp + 1 : end + 1;
    return true;
}

static bool parse_line(const char *l, size_t len, struct zd_mount *m) {
    const char *cur = l, *end = l + len, *f;
    size_t n;
    int64_t v;
    if (!next_field(&cur, end, &f, &n) || !parse_int(f, n, INT32_MIN, INT32_MAX, &v)) return false;
    m->mnt_id = (int32_t) v;
    if (!next_field(&cur, end, &f, &n) || !parse_int(f, n, INT32_MIN, INT32_MAX, &v)) return false;
    if (!next_field(&cur, end, &f, &n)) return false; // major:minor
    const char *root, *mp;
    size_t rn, mn;
    if (!next_field(&cur, end, &root, &rn) || !next_field(&cur, end, &mp, &mn)) return false;
    if (!next_field(&cur, end, &f, &n)) return false; // options
    for (;;) {
        if (!next_field(&cur, end, &f, &n)) return false;
        if (eq_lit(f, n, "-")) break;
        const char *colon = memchr(f, ':', n);
        size_t tag = colon ? (size_t) (colon - f) : n;
        if (eq_lit(f, tag, "shared") || eq_lit(f, tag, "master") || eq_lit(f, tag, "propagate_from")) {
            if (colon == NULL) return false;
            const char *num = colon + 1;
            const char *c2 = memchr(num, ':', (size_t) (f + n - num));
            size_t nl = c2 ? (size_t) (c2 - num) : (size_t) (f + n - num);
            if (!parse_int(num, nl, INT32_MIN, INT32_MAX, &v)) return false;
        }
    }
    const char *src, *type;
    size_t sn, tn;
    if (!next_field(&cur, end, &type, &tn)) return false;
    if (!next_field(&cur, end, &src, &sn)) return false;
    if (!next_field(&cur, end, &f, &n)) return false; // super options
    m->adb_overlay = adb_overlay(type, tn, f, n);
    m->root = unescape_dup(root, rn);
    m->mount_point = unescape_dup(mp, mn);
    m->source = (sn == 0 || eq_lit(src, sn, "none")) ? NULL : unescape_dup(src, sn);
    return true;
}

bool zd_mountinfo_parse(const char *text, size_t n, struct zd_mount **out, size_t *count) {
    struct zd_mount *v = NULL;
    size_t c = 0, cap = 0;
    const char *cur = text, *end = text + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        if (c == cap) {
            cap = cap ? cap * 2 : 32;
            struct zd_mount *g = realloc(v, cap * sizeof(*v));
            if (g == NULL) {
                zd_mountinfo_free(v, c);
                return false;
            }
            v = g;
        }
        if (!parse_line(l, len, &v[c])) {
            zd_mountinfo_free(v, c);
            return false;
        }
        c++;
    }
    *out = v;
    *count = c;
    return true;
}

void zd_mountinfo_free(struct zd_mount *m, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(m[i].root);
        free(m[i].mount_point);
        free(m[i].source);
    }
    free(m);
}
