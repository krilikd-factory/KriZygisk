// settings.rs (config.prop switches, modules.status, modules_list JSON), zn_targets.rs and
// mountinfo.rs: pure text functions.
#include <stdlib.h>
#include <string.h>

#include "zd.h"

// ---------------------------------------------------------------------------------------------
// settings.rs

uint8_t zd_parse_denylist_mode(const char *cfg, size_t n) {
    const char *cur = cfg, *end = cfg + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim_end_crst(&l, &len);
        if (eq_lit(l, len, "denylist_mode=0")) return DENYLIST_IGNORE;
        if (eq_lit(l, len, "denylist_mode=1")) return DENYLIST_UNMOUNT_SKIP;
        if (eq_lit(l, len, "denylist_mode=2")) return DENYLIST_UNMOUNT_LOAD;
    }
    return DENYLIST_UNMOUNT_LOAD;
}

bool zd_parse_dmesg_log(const char *cfg, size_t n) {
    const char *cur = cfg, *end = cfg + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim_end_crst(&l, &len);
        if (eq_lit(l, len, "dmesg_log=1") || eq_lit(l, len, "dmesg_log=on")) return true;
        if (eq_lit(l, len, "dmesg_log=0") || eq_lit(l, len, "dmesg_log=off")) return false;
    }
    return false;
}

const char *zd_load_result_str(uint8_t code) {
    switch (code) {
        case LOAD_LOADED: return "loaded";
        case LOAD_DLOPEN_FAILED: return "dlopen_failed";
        case LOAD_NO_ENTRY: return "no_entry";
        case LOAD_REJECTED: return "rejected";
        default: return NULL;
    }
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

char *zd_modules_status_text(const char *process, const struct zd_load_entry *r, size_t nr,
                             const struct strv *suspended) {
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
    return sb_take(&b);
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

static bool in_list(const char *s, size_t n, const char *const *list) {
    for (; *list; list++)
        if (eq_lit(s, n, *list)) return true;
    return false;
}

int zd_zn_classify(const char *t, size_t n) {
    static const char *const zygote_names[] = {"zygote",       "zygote64",      "zygote32",
                                               "app_process",  "app_process32", "app_process64",
                                               NULL};
    static const char *const zygote_paths[] = {"/system/bin/app_process",
                                               "/system/bin/app_process32",
                                               "/system/bin/app_process64", NULL};
    static const char *const hyos_paths[] = {"/system_ext/bin/hyos_spawner",
                                             "/system/bin/hyos_spawner", NULL};
    if (starts_lit(t, n, "name=")) {
        if (in_list(t + 5, n - 5, zygote_names)) return ZN_TARGET_ZYGOTE;
        if (eq_lit(t + 5, n - 5, "hyos_spawner")) return ZN_TARGET_HYOS;
    } else if (starts_lit(t, n, "path=")) {
        if (in_list(t + 5, n - 5, zygote_paths)) return ZN_TARGET_ZYGOTE;
        if (in_list(t + 5, n - 5, hyos_paths)) return ZN_TARGET_HYOS;
    }
    return ZN_TARGET_UNSUPPORTED;
}

char *zd_zn_describe(const char *content, size_t n, struct strv *unsupported) {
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
        if (zd_zn_classify(first, fl) == ZN_TARGET_UNSUPPORTED) {
            sb_adds(&b, " (unsupported: not a Zygote or hyos_spawner process)");
            if (unsupported) strv_push_n(unsupported, first, fl);
        }
    }
    if (!any) sb_adds(&b, "unknown");
    return sb_take(&b);
}

// ---------------------------------------------------------------------------------------------
// mountinfo.rs: the four fields the daemon uses, taken as written (no unescaping); a malformed
// line fails the whole read.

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
    const char *src;
    size_t sn;
    if (!next_field(&cur, end, &f, &n)) return false; // fs type
    if (!next_field(&cur, end, &src, &sn)) return false;
    if (!next_field(&cur, end, &f, &n)) return false; // super options
    m->root = xstrndup(root, rn);
    m->mount_point = xstrndup(mp, mn);
    m->source = (sn == 0 || eq_lit(src, sn, "none")) ? NULL : xstrndup(src, sn);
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
