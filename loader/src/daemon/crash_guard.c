// crash_guard.rs: per-module crash protection for the current boot.
//
// When Zygote or system_server crashes inside a module's code, the guard reads the tombstone,
// finds the module whose library holds the crashing frame (by ELF build id: the libraries are
// loaded from memfds, so the tombstone shows no module path), and suspends that module alone
// until the next boot. Attribution is strict: only this boot's tombstones of zygote/zygote64
// or system_server (uid 1000); frame #00 in the module, or an abort whose frames are all in
// libc up to the first one outside it, which is in the module; the build id must match the
// module library's. State lives in crash_protection.status (boot-id tagged). inotify only.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "zd.h"

#define MAX_TOMBSTONE_BYTES (4 * 1024 * 1024)
#define MAX_SEEN 64
#define MAX_EVENTS 16
#define MAX_SUSPENDED 256
#define ABORT_FRAME_WINDOW 8

// ---------------------------------------------------------------------------------------------
// Tombstone text

static const char *after(const char *s, size_t n, const char *key, size_t *rest) {
    size_t k = strlen(key);
    for (size_t i = 0; i + k <= n; i++) {
        if (memcmp(s + i, key, k) == 0) {
            *rest = n - i - k;
            return s + i + k;
        }
    }
    return NULL;
}

static bool leading_int(const char *s, size_t n, int64_t min, uint64_t max, int64_t *out) {
    trim_start(&s, &n);
    size_t end = 0;
    while (end < n && ((s[end] >= '0' && s[end] <= '9') || (end == 0 && s[end] == '-'))) end++;
    return parse_int(s, end, min, max, out);
}

static bool is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool parse_frame(const char *l, size_t n, struct zd_frame *f) {
    trim_start(&l, &n);
    if (n == 0 || l[0] != '#') return false;
    l++, n--;
    int64_t idx;
    if (!leading_int(l, n, 0, SIZE_MAX, &idx)) return false;
    while (n && l[0] >= '0' && l[0] <= '9') l++, n--;
    trim_start(&l, &n);
    if (!starts_lit(l, n, "pc")) return false;
    l += 2, n -= 2;
    trim_start(&l, &n);
    while (n && is_hex(l[0])) l++, n--;
    trim_start(&l, &n);
    memset(f, 0, sizeof(*f));
    f->index = (size_t) idx;
    size_t bl;
    const char *b = after(l, n, "(BuildId: ", &bl);
    if (b != NULL) {
        size_t k = 0;
        while (k < bl && is_hex(b[k])) k++;
        if (k >= 8 && k <= 128) {
            for (size_t i = 0; i < k; i++)
                f->bid[i] = (char) (b[i] >= 'A' && b[i] <= 'F' ? b[i] + 32 : b[i]);
            f->bid[k] = '\0';
            f->has_bid = true;
        }
    }
    size_t pl;
    const char *paren = after(l, n, " (", &pl);
    size_t path_end = paren ? (size_t) (paren - 2 - l) : n;
    const char *p = l;
    trim(&p, &path_end);
    f->path = xstrndup(p, path_end);
    return true;
}

void zd_cg_tombstone_free(struct zd_tombstone *t) {
    for (size_t i = 0; i < t->nframes; i++) free(t->frames[i].path);
    free(t->frames);
    free(t->process);
    memset(t, 0, sizeof(*t));
}

bool zd_cg_parse_tombstone(const char *text, size_t n, struct zd_tombstone *t) {
    memset(t, 0, sizeof(*t));
    bool header = false, in_bt = false;
    size_t cap = 0;
    const char *cur = text, *end = text + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        int64_t v;
        if (!header) {
            if (starts_lit(l, len, "pid: ")) {
                if (!leading_int(l + 5, len - 5, INT32_MIN, INT32_MAX, &v)) {
                    zd_cg_tombstone_free(t);
                    return false;
                }
                t->pid = (int32_t) v;
                size_t rl;
                const char *r = after(l, len, "tid: ", &rl);
                t->tid = r && leading_int(r, rl, INT32_MIN, INT32_MAX, &v) ? (int32_t) v : t->pid;
                r = after(l, len, ">>> ", &rl);
                if (r != NULL) {
                    size_t el;
                    const char *e = after(r, rl, " <<<", &el);
                    size_t pn = e ? (size_t) (e - 4 - r) : rl;
                    trim(&r, &pn);
                    free(t->process);
                    t->process = xstrndup(r, pn);
                }
                header = true;
            }
            continue;
        }
        if (!t->has_uid && starts_lit(l, len, "uid: ")) {
            if (leading_int(l + 5, len - 5, 0, UINT32_MAX, &v)) {
                t->has_uid = true;
                t->uid = (uint32_t) v;
            }
            continue;
        }
        if (!t->has_signal && starts_lit(l, len, "signal ")) {
            if (leading_int(l + 7, len - 7, INT32_MIN, INT32_MAX, &v)) {
                t->has_signal = true;
                t->signal = (int32_t) v;
            }
            continue;
        }
        const char *te = l;
        size_t tl = len;
        trim_end(&te, &tl);
        if (eq_lit(te, tl, "backtrace:")) {
            if (t->nframes) break; // a later thread's backtrace
            in_bt = true;
            continue;
        }
        if (in_bt) {
            struct zd_frame f;
            if (parse_frame(l, len, &f)) {
                if (t->nframes == cap) {
                    cap = cap ? cap * 2 : 16;
                    t->frames = realloc(t->frames, cap * sizeof(*t->frames));
                    if (t->frames == NULL) abort();
                }
                t->frames[t->nframes++] = f;
            } else {
                const char *b = l;
                size_t bl = len;
                trim(&b, &bl);
                if (!(bl == 0 && t->nframes == 0)) break;
            }
        }
    }
    if (!header) {
        zd_cg_tombstone_free(t);
        return false;
    }
    if (t->process == NULL) t->process = xstrdup("");
    return true;
}

static bool is_zygote(const struct zd_tombstone *t) {
    return strcmp(t->process, "zygote") == 0 || strcmp(t->process, "zygote64") == 0;
}

static bool is_system_server(const struct zd_tombstone *t) {
    return strcmp(t->process, "system_server") == 0 && t->has_uid && t->uid == 1000;
}

static const char *map_lookup(const struct zd_frame *f, const struct zd_bid_map *m) {
    if (!f->has_bid) return NULL;
    size_t i = strv_find(&m->bid, f->bid);
    // An emptied entry is a library two modules share: it names neither.
    return i < m->bid.n && m->module.v[i][0] ? m->module.v[i] : NULL;
}

const char *zd_cg_attribute(const struct zd_tombstone *t, const struct zd_bid_map *map) {
    if (!(is_zygote(t) || is_system_server(t))) return NULL;
    if (t->nframes == 0 || t->frames[0].index != 0) return NULL;
    const char *m = map_lookup(&t->frames[0], map);
    if (m) return m;
    if (t->has_signal && t->signal == 6) {
        // abort(): skip libc's own frames, then the next frame must be the module.
        size_t prev = 0;
        for (size_t i = 0; i < t->nframes && i < ABORT_FRAME_WINDOW; i++) {
            const struct zd_frame *f = &t->frames[i];
            if (f->index != prev) return NULL; // frames out of order: do not guess
            prev++;
            if (strcmp(path_file_name(f->path), "libc.so") == 0) continue;
            return map_lookup(f, map);
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------------------------
// ELF build id (NT_GNU_BUILD_ID through PT_NOTE), from memory or from a file

struct elf_src {
    const uint8_t *data;
    int fd;
    size_t size;
};

static bool src_get(const struct elf_src *s, size_t off, size_t len, void *out) {
    if (off > s->size || s->size - off < len) return false;
    if (s->data) {
        memcpy(out, s->data + off, len);
        return true;
    }
    size_t done = 0;
    while (done < len) {
        ssize_t r = pread(s->fd, (char *) out + done, len - done, (off_t) (off + done));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        done += (size_t) r;
    }
    return true;
}

static bool get_u(const struct elf_src *s, size_t off, size_t width, size_t *v) {
    uint8_t b[8];
    if (!src_get(s, off, width, b)) return false;
    uint64_t x = 0;
    for (size_t i = width; i-- > 0;) x = (x << 8) | b[i];
    *v = (size_t) x;
    return true;
}

static bool add_ok(size_t a, size_t b, size_t *r) {
    if (a > SIZE_MAX - b) return false;
    *r = a + b;
    return true;
}

static bool build_id(const struct elf_src *s, char out[129]) {
    uint8_t ident[6];
    if (s->size < 0x34 || !src_get(s, 0, 6, ident) || memcmp(ident, "\x7f" "ELF", 4) != 0)
        return false;
    bool is64;
    if (ident[4] == 1) is64 = false;
    else if (ident[4] == 2) is64 = true;
    else return false;
    if (ident[5] != 1) return false; // little-endian only (all Android ABIs)
    size_t phoff, phentsize, phnum;
    if (is64) {
        if (!get_u(s, 0x20, 8, &phoff) || !get_u(s, 0x36, 2, &phentsize) || !get_u(s, 0x38, 2, &phnum))
            return false;
    } else {
        if (!get_u(s, 0x1c, 4, &phoff) || !get_u(s, 0x2a, 2, &phentsize) || !get_u(s, 0x2c, 2, &phnum))
            return false;
    }
    if (phnum > 512 || phentsize < (is64 ? 56u : 32u)) return false;
    for (size_t i = 0; i < phnum; i++) {
        size_t ph;
        if (i != 0 && phentsize > SIZE_MAX / i) return false;
        if (!add_ok(phoff, i * phentsize, &ph)) return false;
        size_t p_type;
        if (!get_u(s, ph, 4, &p_type)) return false;
        if (p_type != 4) continue; // PT_NOTE
        size_t off, size, end;
        if (is64) {
            if (!add_ok(ph, 8, &off) || !get_u(s, off, 8, &off)) return false;
            if (!add_ok(ph, 32, &size) || !get_u(s, size, 8, &size)) return false;
        } else {
            if (!add_ok(ph, 4, &off) || !get_u(s, off, 4, &off)) return false;
            if (!add_ok(ph, 16, &size) || !get_u(s, size, 4, &size)) return false;
        }
        if (!add_ok(off, size, &end) || end > s->size) return false;
        uint8_t *notes = malloc(size ? size : 1);
        if (notes == NULL || !src_get(s, off, size, notes)) {
            free(notes);
            return false;
        }
        size_t p = 0;
        bool found = false, fail = false;
        while (p + 12 <= size) {
            uint32_t namesz, descsz, ntype;
            memcpy(&namesz, notes + p, 4);
            memcpy(&descsz, notes + p + 4, 4);
            memcpy(&ntype, notes + p + 8, 4);
            size_t name_off = p + 12, desc_off, next;
            if (!add_ok(name_off, ((size_t) namesz + 3) & ~(size_t) 3, &desc_off) ||
                !add_ok(desc_off, ((size_t) descsz + 3) & ~(size_t) 3, &next)) {
                fail = true;
                break;
            }
            if (next > size + 3) break;
            if (ntype == 3 && namesz == 4 && name_off + 4 <= size &&
                memcmp(notes + name_off, "GNU", 4) == 0) {
                size_t dend;
                if (!add_ok(desc_off, descsz, &dend) || dend > size || descsz == 0 || descsz > 64) {
                    fail = true;
                    break;
                }
                for (size_t k = 0; k < descsz; k++) {
                    static const char hex[] = "0123456789abcdef";
                    out[2 * k] = hex[notes[desc_off + k] >> 4];
                    out[2 * k + 1] = hex[notes[desc_off + k] & 15];
                }
                out[2 * descsz] = '\0';
                found = true;
                break;
            }
            p = next;
        }
        free(notes);
        if (found) return true;
        if (fail) return false;
    }
    return false;
}

bool zd_cg_elf_build_id(const uint8_t *data, size_t n, char out[129]) {
    struct elf_src s = {data, -1, n};
    return build_id(&s, out);
}

static bool file_build_id(const char *path, char out[129]) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    bool ok = false;
    if (fstat(fd, &st) == 0) {
        struct elf_src s = {NULL, fd, (size_t) st.st_size};
        ok = build_id(&s, out);
    }
    close(fd);
    return ok;
}

// ---------------------------------------------------------------------------------------------
// State

static void clean_field(struct sb *b, const char *s, size_t n) {
    size_t kept = 0;
    for (size_t i = 0; i < n && kept < 128; i++) {
        char c = s[i];
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c && strchr("._-+:@", c) != NULL)) {
            sb_addc(b, c);
            kept++;
        }
    }
}

static void clean_fields(struct sb *b, const char *s) {
    for (;;) {
        const char *bar = strchr(s, '|');
        clean_field(b, s, bar ? (size_t) (bar - s) : strlen(s));
        if (bar == NULL) break;
        sb_addc(b, '|');
        s = bar + 1;
    }
}

char *zd_cg_status_text(bool enabled, const struct zd_cg_state *s) {
    struct sb b = {0};
    sb_addf(&b, "schema=1\nenabled=%d\nboot_id=", enabled ? 1 : 0);
    clean_field(&b, s->boot_id ? s->boot_id : "", s->boot_id ? strlen(s->boot_id) : 0);
    sb_addc(&b, '\n');
    for (size_t i = 0; i < s->suspended.n; i++) {
        sb_adds(&b, "suspended=");
        clean_field(&b, s->suspended.v[i], strlen(s->suspended.v[i]));
        sb_addc(&b, '\n');
    }
    for (size_t i = 0; i < s->events.n; i++) {
        sb_adds(&b, "event=");
        clean_fields(&b, s->events.v[i]);
        sb_addc(&b, '\n');
    }
    for (size_t i = 0; i < s->seen.n; i++) {
        sb_adds(&b, "seen=");
        clean_fields(&b, s->seen.v[i]);
        sb_addc(&b, '\n');
    }
    return sb_take(&b);
}

void zd_cg_state_free(struct zd_cg_state *s) {
    free(s->boot_id);
    s->boot_id = NULL;
    strv_free(&s->suspended);
    strv_free(&s->events);
    strv_free(&s->seen);
}

void zd_cg_parse_status(const char *text, size_t n, const char *boot_id, struct zd_cg_state *s) {
    memset(s, 0, sizeof(*s));
    s->boot_id = xstrdup(boot_id);
    struct sb clean = {0};
    clean_field(&clean, boot_id, strlen(boot_id));
    bool same = false;
    const char *cur = text, *end = text + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        if (starts_lit(l, len, "boot_id="))
            same = boot_id[0] != '\0' && eq_lit(l + 8, len - 8, sb_str(&clean));
    }
    sb_free(&clean);
    if (!same) return;
    cur = text;
    while (next_line(&cur, end, &l, &len)) {
        if (starts_lit(l, len, "suspended=")) {
            char *v = xstrndup(l + 10, len - 10);
            if (v[0] && s->suspended.n < MAX_SUSPENDED && !strv_has(&s->suspended, v))
                strv_push(&s->suspended, v);
            free(v);
        } else if (starts_lit(l, len, "event=")) {
            if (s->events.n < MAX_EVENTS) strv_push_n(&s->events, l + 6, len - 6);
        } else if (starts_lit(l, len, "seen=")) {
            if (s->seen.n < MAX_SEEN) strv_push_n(&s->seen, l + 5, len - 5);
        }
    }
}

bool zd_cg_mark_seen(struct zd_cg_state *s, const char *key) {
    if (strv_has(&s->seen, key)) return false;
    if (s->seen.n >= MAX_SEEN) strv_remove0(&s->seen);
    strv_push(&s->seen, key);
    return true;
}

bool zd_cg_suspend(struct zd_cg_state *s, const char *module, const char *event) {
    if (strv_has(&s->suspended, module) || s->suspended.n >= MAX_SUSPENDED) return false;
    strv_push(&s->suspended, module);
    if (s->events.n >= MAX_EVENTS) strv_remove0(&s->events);
    strv_push(&s->events, event);
    return true;
}

bool zd_cg_parse_enabled(const char *cfg, size_t n) {
    const char *cur = cfg, *end = cfg + n, *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim_end_crst(&l, &len);
        if (eq_lit(l, len, "crash_protection=0") || eq_lit(l, len, "crash_protection=off"))
            return false;
        if (eq_lit(l, len, "crash_protection=1") || eq_lit(l, len, "crash_protection=on"))
            return true;
    }
    return true;
}

void zd_cg_write_status(const char *dir, bool enabled, const struct zd_cg_state *s) {
    char *text = zd_cg_status_text(enabled, s);
    write_replace(dir, ZD_CG_STATUS_NAME, text, strlen(text));
    free(text);
}

char *zd_cg_read_boot_id(void) {
    size_t n = 0;
    char *t = read_text("/proc/sys/kernel/random/boot_id", &n);
    if (t == NULL) return xstrdup("");
    const char *p = t;
    trim(&p, &n);
    char *r = xstrndup(p, n);
    free(t);
    return r;
}

bool zd_cg_parse_uptime_secs(const char *s, size_t n, uint64_t *out) {
    const char *cur = s, *tok;
    size_t tl;
    if (!next_token(&cur, s + n, &tok, &tl)) return false;
    const char *dot = memchr(tok, '.', tl);
    int64_t v;
    if (!parse_int(tok, dot ? (size_t) (dot - tok) : tl, 0, UINT64_MAX, &v)) return false;
    *out = (uint64_t) v;
    return true;
}

bool zd_cg_boot_epoch(uint64_t *out) {
    size_t n;
    char *t = read_text("/proc/uptime", &n);
    if (t == NULL) return false;
    uint64_t up;
    bool ok = zd_cg_parse_uptime_secs(t, n, &up);
    free(t);
    struct timespec ts;
    if (!ok || clock_gettime(CLOCK_REALTIME, &ts) != 0 || ts.tv_sec < 0) return false;
    uint64_t now = (uint64_t) ts.tv_sec;
    *out = now > up ? now - up : 0;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Module libraries -> build ids

void zd_libs_free(struct zd_libs *l) {
    strv_free(&l->id);
    strv_free(&l->path);
}

static bool has_so_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot != NULL && dot != name && strcmp(dot + 1, "so") == 0;
}

void zd_cg_module_libraries(const char *modules_dir, struct zd_libs *out) {
    DIR *d = opendir(modules_dir);
    if (d == NULL) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *mdir = path_join(modules_dir, e->d_name);
        char *zdir = path_join(mdir, "zygisk");
        DIR *z = opendir(zdir);
        if (z != NULL) {
            struct dirent *f;
            while ((f = readdir(z)) != NULL) {
                if (strcmp(f->d_name, ".") == 0 || strcmp(f->d_name, "..") == 0) continue;
                if (!has_so_ext(f->d_name)) continue;
                strv_push(&out->id, e->d_name);
                char *p = path_join(zdir, f->d_name);
                strv_push(&out->path, p);
                free(p);
            }
            closedir(z);
        }
        free(zdir);
        char *zn = path_join(mdir, "zn_modules.txt");
        size_t n;
        char *text = read_text(zn, &n);
        free(zn);
        if (text != NULL) {
            const char *cur = text, *end = text + n, *l;
            size_t len;
            while (next_line(&cur, end, &l, &len)) {
                const char *tc = l, *te = l + len, *tok, *last = NULL;
                size_t tl, lastl = 0, count = 0;
                while (next_token(&tc, te, &tok, &tl)) last = tok, lastl = tl, count++;
                if (count < 2) continue;
                char *lib = xstrndup(last, lastl);
                char *p = path_join(mdir, lib);
                strv_push(&out->id, e->d_name);
                strv_push(&out->path, p);
                free(p);
                free(lib);
            }
            free(text);
        }
        free(mdir);
    }
    closedir(d);
}

void zd_bid_map_free(struct zd_bid_map *m) {
    strv_free(&m->bid);
    strv_free(&m->module);
}

void zd_bid_index_free(struct zd_bid_index *idx) {
    for (size_t i = 0; i < idx->n; i++) free(idx->v[i].path);
    free(idx->v);
    memset(idx, 0, sizeof(*idx));
}

void zd_cg_index_map(struct zd_bid_index *idx, const struct zd_libs *libs, struct zd_bid_map *out) {
    bool *live = calloc(idx->n + 1, sizeof(bool));
    if (live == NULL) abort();
    size_t old_n = idx->n;
    for (size_t i = 0; i < libs->path.n; i++) {
        const char *path = libs->path.v[i];
        struct zd_bid_cache *c = NULL;
        for (size_t k = 0; k < idx->n; k++)
            if (strcmp(idx->v[k].path, path) == 0) {
                c = &idx->v[k];
                if (k < old_n) live[k] = true;
                break;
            }
        struct stat st;
        if (stat(path, &st) != 0) continue;
        uint64_t size = (uint64_t) st.st_size;
        int64_t mtime = (int64_t) st.st_mtim.tv_sec;
        if (c == NULL || c->size != size || c->mtime != mtime) {
            if (c == NULL) {
                if (idx->n == idx->cap) {
                    idx->cap = idx->cap ? idx->cap * 2 : 16;
                    idx->v = realloc(idx->v, idx->cap * sizeof(*idx->v));
                    if (idx->v == NULL) abort();
                }
                c = &idx->v[idx->n++];
                c->path = xstrdup(path);
            }
            c->size = size;
            c->mtime = mtime;
            c->has_bid = size <= 256u * 1024 * 1024 && file_build_id(path, c->bid);
        }
        if (c->has_bid) {
            size_t k = strv_find(&out->bid, c->bid);
            if (k == out->bid.n) {
                strv_push(&out->bid, c->bid);
                strv_push(&out->module, libs->id.v[i]);
            } else if (strcmp(out->module.v[k], libs->id.v[i]) != 0) {
                // The same library in two modules: a crash in it names neither.
                out->module.v[k][0] = '\0';
            }
        }
    }
    // Entries of paths no longer listed go; entries added in this call are live.
    size_t w = 0;
    for (size_t k = 0; k < idx->n; k++) {
        if (k < old_n && !live[k]) {
            free(idx->v[k].path);
            continue;
        }
        idx->v[w++] = idx->v[k];
    }
    idx->n = w;
    free(live);
}

// ---------------------------------------------------------------------------------------------
// Scanning

struct pending {
    char *path, *key, *name;
};

static int cmp_pending(const void *a, const void *b) {
    return strcmp(((const struct pending *) a)->key, ((const struct pending *) b)->key);
}

void zd_cg_scan(const char *dir, bool has_since, uint64_t since, struct zd_cg_state *s,
                void (*libs)(void *ctx, struct zd_libs *out), void *ctx,
                struct zd_bid_index *idx, struct strv *newly) {
    DIR *d = opendir(dir);
    if (d == NULL) return;
    struct pending *pv = NULL;
    size_t pn = 0, pcap = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *name = e->d_name;
        if (strncmp(name, "tombstone_", 10) != 0 || strchr(name, '.') != NULL) continue;
        struct stat st;
        if (fstatat(dirfd(d), name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
        if (has_since && (int64_t) st.st_mtim.tv_sec + 5 < (int64_t) since) continue;
        if (st.st_size == 0 || st.st_size > MAX_TOMBSTONE_BYTES) continue;
        char *key = xasprintf("%s|%lld|%lld", name, (long long) st.st_mtim.tv_sec,
                              (long long) st.st_size);
        if (strv_has(&s->seen, key)) {
            free(key);
            continue;
        }
        if (pn == pcap) {
            pcap = pcap ? pcap * 2 : 8;
            pv = realloc(pv, pcap * sizeof(*pv));
            if (pv == NULL) abort();
        }
        pv[pn].path = path_join(dir, name);
        pv[pn].key = key;
        pv[pn].name = xstrdup(name);
        pn++;
    }
    closedir(d);
    if (pn == 0) {
        free(pv);
        return;
    }
    // Keys start with the file name, unique in one directory: no ties.
    qsort(pv, pn, sizeof(*pv), cmp_pending);
    struct zd_tombstone *parsed = calloc(pn, sizeof(*parsed));
    char **names = calloc(pn, sizeof(char *));
    if (parsed == NULL || names == NULL) abort();
    size_t np = 0;
    for (size_t i = 0; i < pn; i++) {
        zd_cg_mark_seen(s, pv[i].key);
        size_t n;
        char *text = read_file(pv[i].path, &n, MAX_TOMBSTONE_BYTES, NULL);
        if (text != NULL) {
            if (zd_cg_parse_tombstone(text, n, &parsed[np])) {
                if (is_zygote(&parsed[np]) || is_system_server(&parsed[np])) {
                    names[np] = pv[i].name;
                    pv[i].name = NULL;
                    np++;
                } else {
                    zd_cg_tombstone_free(&parsed[np]);
                }
            }
            free(text);
        }
        free(pv[i].path);
        free(pv[i].key);
        free(pv[i].name);
    }
    free(pv);
    if (np > 0) {
        struct zd_libs l = {0};
        libs(ctx, &l);
        struct zd_bid_map map = {0};
        zd_cg_index_map(idx, &l, &map);
        zd_libs_free(&l);
        for (size_t i = 0; i < np; i++) {
            const char *m = zd_cg_attribute(&parsed[i], &map);
            if (m != NULL) {
                char *ev = xasprintf("%s|%s|%d|%s", m, parsed[i].process,
                                     parsed[i].has_signal ? parsed[i].signal : 0, names[i]);
                if (zd_cg_suspend(s, m, ev)) strv_push(newly, m);
                free(ev);
            }
        }
        zd_bid_map_free(&map);
    }
    for (size_t i = 0; i < np; i++) {
        zd_cg_tombstone_free(&parsed[i]);
        free(names[i]);
    }
    free(parsed);
    free(names);
}

// ---------------------------------------------------------------------------------------------
// inotify

int zd_cg_watch_dir(const char *dir) {
    int fd = inotify_init1(IN_CLOEXEC);
    if (fd < 0) return -1;
    if (inotify_add_watch(fd, dir, IN_CREATE | IN_MOVED_TO | IN_CLOSE_WRITE) < 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
}

bool zd_cg_wait_events(int fd) {
    uint8_t buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) return true;
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) errno = 0;
        return false;
    }
}
