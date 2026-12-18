// crash_guard_tests.rs: tombstone parsing, strict attribution, ELF build ids, state and a full
// scan over temporary module and tombstone directories.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "test.h"
#include "zd.h"

// A minimal little-endian ELF with one PT_NOTE holding an NT_GNU_BUILD_ID.
static uint8_t *elf_with_build_id(bool is64, const uint8_t *id, size_t idn, size_t *len) {
    uint8_t note[128];
    size_t nn = 0;
    uint32_t v = 4;
    memcpy(note + nn, &v, 4), nn += 4;
    v = (uint32_t) idn;
    memcpy(note + nn, &v, 4), nn += 4;
    v = 3;
    memcpy(note + nn, &v, 4), nn += 4;
    memcpy(note + nn, "GNU", 4), nn += 4;
    memcpy(note + nn, id, idn), nn += idn;
    while (nn % 4) note[nn++] = 0;
    size_t ehsize = is64 ? 64 : 52, phentsize = is64 ? 56 : 32;
    size_t phoff = ehsize, note_off = phoff + 2 * phentsize;
    uint8_t *d = calloc(1, note_off + nn);
    memcpy(d, "\x7f" "ELF", 4);
    d[4] = is64 ? 2 : 1;
    d[5] = 1;
    d[6] = 1;
#define P16(o, x) do { uint16_t t_ = (uint16_t) (x); memcpy(d + (o), &t_, 2); } while (0)
#define P32(o, x) do { uint32_t t_ = (uint32_t) (x); memcpy(d + (o), &t_, 4); } while (0)
#define P64(o, x) do { uint64_t t_ = (uint64_t) (x); memcpy(d + (o), &t_, 8); } while (0)
    if (is64) {
        P64(0x20, phoff);
        P16(0x36, phentsize);
        P16(0x38, 2);
        P32(phoff, 1);
        size_t p = phoff + phentsize;
        P32(p, 4);
        P64(p + 8, note_off);
        P64(p + 32, nn);
    } else {
        P32(0x1c, phoff);
        P16(0x2a, phentsize);
        P16(0x2c, 2);
        P32(phoff, 1);
        size_t p = phoff + phentsize;
        P32(p, 4);
        P32(p + 4, note_off);
        P32(p + 16, nn);
    }
    memcpy(d + note_off, note, nn);
    *len = note_off + nn;
    return d;
}

#define ID_A "0123456789abcdef0123456789abcdef01234567"
#define ID_B "fedcba9876543210fedcba9876543210fedcba98"

static size_t bytes(const char *hex, uint8_t *out) {
    size_t n = strlen(hex) / 2;
    for (size_t i = 0; i < n; i++) {
        unsigned x;
        sscanf(hex + 2 * i, "%2x", &x);
        out[i] = (uint8_t) x;
    }
    return n;
}

static uint8_t *elf_hex(bool is64, const char *hex, size_t *len) {
    uint8_t b[64];
    size_t n = bytes(hex, b);
    return elf_with_build_id(is64, b, n, len);
}

static char *tombstone(const char *process, unsigned uid, const char *signal, const char *const *frames, size_t nf) {
    struct sb t = {0};
    sb_adds(&t, "*** *** *** *** *** *** *** *** *** *** *** *** *** *** *** ***\nBuild fingerprint: 'x'\nABI: 'arm64'\n");
    sb_addf(&t, "Cmdline: %s\npid: 1234, tid: 1240, name: main  >>> %s <<<\nuid: %u\n", process, process, uid);
    sb_addf(&t, "signal %s, code 1 (SEGV_MAPERR), fault addr 0x0\n", signal);
    sb_adds(&t, "    x0  0000000000000000\n\nbacktrace:\n");
    for (size_t i = 0; i < nf; i++) sb_addf(&t, "      %s\n", frames[i]);
    sb_adds(&t, "\nmemory near x0:\n\n--- --- ---\npid: 1234, tid: 1250, name: other  >>> zygote64 <<<\nbacktrace:\n      #00 pc 0000000000001000  /system/lib64/libc.so (BuildId: 1111111111111111)\n");
    return sb_take(&t);
}

static char *module_frame(int i, const char *id) {
    return xasprintf("#%02d pc 000000000001a2b4  /memfd:app-code-cache (deleted) (hook+20) (BuildId: %s)", i, id);
}

static char *libc_frame(int i) {
    return xasprintf("#%02d pc 0000000000058c30  /apex/com.android.runtime/lib64/bionic/libc.so (abort+164) (BuildId: aaaaaaaaaaaaaaaa)", i);
}

static struct zd_bid_map map(void) {
    struct zd_bid_map m = {0};
    strv_push(&m.bid, ID_A), strv_push(&m.module, "modA");
    strv_push(&m.bid, ID_B), strv_push(&m.module, "modB");
    return m;
}

static bool parse(const char *process, unsigned uid, const char *sig, const char *const *f, size_t nf, struct zd_tombstone *t) {
    char *s = tombstone(process, uid, sig, f, nf);
    bool ok = zd_cg_parse_tombstone(s, strlen(s), t);
    free(s);
    return ok;
}

static bool attr_is(const struct zd_tombstone *t, const char *want) {
    struct zd_bid_map m = map();
    const char *got = zd_cg_attribute(t, &m);
    bool ok = want ? (got && strcmp(got, want) == 0) : got == NULL;
    zd_bid_map_free(&m);
    return ok;
}

static void parses_header_and_first_backtrace_only(void) {
    char *f0 = module_frame(0, ID_A), *f1 = libc_frame(1);
    const char *fr[] = {f0, f1};
    struct zd_tombstone t;
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", fr, 2, &t));
    CHECK(t.pid == 1234 && t.tid == 1240 && t.has_uid && t.uid == 0 && t.has_signal && t.signal == 11);
    CHECK(strcmp(t.process, "zygote64") == 0);
    CHECK(t.nframes == 2);
    CHECK(strcmp(t.frames[0].path, "/memfd:app-code-cache") == 0, "%s", t.frames[0].path);
    CHECK(t.frames[0].has_bid && strcmp(t.frames[0].bid, ID_A) == 0);
    CHECK(t.frames[1].index == 1);
    zd_cg_tombstone_free(&t);
    const char *g = "garbage\nno header\n";
    CHECK(!zd_cg_parse_tombstone(g, strlen(g), &t));
    free(f0), free(f1);
}

static void attributes_only_zygote_and_system_server(void) {
    char *f0 = module_frame(0, ID_A);
    const char *fr[] = {f0};
    struct zd_tombstone t;
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", fr, 1, &t) && attr_is(&t, "modA"));
    zd_cg_tombstone_free(&t);
    CHECK(parse("zygote", 0, "11 (SIGSEGV)", fr, 1, &t) && attr_is(&t, "modA"));
    zd_cg_tombstone_free(&t);
    CHECK(parse("system_server", 1000, "11 (SIGSEGV)", fr, 1, &t) && attr_is(&t, "modA"));
    zd_cg_tombstone_free(&t);
    // Same name with another uid, ordinary apps, app zygotes: never.
    struct {
        const char *p;
        unsigned uid;
    } never[] = {{"system_server", 10123}, {"com.example.app", 10123}, {"com.android.chrome_zygote", 99000}, {"webview_zygote", 1053}};
    for (size_t i = 0; i < 4; i++) {
        CHECK(parse(never[i].p, never[i].uid, "11 (SIGSEGV)", fr, 1, &t));
        CHECK(attr_is(&t, NULL), "%s", never[i].p);
        zd_cg_tombstone_free(&t);
    }
    free(f0);
}

static void frame_zero_must_be_the_module_unless_abort_through_libc(void) {
    char *m1 = module_frame(1, ID_B), *l0 = libc_frame(0), *l1 = libc_frame(1), *m2 = module_frame(2, ID_B);
    struct zd_tombstone t;
    // SIGSEGV in libc called from the module: not attributed.
    const char *a[] = {l0, m1};
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", a, 2, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    // abort() in libc called from the module: attributed.
    const char *b[] = {l0, l1, m2};
    CHECK(parse("zygote64", 0, "6 (SIGABRT)", b, 3, &t) && attr_is(&t, "modB"));
    zd_cg_tombstone_free(&t);
    // abort() whose first non-libc frame is some other library: not attributed.
    const char *c[] = {l0, "#01 pc 0000000000001234  /system/lib64/libart.so (BuildId: 2222222222222222)", m2};
    CHECK(parse("zygote64", 0, "6 (SIGABRT)", c, 3, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    // Unknown build id, missing build id: not attributed.
    char *unknown = module_frame(0, "9999999999999999");
    const char *d[] = {unknown};
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", d, 1, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    const char *e[] = {"#00 pc 0000000000001234  <anonymous:7a0000>"};
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", e, 1, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    free(m1), free(l0), free(l1), free(m2), free(unknown);
}

static void build_id_from_elf32_and_elf64(void) {
    char out[129];
    size_t n;
    uint8_t *e = elf_hex(true, ID_A, &n);
    CHECK(zd_cg_elf_build_id(e, n, out) && strcmp(out, ID_A) == 0);
    free(e);
    e = elf_hex(false, ID_B, &n);
    CHECK(zd_cg_elf_build_id(e, n, out) && strcmp(out, ID_B) == 0);
    free(e);
    const char *txt = "not an elf at all, just text.........................";
    CHECK(!zd_cg_elf_build_id((const uint8_t *) txt, strlen(txt), out));
    e = elf_hex(true, ID_A, &n);
    CHECK(!zd_cg_elf_build_id(e, n - 10, out));
    free(e);
}

static void build_id_matches_readelf_on_a_real_binary(void) {
    size_t n;
    char *data = read_file("/proc/self/exe", &n, 0, NULL);
    char ours[129];
    bool have = data && zd_cg_elf_build_id((const uint8_t *) data, n, ours);
    free(data);
    char exe[512];
    ssize_t l = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    CHECK(l > 0);
    exe[l] = '\0';
    char *cmd = xasprintf("readelf -n '%s' 2>/dev/null", exe);
    FILE *p = popen(cmd, "r");
    free(cmd);
    char line[512];
    bool checked = false;
    while (p && fgets(line, sizeof(line), p)) {
        char *b = strstr(line, "Build ID:");
        if (b == NULL) continue;
        b += 9;
        while (*b == ' ') b++;
        b[strcspn(b, "\r\n ")] = '\0';
        CHECK(have && strcmp(ours, b) == 0, "ours %s, readelf %s", have ? ours : "(none)", b);
        checked = true;
        break;
    }
    if (p) pclose(p);
    if (!checked) fprintf(stderr, "readelf unavailable or no build id; skipped the cross-check\n");
}

static void state_is_per_boot_and_bounded(void) {
    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("boot-1");
    CHECK(zd_cg_suspend(&s, "modA", "modA|zygote64|11|tombstone_00"));
    CHECK(!zd_cg_suspend(&s, "modA", "again"));
    CHECK(zd_cg_mark_seen(&s, "tombstone_00|1|2"));
    CHECK(!zd_cg_mark_seen(&s, "tombstone_00|1|2"));
    char *text = zd_cg_status_text(true, &s);
    CHECK(strncmp(text, "schema=1\nenabled=1\nboot_id=boot-1\n", 34) == 0, "%s", text);
    CHECK(strstr(text, "suspended=modA\n"));
    struct zd_cg_state same, next, none;
    zd_cg_parse_status(text, strlen(text), "boot-1", &same);
    CHECK(same.suspended.n == 1 && strcmp(same.suspended.v[0], "modA") == 0);
    CHECK(same.seen.n == 1 && strcmp(same.seen.v[0], "tombstone_00|1|2") == 0);
    zd_cg_parse_status(text, strlen(text), "boot-2", &next);
    CHECK(next.suspended.n == 0 && next.seen.n == 0);
    zd_cg_parse_status(text, strlen(text), "", &none);
    CHECK(none.suspended.n == 0);
    for (int i = 0; i < 100; i++) {
        char k[32];
        snprintf(k, sizeof(k), "t%d|0|1", i);
        zd_cg_mark_seen(&s, k);
    }
    CHECK(s.seen.n == 64);
    // Fields are sanitized: no newlines or separators smuggled into the status file.
    struct zd_cg_state evil = {0};
    evil.boot_id = xstrdup("b\nsuspended=x");
    zd_cg_suspend(&evil, "m\nsuspended=y", "a|b\nc|d|e");
    char *t = zd_cg_status_text(false, &evil);
    int count = 0;
    for (const char *p = t; (p = strstr(p, "\nsuspended=")) != NULL; p++) count++;
    CHECK(count == 1, "%s", t);
    CHECK(!strstr(t, "suspended=y\n") && !strstr(t, "suspended=x\n"));
    free(t), free(text);
    zd_cg_state_free(&s), zd_cg_state_free(&evil), zd_cg_state_free(&same), zd_cg_state_free(&next), zd_cg_state_free(&none);
}

static void enabled_by_default(void) {
#define EN(s) zd_cg_parse_enabled(s, strlen(s))
    CHECK(EN(""));
    CHECK(EN("anonymous_memory=1\n"));
    CHECK(!EN("crash_protection=0\n"));
    CHECK(!EN("x=1\ncrash_protection=off\r\n"));
    CHECK(EN("crash_protection=1\n"));
}

static void write_module(const char *root, const char *id, const char *file, const uint8_t *elf, size_t n) {
    char *d = xasprintf("%s/%s/zygisk", root, id);
    mkdirs(d);
    char *p = xasprintf("%s/%s", d, file);
    put_n(p, elf, n);
    free(p), free(d);
}

static void libs_of(void *ctx, struct zd_libs *out) { zd_cg_module_libraries(ctx, out); }
static void libs_panic(void *ctx, struct zd_libs *out) {
    (void) ctx, (void) out;
    CHECK(false, "libraries must not be rescanned");
}

static void put_tomb(const char *dir, const char *name, char *text) {
    char *p = xasprintf("%s/%s", dir, name);
    put(p, text);
    free(p);
    free(text);
}

static void scan_suspends_once_and_remembers_seen(void) {
    char *modules = tmpdir("cgm"), *tombs = tmpdir("cgt");
    size_t n;
    uint8_t *e = elf_hex(true, ID_A, &n);
    write_module(modules, "modA", "arm64-v8a.so", e, n);
    free(e);
    e = elf_hex(false, ID_B, &n);
    write_module(modules, "modB", "armeabi-v7a.so", e, n);
    free(e);
    // A ZN module listed in zn_modules.txt.
    char *zl = xasprintf("%s/znmod/lib", modules);
    mkdirs(zl);
    char *zso = xasprintf("%s/libzn.so", zl);
    e = elf_hex(true, "abababababababababababababababab", &n);
    put_n(zso, e, n);
    free(e);
    char *zt = xasprintf("%s/znmod/zn_modules.txt", modules);
    put(zt, "name=zygote64 lib/libzn.so\n");

    char *fa = module_frame(0, ID_A), *fapp = module_frame(0, ID_B), *fzn = module_frame(0, "abababababababababababababababab");
    const char *a[] = {fa}, *b[] = {fapp}, *c[] = {fzn};
    put_tomb(tombs, "tombstone_00", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    char *pb = xasprintf("%s/tombstone_00.pb", tombs);
    put(pb, "\x08\x01" "binary");
    put_tomb(tombs, "tombstone_01", tombstone("com.example", 10100, "11 (SIGSEGV)", b, 1));
    put_tomb(tombs, "tombstone_02", tombstone("system_server", 1000, "11 (SIGSEGV)", c, 1));

    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("b");
    struct zd_bid_index idx = {0};
    struct strv newly = {0};
    zd_cg_scan(tombs, false, 0, &s, libs_of, modules, &idx, &newly);
    strv_sort(&newly);
    CHECK(newly.n == 2 && strcmp(newly.v[0], "modA") == 0 && strcmp(newly.v[1], "znmod") == 0);
    CHECK(s.seen.n == 3, "text tombstones only: %zu", s.seen.n);
    CHECK(s.events.n == 2);
    // Second scan: nothing new, nothing re-read.
    struct strv again = {0};
    zd_cg_scan(tombs, false, 0, &s, libs_panic, NULL, &idx, &again);
    CHECK(again.n == 0);
    // A tombstone rewritten in place (same slot, new content) is read again.
    char *fb = module_frame(0, ID_B);
    const char *d[] = {fb, fb, fb};
    put_tomb(tombs, "tombstone_01", tombstone("zygote", 0, "11 (SIGSEGV)", d, 3));
    struct strv third = {0};
    zd_cg_scan(tombs, false, 0, &s, libs_of, modules, &idx, &third);
    CHECK(third.n == 1 && strcmp(third.v[0], "modB") == 0);
    strv_free(&newly), strv_free(&again), strv_free(&third);
    zd_bid_index_free(&idx);
    zd_cg_state_free(&s);
    free(fa), free(fapp), free(fzn), free(fb), free(pb), free(zl), free(zso), free(zt);
    rm_rf(modules), rm_rf(tombs);
    free(modules), free(tombs);
}

static void old_tombstones_are_ignored(void) {
    char *modules = tmpdir("cgm"), *tombs = tmpdir("cgt");
    size_t n;
    uint8_t *e = elf_hex(true, ID_A, &n);
    write_module(modules, "modA", "arm64-v8a.so", e, n);
    free(e);
    char *fa = module_frame(0, ID_A);
    const char *a[] = {fa};
    put_tomb(tombs, "tombstone_05", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("");
    struct zd_bid_index idx = {0};
    struct strv newly = {0};
    uint64_t future = (uint64_t) time(NULL) + 3600;
    zd_cg_scan(tombs, true, future, &s, libs_of, modules, &idx, &newly);
    CHECK(newly.n == 0 && s.seen.n == 0);
    zd_cg_state_free(&s);
    free(fa);
    rm_rf(modules), rm_rf(tombs);
    free(modules), free(tombs);
}

static void *later_write(void *p) {
    sleep_ms(100);
    put(p, "x");
    return NULL;
}

static void inotify_wakes_on_new_file(void) {
    char *d = tmpdir("cgi");
    int fd = zd_cg_watch_dir(d);
    CHECK(fd >= 0);
    char *p = xasprintf("%s/tombstone_07", d);
    pthread_t t;
    pthread_create(&t, NULL, later_write, p);
    CHECK(zd_cg_wait_events(fd));
    pthread_join(t, NULL);
    close(fd);
    free(p);
    rm_rf(d);
    free(d);
}

static void uptime_whole_seconds(void) {
    uint64_t v;
#define UP(s) zd_cg_parse_uptime_secs(s, strlen(s), &v)
    CHECK(UP("12345.67 54321.00\n") && v == 12345);
    CHECK(UP("7 1") && v == 7);
    CHECK(!UP(""));
    CHECK(!UP("x.5 1"));
}


// --- Recovery scenarios: when the evidence is not enough, nobody is suspended. ---

// Two modules ship a library with the same Build ID (a shared template, a copied .so): a crash
// in it cannot be pinned on either, so neither is suspended. The same Build ID twice inside one
// module is not ambiguous.
static void same_build_id_in_two_modules_suspends_nobody(void) {
    char *modules = tmpdir("cgm"), *tombs = tmpdir("cgt");
    size_t n;
    uint8_t *e = elf_hex(true, ID_A, &n);
    write_module(modules, "modA", "arm64-v8a.so", e, n);
    write_module(modules, "modB", "arm64-v8a.so", e, n);
    free(e);
    char *fa = module_frame(0, ID_A);
    const char *a[] = {fa};
    put_tomb(tombs, "tombstone_00", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("b");
    struct zd_bid_index idx = {0};
    struct strv newly = {0};
    zd_cg_scan(tombs, false, 0, &s, libs_of, modules, &idx, &newly);
    CHECK(newly.n == 0 && s.suspended.n == 0, "suspended %zu (%s)", s.suspended.n, newly.n ? newly.v[0] : "");
    strv_free(&newly);
    zd_bid_index_free(&idx);
    zd_cg_state_free(&s);
    rm_rf(modules), rm_rf(tombs);
    free(modules), free(tombs);

    // One module, two files with the same Build ID: still that module.
    modules = tmpdir("cgm"), tombs = tmpdir("cgt");
    e = elf_hex(true, ID_A, &n);
    write_module(modules, "modA", "arm64-v8a.so", e, n);
    write_module(modules, "modA", "x86_64.so", e, n);
    free(e);
    put_tomb(tombs, "tombstone_00", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    struct zd_cg_state s2 = {0};
    s2.boot_id = xstrdup("b");
    struct zd_bid_index idx2 = {0};
    struct strv newly2 = {0};
    zd_cg_scan(tombs, false, 0, &s2, libs_of, modules, &idx2, &newly2);
    CHECK(newly2.n == 1 && strcmp(newly2.v[0], "modA") == 0);
    strv_free(&newly2);
    zd_bid_index_free(&idx2);
    zd_cg_state_free(&s2);
    free(fa);
    rm_rf(modules), rm_rf(tombs);
    free(modules), free(tombs);
}

// tombstoned writes the file while the scan may already read it: a header without a backtrace
// suspends nobody, and the finished file (new size, so a new seen key) is read again.
static void incomplete_tombstone_is_read_again_when_finished(void) {
    char *modules = tmpdir("cgm"), *tombs = tmpdir("cgt");
    size_t n;
    uint8_t *e = elf_hex(true, ID_A, &n);
    write_module(modules, "modA", "arm64-v8a.so", e, n);
    free(e);
    char *p = xasprintf("%s/tombstone_03", tombs);
    put(p, "*** *** ***\nBuild fingerprint: 'x'\npid: 1234, tid: 1240, name: main  >>> zygote64 <<<\nuid: 0\n");
    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("b");
    struct zd_bid_index idx = {0};
    struct strv first = {0}, second = {0};
    zd_cg_scan(tombs, false, 0, &s, libs_of, modules, &idx, &first);
    CHECK(first.n == 0 && s.suspended.n == 0);
    char *fa = module_frame(0, ID_A);
    const char *a[] = {fa};
    put_tomb(tombs, "tombstone_03", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    zd_cg_scan(tombs, false, 0, &s, libs_of, modules, &idx, &second);
    CHECK(second.n == 1 && strcmp(second.v[0], "modA") == 0);
    strv_free(&first), strv_free(&second);
    zd_bid_index_free(&idx);
    zd_cg_state_free(&s);
    free(fa), free(p);
    rm_rf(modules), rm_rf(tombs);
    free(modules), free(tombs);
}

// Damaged evidence never names a module: a frame cut inside its Build ID, a backtrace of
// libc frames only (abort with no caller), a tombstone with no "backtrace:" section, frames
// without numbers.
static void damaged_evidence_names_nobody(void) {
    struct zd_tombstone t;
    char *cut = xasprintf("#00 pc 000000000001a2b4  /memfd:app-code-cache (deleted) (hook+20) (BuildId: %.12s", ID_A);
    const char *a[] = {cut};
    CHECK(parse("zygote64", 0, "11 (SIGSEGV)", a, 1, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    char *l0 = libc_frame(0), *l1 = libc_frame(1), *l2 = libc_frame(2);
    const char *b[] = {l0, l1, l2};
    CHECK(parse("zygote64", 0, "6 (SIGABRT)", b, 3, &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    const char *nobt = "pid: 1234, tid: 1240, name: main  >>> zygote64 <<<\nuid: 0\nsignal 11 (SIGSEGV)\n";
    CHECK(zd_cg_parse_tombstone(nobt, strlen(nobt), &t) && t.nframes == 0 && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    char *fa = module_frame(0, ID_A);
    char *nonum = xasprintf("pid: 1, tid: 1, name: m  >>> zygote64 <<<\nuid: 0\nbacktrace:\n      pc 000000000001a2b4  /memfd:x (BuildId: %s)\n", ID_A);
    CHECK(zd_cg_parse_tombstone(nonum, strlen(nonum), &t) && attr_is(&t, NULL));
    zd_cg_tombstone_free(&t);
    free(cut), free(l0), free(l1), free(l2), free(fa), free(nonum);
}

// Without the module tree (not mounted yet, unreadable) there is no Build ID map: a zygote
// crash with a module frame suspends nobody, and the tombstone is remembered as seen.
static void no_module_tree_suspends_nobody(void) {
    char *tombs = tmpdir("cgt");
    char *fa = module_frame(0, ID_A);
    const char *a[] = {fa};
    put_tomb(tombs, "tombstone_00", tombstone("zygote64", 0, "11 (SIGSEGV)", a, 1));
    struct zd_cg_state s = {0};
    s.boot_id = xstrdup("b");
    struct zd_bid_index idx = {0};
    struct strv newly = {0};
    char *gone = xasprintf("%s/absent", tombs);
    zd_cg_scan(tombs, false, 0, &s, libs_of, gone, &idx, &newly);
    CHECK(newly.n == 0 && s.suspended.n == 0 && s.seen.n == 1);
    strv_free(&newly);
    zd_bid_index_free(&idx);
    zd_cg_state_free(&s);
    free(fa), free(gone);
    rm_rf(tombs);
    free(tombs);
}

// A damaged or foreign status file restores nothing: no boot_id, an empty one, garbage, a
// suspension line before the boot_id line of another boot, overlong lines. The bounds hold.
static void damaged_status_restores_nothing(void) {
    struct zd_cg_state s;
    const char *cases[] = {
            "suspended=modA\n",
            "boot_id=\nsuspended=modA\n",
            "\x01\x02garbage\nsuspended\n=modA\n",
            "suspended=modA\nboot_id=old-boot\n",
    };
    for (size_t i = 0; i < 4; i++) {
        zd_cg_parse_status(cases[i], strlen(cases[i]), "boot-1", &s);
        CHECK(s.suspended.n == 0 && s.seen.n == 0 && s.events.n == 0, "case %zu", i);
        zd_cg_state_free(&s);
    }
    struct sb big = {0};
    sb_adds(&big, "boot_id=boot-1\n");
    for (int i = 0; i < 500; i++) sb_addf(&big, "suspended=m%d\nseen=k%d\nevent=e%d\n", i, i, i);
    char *t = sb_take(&big);
    zd_cg_parse_status(t, strlen(t), "boot-1", &s);
    CHECK(s.suspended.n == 256 && s.seen.n == 64 && s.events.n == 16, "%zu %zu %zu", s.suspended.n, s.seen.n, s.events.n);
    zd_cg_state_free(&s);
    free(t);
}

const struct test_case tests_cg[] = {
        {"crash_guard_tests::parses_header_and_first_backtrace_only", parses_header_and_first_backtrace_only},
        {"crash_guard_tests::attributes_only_zygote_and_system_server", attributes_only_zygote_and_system_server},
        {"crash_guard_tests::frame_zero_must_be_the_module_unless_abort_through_libc", frame_zero_must_be_the_module_unless_abort_through_libc},
        {"crash_guard_tests::build_id_from_elf32_and_elf64", build_id_from_elf32_and_elf64},
        {"crash_guard_tests::build_id_matches_readelf_on_a_real_binary", build_id_matches_readelf_on_a_real_binary},
        {"crash_guard_tests::state_is_per_boot_and_bounded", state_is_per_boot_and_bounded},
        {"crash_guard_tests::enabled_by_default", enabled_by_default},
        {"crash_guard_tests::scan_suspends_once_and_remembers_seen", scan_suspends_once_and_remembers_seen},
        {"crash_guard_tests::old_tombstones_are_ignored", old_tombstones_are_ignored},
        {"crash_guard_tests::inotify_wakes_on_new_file", inotify_wakes_on_new_file},
        {"crash_guard_tests::uptime_whole_seconds", uptime_whole_seconds},
        {"crash_guard_tests::same_build_id_in_two_modules_suspends_nobody", same_build_id_in_two_modules_suspends_nobody},
        {"crash_guard_tests::incomplete_tombstone_is_read_again_when_finished", incomplete_tombstone_is_read_again_when_finished},
        {"crash_guard_tests::damaged_evidence_names_nobody", damaged_evidence_names_nobody},
        {"crash_guard_tests::no_module_tree_suspends_nobody", no_module_tree_suspends_nobody},
        {"crash_guard_tests::damaged_status_restores_nothing", damaged_status_restores_nothing},
        {NULL, NULL},
};
