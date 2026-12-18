// settings_tests.rs, pool_tests.rs, mountinfo_tests.rs, fdpass_tests.rs, zn_targets_tests.rs.
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include "test.h"
#include "zd.h"
#include "zkd_daemon.h"
#include "../../src/include/zkd_shm.h"

// ------------------------------------------------------------------------------ settings

#define DM(s) zd_parse_denylist_mode(s, strlen(s))
static void denylist_mode_values_and_default(void) {
    CHECK(DM("") == DENYLIST_UNMOUNT_LOAD);
    CHECK(DM("denylist_mode=0\n") == DENYLIST_IGNORE);
    CHECK(DM("x=1\ndenylist_mode=1\r\n") == DENYLIST_UNMOUNT_SKIP);
    CHECK(DM("denylist_mode=2") == DENYLIST_UNMOUNT_LOAD);
    CHECK(DM("denylist_mode=7\ndenylist_mode=1") == DENYLIST_UNMOUNT_SKIP);
    CHECK(DM("denylist_mode=0\ndenylist_mode=1") == DENYLIST_IGNORE);
    CHECK(DENYLIST_IGNORE == 0 && DENYLIST_UNMOUNT_LOAD == 2);
}

#define DL(s) zd_parse_dmesg_log(s, strlen(s))
static void dmesg_log_off_by_default(void) {
    CHECK(!DL(""));
    CHECK(DL("dmesg_log=1\n"));
    CHECK(!DL("dmesg_log=0\ndmesg_log=1\n"));
    CHECK(!DL("dmesg_log=yes\n"));
}

#define ZO(s) zd_parse_zygisk_only(s, strlen(s))
static void zygisk_only_off_by_default(void) {
    CHECK(!ZO(""));
    CHECK(ZO("a=1\nzygisk_only=1 \r\n"));
    CHECK(!ZO("zygisk_only=0\n"));
    CHECK(!ZO("zygisk_only=yes\nzygisk_only=true\n"));
    CHECK(zd_cfg_pick("q\ny=2\nx=1\n", 10, "x=1\0y=2\0") == 1);
    CHECK(zd_cfg_pick("q\n", 2, "x=1\0y=2\0") == -1);
}

static void zn_services_off_by_default(void) {
    CHECK(!zd_parse_zn_services("", 0));
    CHECK(zd_parse_zn_services("a=1\nzn_services=1\n", 18));
    CHECK(!zd_parse_zn_services("zn_services=0\n", 14));
    CHECK(!zd_parse_zn_services("zn_services=yes\n", 16));
}

static void launch_status_median_p90(void) {
    uint32_t ring[ZD_LAUNCH_WINDOW] = {0};
    char *t = zd_launch_status_text(ring, 0);
    CHECK(strcmp(t, "schema=1\nsamples=0\n") == 0, "%s", t);
    free(t);
    ring[0] = 700;
    t = zd_launch_status_text(ring, 1);
    CHECK(strcmp(t, "schema=1\nsamples=1\nwindow=1\nmedian_us=700\np90_us=700\nmax_us=700\n") == 0, "%s", t);
    free(t);
    // 1..10 in any order: lower median 5, nearest-rank p90 9.
    const uint32_t ten[] = {10, 3, 7, 1, 9, 2, 8, 4, 6, 5};
    memcpy(ring, ten, sizeof(ten));
    t = zd_launch_status_text(ring, 10);
    CHECK(strcmp(t, "schema=1\nsamples=10\nwindow=10\nmedian_us=5\np90_us=9\nmax_us=10\n") == 0, "%s", t);
    free(t);
    // A full ring after 1000 samples: only the window counts, samples keeps the total.
    for (uint32_t i = 0; i < ZD_LAUNCH_WINDOW; i++) ring[i] = 100 + i;
    t = zd_launch_status_text(ring, 1000);
    CHECK(strcmp(t, "schema=1\nsamples=1000\nwindow=64\nmedian_us=131\np90_us=157\nmax_us=163\n") == 0, "%s", t);
    free(t);
}

static void load_result_codes(void) {
    // 4 is what a pre-v3.5 loader sends; 5-7 are the causes; 8 is skipped; 0, 9 and up are unknown.
    const char *want[] = {NULL, "loaded", "dlopen_failed", "no_entry", "rejected", "rejected_api",
                          "rejected_unregistered", "rejected_incomplete", "skipped", NULL};
    for (uint8_t c = 0; c <= 9; c++) {
        const char *s = zd_load_result_str(c);
        CHECK(want[c] ? s && strcmp(s, want[c]) == 0 : s == NULL, "code %u", c);
    }
    CHECK(zd_load_result_str(255) == NULL);
    // The loader and the daemon share the numbers.
    CHECK(LOAD_REJECTED_API == ZKD_LOAD_REJECTED_API && LOAD_REJECTED_UNREGISTERED == ZKD_LOAD_REJECTED_UNREGISTERED &&
          LOAD_REJECTED_INCOMPLETE == ZKD_LOAD_REJECTED_INCOMPLETE && LOAD_REJECTED == ZKD_LOAD_REJECTED &&
          LOAD_SKIPPED == ZKD_LOAD_SKIPPED);
}

static void modules_status_text_names_the_reject_cause(void) {
    struct zd_load_entry r[] = {{"a", LOAD_REJECTED_API}, {"u", LOAD_REJECTED_UNREGISTERED},
                                {"i", LOAD_REJECTED_INCOMPLETE}, {"old", LOAD_REJECTED}};
    char *t = zd_modules_status_text("system_server", r, 4, NULL, NULL);
    CHECK(strcmp(t, "schema=1\nreporter=system_server\nmodule=a|rejected_api\nmodule=u|rejected_unregistered\n"
                    "module=i|rejected_incomplete\nmodule=old|rejected\n") == 0, "%s", t);
    free(t);
}

static void module_scope_rules(void) {
    const char *t = "modA=+10050,+10051\nmodB=-10050\nmodC=+x,-10050,junk,+\nmodAx=-10052\n";
    size_t n = strlen(t);
    CHECK(zd_scope_allows(t, n, "modA", 10050) && zd_scope_allows(t, n, "modA", 10051));
    CHECK(!zd_scope_allows(t, n, "modA", 10052), "a + list admits only its apps");
    CHECK(!zd_scope_allows(t, n, "modB", 10050) && zd_scope_allows(t, n, "modB", 10051));
    CHECK(!zd_scope_allows(t, n, "modC", 10050) && zd_scope_allows(t, n, "modC", 10099), "malformed tokens decide nothing");
    CHECK(zd_scope_allows(t, n, "mod", 10052) && zd_scope_allows(t, n, "modA", 0) == false);
    CHECK(zd_scope_allows(t, n, "other", 10050) && zd_scope_allows("", 0, "modA", 1), "no rule allows");
    CHECK(zd_scope_allows("m=-99999999999", 14, "m", 1215752191), "an over-long number is ignored, not wrapped");
}

// The skip map against the answer READ_MODULES_UID gives (module_allowed: both files must pass).
static bool served_by_scope(const char *const *names, size_t n, char *const sc[2], const size_t scn[2], uint32_t app) {
    for (size_t m = 0; m < n; m++) {
        bool ok = true;
        for (int i = 0; i < 2; i++)
            if (sc[i] && !zd_scope_allows(sc[i], scn[i], names[m], app)) ok = false;
        if (ok) return true;
    }
    return false;
}
#define BIT(b, a) (((b)[(a) >> 3] >> ((a) & 7)) & 1)
static uint8_t g_bits[12500];
static void skip(const char *const *names, size_t n, const char *prop, const char *autos) {
    char *sc[2] = {(char *) prop, (char *) autos};
    size_t scn[2] = {prop ? strlen(prop) : 0, autos ? strlen(autos) : 0};
    CHECK(zd_scope_skip_bits(names, n, sc, scn, g_bits));
}

static void scope_skip_bits_cases(void) {
    const char *ab[] = {"modA", "modB"}, *a[] = {"modA"};
    skip(NULL, 0, "modA=+1\n", NULL); // no module: ReadModules serves nothing anywhere
    for (size_t i = 0; i < sizeof(g_bits); i++) CHECK(g_bits[i] == 0xFF, "byte %zu", i);
    skip(a, 1, NULL, NULL);
    for (size_t i = 0; i < sizeof(g_bits); i++) CHECK(g_bits[i] == 0, "an unscoped module skips byte %zu", i);
    skip(a, 1, "modA=+10999\n", NULL);
    CHECK(!BIT(g_bits, 10999) && BIT(g_bits, 10123) && BIT(g_bits, 0) && BIT(g_bits, 99999), "+ only");
    skip(a, 1, "modA=-10123\n", NULL);
    CHECK(BIT(g_bits, 10123) && !BIT(g_bits, 10124) && !BIT(g_bits, 1000), "- only");
    skip(a, 1, "modA=+10999,+10123\n", "modA=-10123\n");
    CHECK(BIT(g_bits, 10123) && !BIT(g_bits, 10999) && BIT(g_bits, 10500), "both files must pass");
    skip(ab, 2, "modA=+10999\n", NULL);
    CHECK(!BIT(g_bits, 10123) && !BIT(g_bits, 10999), "modB has no line: loads everywhere");
    skip(ab, 2, "modA=+10999\nmodB=+10998\n", NULL);
    CHECK(BIT(g_bits, 10123) && !BIT(g_bits, 10999) && !BIT(g_bits, 10998), "either module");
    skip(a, 1, "modA=+abc,+,++5,+1a,-0x\n", NULL);
    CHECK(!BIT(g_bits, 5) && !BIT(g_bits, 1) && !BIT(g_bits, 0) && !BIT(g_bits, 10123), "malformed tokens decide nothing");
    skip(a, 1, "modA=+abc,+10999\n", NULL);
    CHECK(BIT(g_bits, 10123) && !BIT(g_bits, 10999), "malformed beside a valid +");
    skip(a, 1, "modA=+100123\n", NULL);
    CHECK(BIT(g_bits, 123) && BIT(g_bits, 100123 % 100000) && BIT(g_bits, 10123), "an id past 99999 never matches an app id");
    skip(a, 1, "modA=+0\n", NULL);
    CHECK(!BIT(g_bits, 0) && BIT(g_bits, 1) && BIT(g_bits, 10123), "+0 (integrity block)");
    skip(a, 1, NULL, "modA=-1000\n");
    CHECK(BIT(g_bits, 1000) && !BIT(g_bits, 10123), "-1000 (trial run)");
    skip(a, 1, "modAx=+10999\nmodA=+000010123\n", NULL);
    CHECK(!BIT(g_bits, 10123) && BIT(g_bits, 10999), "another module's line, leading zeros");
    // Too much to evaluate: no map at all (the daemon is asked, as without it).
    struct sb big = {0};
    sb_adds(&big, "modA=");
    for (int i = 0; i < 9000; i++) sb_addf(&big, "%s-%d", i ? "," : "", 10000 + i);
    char *sc[2] = {(char *) sb_str(&big), NULL};
    size_t scn[2] = {strlen(sb_str(&big)), 0};
    const char *many[64];
    for (int i = 0; i < 64; i++) many[i] = "modA";
    CHECK(!zd_scope_skip_bits(many, 64, sc, scn, g_bits), "a huge scope file is not mapped");
    sb_free(&big);
}

// 2000 random scope.prop / scope.auto pairs: every bit equals the READ_MODULES_UID answer.
static void scope_skip_bits_match_read_modules(void) {
    const char *mods[] = {"m0", "m1", "m2", "m01"};
    const char *toks[] = {"+10000", "-10000", "+10001", "-10001", "+10002", "-10002", "+0", "-0", "+1000", "-1000",
                          "+99999", "-99999", "+100000", "+x", "+", "-1a", "++10001", "+000010002", "+1234567890"};
    uint32_t seed = 12345;
#define RND(n) ((seed = seed * 1103515245u + 12345u) >> 16) % (n)
    for (int it = 0; it < 2000; it++) {
        char text[2][512];
        for (int f = 0; f < 2; f++) {
            size_t o = 0;
            int lines = (int) RND(4);
            for (int l = 0; l < lines; l++) {
                o += (size_t) snprintf(text[f] + o, sizeof(text[f]) - o, "%s=", mods[RND(4)]);
                int nt = (int) RND(4);
                for (int t = 0; t < nt; t++) o += (size_t) snprintf(text[f] + o, sizeof(text[f]) - o, "%s%s", t ? "," : "", toks[RND(19)]);
                o += (size_t) snprintf(text[f] + o, sizeof(text[f]) - o, "\n");
            }
            text[f][o] = 0;
        }
        size_t n = 1 + RND(3);
        bool missing0 = RND(5) == 0, missing1 = RND(3) == 0;
        char *sc[2] = {missing0 ? NULL : text[0], missing1 ? NULL : text[1]};
        size_t scn[2] = {sc[0] ? strlen(sc[0]) : 0, sc[1] ? strlen(sc[1]) : 0};
        CHECK(zd_scope_skip_bits(mods, n, sc, scn, g_bits));
        uint32_t r1 = RND(100000), r2 = RND(100000);
        const uint32_t probe[] = {0, 1, 999, 1000, 1001, 9999, 10000, 10001, 10002, 10003, 12345, 99998, 99999, r1, r2};
        for (size_t k = 0; k < sizeof(probe) / sizeof(*probe); k++) {
            uint32_t app = probe[k];
            CHECK(BIT(g_bits, app) == !served_by_scope(mods, n, sc, scn, app), "it %d app %u n %zu\nprop:\n%s\nauto:\n%s", it, app, n,
                  sc[0] ? sc[0] : "(none)", sc[1] ? sc[1] : "(none)");
        }
    }
#undef RND
}

// The injector's reading of the map (zkd_skip_lookup): anything incomplete, torn or stale is "ask".
static struct zkd_scope_key g_now[2];
static bool g_now_ok = true;
static _Atomic uint32_t *g_bump; // when set, the keys callback moves the seqlock (a writer arrived)
static bool keys_cb(void *ctx, struct zkd_scope_key *k) {
    (void) ctx;
    if (g_bump) atomic_fetch_add(g_bump, 2);
    memcpy(k, g_now, sizeof(g_now));
    return g_now_ok;
}

static void skip_lookup_asks_when_unsure(void) {
    static _Alignas(8) uint8_t map[ZKD_SHM_SIZE];
    struct zkd_skip_region *r = (struct zkd_skip_region *) (map + ZKD_SKIP_OFFSET);
    struct zkd_scope_key k[2] = {{1, 2, 3, 4, 5}, {0, 0, 0, 0, 0}};
    r->magic = ZKD_SKIP_MAGIC, r->valid = 1;
    memcpy(r->key, k, sizeof(k)), memcpy(g_now, k, sizeof(k));
    r->bits[10123 >> 3] |= 1u << (10123 & 7);
    CHECK(zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "a complete map with matching keys");
    CHECK(zkd_skip_lookup(map, sizeof(map), 99910123, keys_cb, NULL), "user 999 dual app: the same app id");
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10124, keys_cb, NULL), "bit clear");
    CHECK(!zkd_skip_lookup(map, sizeof(struct zkd_shm_flags), 10123, keys_cb, NULL), "a v4.1 daemon's mapping (65540 bytes)");
    CHECK(!zkd_skip_lookup(NULL, 0, 10123, keys_cb, NULL), "no mapping");
    r->magic = 0;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "bad magic");
    r->magic = ZKD_SKIP_MAGIC, r->valid = 0;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "valid = 0 (after a refresh)");
    r->valid = 1;
    atomic_store(&r->seq, 3);
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "odd seq: a writer is inside");
    atomic_store(&r->seq, 4);
    g_bump = &r->seq;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "seq moved during the read");
    g_bump = NULL;
    CHECK(zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL));
    g_now[0].ctime_ns++;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "scope.prop changed by 1 ns of ctime");
    g_now[0].ctime_ns--, g_now[1].ino = 7;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "scope.auto appeared");
    g_now[1].ino = 0, g_now_ok = false;
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "keys unknown (stat refused)");
    g_now_ok = true;
    memset(r->bits, 0, sizeof(r->bits));
    CHECK(!zkd_skip_lookup(map, sizeof(map), 10123, keys_cb, NULL), "an all-zero map skips nothing");
    memset(map, 0, sizeof(map));
    memset(g_now, 0, sizeof(g_now));
    CHECK(!zkd_skip_lookup(map, sizeof(map), 0, keys_cb, NULL), "a zero region (fresh daemon) skips nothing");
}

static void module_cost_ema_and_status(void) {
    CHECK(zd_ema(0, 400) == 400 && zd_ema(400, 0) == 300 && zd_ema(100, 200) == 125);
    CHECK(zd_ema(4000000000u, 4000000000u) == 4000000000u, "no overflow");
    struct zd_load_entry r[] = {{"modA", LOAD_LOADED, 125, 48}, {"modB", LOAD_SKIPPED, 0, 0}};
    char *t = zd_modules_status_text("app", r, 2, NULL, NULL);
    CHECK(strcmp(t, "schema=1\nreporter=app\nmodule=modA|loaded\nmodule=modB|skipped\ncost.modA=125\nmem.modA=48\n") == 0, "%s", t);
    free(t);
}

// Writable PT_LOAD segments, page-rounded at both ends; all of them with `whole`.
static void elf_dirty_kb_estimate(void) {
    struct {
        Elf64_Ehdr eh;
        Elf64_Phdr ph[4];
    } f = {0};
    memcpy(f.eh.e_ident, ELFMAG, SELFMAG);
    f.eh.e_ident[EI_CLASS] = ELFCLASS64;
    f.eh.e_phoff = sizeof(f.eh), f.eh.e_phentsize = sizeof(Elf64_Phdr), f.eh.e_phnum = 4;
    f.ph[0] = (Elf64_Phdr){.p_type = PT_LOAD, .p_flags = PF_R | PF_X, .p_vaddr = 0, .p_memsz = 0x5000};
    f.ph[1] = (Elf64_Phdr){.p_type = PT_LOAD, .p_flags = PF_R | PF_W, .p_vaddr = 0x5f00, .p_memsz = 0x200};  // 2 pages
    f.ph[2] = (Elf64_Phdr){.p_type = PT_DYNAMIC, .p_flags = PF_R | PF_W, .p_vaddr = 0x6000, .p_memsz = 0x100};
    f.ph[3] = (Elf64_Phdr){.p_type = PT_LOAD, .p_flags = PF_R | PF_W, .p_vaddr = 0x8000, .p_memsz = 0x2001}; // 3 pages
    char *d = tmpdir("elf"), *p = path_join(d, "lib.so");
    int fd = open(p, O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && write(fd, &f, sizeof(f)) == (ssize_t) sizeof(f));
    CHECK(zd_elf_dirty_kb(fd, 4096, false) == 20, "%u", zd_elf_dirty_kb(fd, 4096, false));
    CHECK(zd_elf_dirty_kb(fd, 4096, true) == 40, "%u", zd_elf_dirty_kb(fd, 4096, true));
    CHECK(zd_elf_dirty_kb(fd, 16384, false) == 32, "16K pages: %u", zd_elf_dirty_kb(fd, 16384, false));
    CHECK(zd_elf_dirty_kb(fd, 3000, false) == 0, "a page size that is not a power of two");
    f.ph[3].p_memsz = 1ULL << 40;
    CHECK(pwrite(fd, &f, sizeof(f), 0) == (ssize_t) sizeof(f) && zd_elf_dirty_kb(fd, 4096, false) == 0, "absurd segment");
    f.eh.e_ident[EI_CLASS] = ELFCLASS32;
    CHECK(pwrite(fd, &f, sizeof(f), 0) == (ssize_t) sizeof(f) && zd_elf_dirty_kb(fd, 4096, true) == 0, "not ELF64");
    close(fd);
    CHECK(zd_elf_dirty_kb(-1, 4096, true) == 0);
    unlink(p), rmdir(d), free(p), free(d);
}

static void events_log_is_capped(void) {
    char *d = tmpdir("events"), *p = path_join(d, "events.log");
    zd_event_append(d, "first\n", 1);
    char *t = get(p);
    CHECK(t && strcmp(t, "1 first\n") == 0, "%s", t);
    free(t);
    char line[200];
    memset(line, 'x', 198), line[198] = '\n', line[199] = '\0';
    for (int i = 0; i < 400; i++) zd_event_append(d, line, 1000 + (uint64_t) i);
    size_t n;
    t = read_file(p, &n, 0, NULL);
    CHECK(t && n <= 32768 && n >= 16384 - 256, "size %zu", n);
    CHECK(t[n - 1] == '\n' && strncmp(t, "1", 1) == 0 && strchr(t, '\n') - t == 203, "not cut at a line boundary");
    CHECK(strstr(t, "1399 xx") != NULL && strstr(t, "first") == NULL);
    free(t), free(p), free(d);
}

static void modules_status_text_is_sanitized(void) {
    struct zd_load_entry r[] = {{"modA", LOAD_LOADED}, {"bad\nmodule=x|loaded", LOAD_NO_ENTRY}, {"", LOAD_LOADED}};
    struct strv s = {0};
    struct strv z = {0};
    strv_push(&s, "crashy");
    strv_push(&z, "sleepy\nmodule=x|loaded");
    char *t = zd_modules_status_text("app", r, 3, &s, &z);
    CHECK(strcmp(t, "schema=1\nreporter=app\nmodule=modA|loaded\nmodule=badmodulexloaded|no_entry\nmodule=crashy|suspended\n"
                    "dormant.sleepymodulexloaded=1\n") == 0, "%s", t);
    free(t);
    strv_free(&s), strv_free(&z);
}

static void module_json_matches_the_old_serde_output(void) {
    struct sb b = {0};
    zd_module_json(&b, "LSPosed", "zygisk", "zygote", false);
    CHECK(strcmp(sb_str(&b), "{\"companion\":false,\"name\":\"LSPosed\",\"target\":\"zygote\",\"type\":\"zygisk\"}") == 0, "%s", sb_str(&b));
    sb_free(&b);
    zd_module_json(&b, "zn \"q\"\\x", "next", "name=zygote64, path=/system/bin/x", true);
    CHECK(strcmp(sb_str(&b), "{\"companion\":true,\"name\":\"zn \\\"q\\\"\\\\x\",\"target\":\"name=zygote64, path=/system/bin/x\",\"type\":\"next\"}") == 0, "%s", sb_str(&b));
    sb_free(&b);
    zd_json_str(&b, "a\nb\tc\x01" "d\x7f\xc3\xa9");
    CHECK(strcmp(sb_str(&b), "\"a\\nb\\tc\\u0001d\x7f\xc3\xa9\"") == 0, "%s", sb_str(&b));
    sb_free(&b);
}

// ------------------------------------------------------------------------------ pool

struct pctx {
    atomic_int done;
    pthread_barrier_t *gate;
    int sleep_ms;
};

static void h_nop(void *c, intptr_t j) { (void) c, (void) j; }
static void h_gate(void *c, intptr_t j) {
    (void) j;
    struct pctx *p = c;
    pthread_barrier_wait(p->gate);
    atomic_fetch_add(&p->done, 1);
}
static void h_sleep(void *c, intptr_t j) {
    (void) j;
    struct pctx *p = c;
    sleep_ms(p->sleep_ms);
    atomic_fetch_add(&p->done, 1);
}

struct wctx {
    struct zd_pool *p;
    size_t n;
    struct pctx *c;
    int done;
};
static bool workers_eq(void *x) { return zd_pool_workers(((struct wctx *) x)->p) == ((struct wctx *) x)->n; }
static bool done_eq(void *x) { return atomic_load(&((struct wctx *) x)->c->done) == ((struct wctx *) x)->done; }

static void starts_with_min_workers(void) {
    struct zd_pool *p = zd_pool_new("t", 2, 16, 8, 100, 0, NULL, h_nop, NULL);
    struct wctx w = {p, 2, NULL, 0};
    CHECK(wait_for(1000, workers_eq, &w));
}

static void grows_under_load_never_past_max_and_runs_every_job(void) {
    pthread_barrier_t gate;
    pthread_barrier_init(&gate, NULL, 9); // 8 jobs + this test
    struct pctx c = {.gate = &gate};
    struct zd_pool *p = zd_pool_new("t", 2, 8, 64, 200, 0, NULL, h_gate, &c);
    for (int i = 0; i < 8; i++) CHECK(zd_pool_submit(p, i));
    pthread_barrier_wait(&gate); // only reachable if 8 workers ran the 8 jobs concurrently
    struct wctx w = {p, 0, &c, 8};
    CHECK(wait_for(2000, done_eq, &w));
    CHECK(zd_pool_workers(p) <= 8);
    // More work than workers queues up and still completes.
    struct pctx m = {.sleep_ms = 5};
    struct zd_pool *q = zd_pool_new("t", 1, 3, 64, 200, 0, NULL, h_sleep, &m);
    for (int i = 0; i < 30; i++) CHECK(zd_pool_submit(q, i));
    struct wctx w2 = {q, 0, &m, 30};
    CHECK(wait_for(3000, done_eq, &w2));
    CHECK(zd_pool_workers(q) <= 3);
}

static void shrinks_back_to_min_after_idle(void) {
    pthread_barrier_t gate;
    pthread_barrier_init(&gate, NULL, 7);
    struct pctx c = {.gate = &gate};
    struct zd_pool *p = zd_pool_new("t", 2, 6, 64, 100, 0, NULL, h_gate, &c);
    for (int i = 0; i < 6; i++) CHECK(zd_pool_submit(p, i));
    pthread_barrier_wait(&gate);
    struct wctx w = {p, 6, NULL, 0};
    CHECK(wait_for(1000, workers_eq, &w), "grew to %zu", zd_pool_workers(p));
    w.n = 2;
    CHECK(wait_for(3000, workers_eq, &w), "shrank to %zu", zd_pool_workers(p));
    sleep_ms(400);
    CHECK(zd_pool_workers(p) == 2, "never below min");
}

static struct zd_pool *g_fq;
static bool fq_submit2(void *x) {
    (void) x;
    return zd_pool_submit(g_fq, 2);
}

static void full_queue_hands_the_job_back(void) {
    // Shared with the worker beyond this function (as the Arc in the Rust case): on the heap.
    pthread_barrier_t *gate = malloc(sizeof(*gate));
    pthread_barrier_init(gate, NULL, 2);
    struct pctx *c = calloc(1, sizeof(*c));
    c->gate = gate;
    g_fq = zd_pool_new("t", 1, 1, 1, 100, 0, NULL, h_gate, c);
    CHECK(zd_pool_submit(g_fq, 1)); // taken by the only worker, which blocks
    CHECK(wait_for(1000, fq_submit2, NULL));
    CHECK(!zd_pool_submit(g_fq, 3));
    pthread_barrier_wait(gate);
}

static atomic_int g_retired;
static void count_retire(void) { atomic_fetch_add(&g_retired, 1); }
static void h_format(void *c, intptr_t i) {
    struct pctx *p = c;
    // A 256 KiB stack is what the daemon gives its own workers; a job that formats and
    // allocates must run on it.
    struct sb b = {0};
    for (int n = 0; n < 2000; n++) sb_addf(&b, "%ld:%d;", (long) i, n);
    CHECK(b.len > 1000);
    sb_free(&b);
    char big[64 * 1024];
    snprintf(big, sizeof(big), "%ld", (long) i);
    pthread_barrier_wait(p->gate);
    atomic_fetch_add(&p->done, 1);
}
static bool retired_eq3(void *x) { (void) x; return atomic_load(&g_retired) == 3; }

static void small_stacks_run_jobs_and_retire_hook_fires_once_per_extra_worker(void) {
    pthread_barrier_t gate;
    pthread_barrier_init(&gate, NULL, 5);
    struct pctx c = {.gate = &gate};
    struct zd_pool *p = zd_pool_new("t", 1, 4, 64, 100, 256 * 1024, count_retire, h_format, &c);
    for (int i = 0; i < 4; i++) CHECK(zd_pool_submit(p, i));
    pthread_barrier_wait(&gate);
    struct wctx w = {p, 1, &c, 4};
    CHECK(wait_for(2000, done_eq, &w));
    // The three extra workers leave after the idle timeout; the minimum one stays and never
    // runs the hook.
    CHECK(wait_for(3000, workers_eq, &w));
    CHECK(wait_for(1000, retired_eq3, NULL));
    sleep_ms(300);
    CHECK(atomic_load(&g_retired) == 3);
}

// ------------------------------------------------------------------------------ mountinfo

static void parses_the_fields_the_daemon_uses(void) {
    const char *text =
            "22 1 0:21 / /proc rw,nosuid,nodev,noexec,relatime shared:5 - proc proc rw\n"
            "40 23 7:0 / /data/adb/modules rw,relatime shared:12 master:3 - ext4 /dev/block/loop0 rw,seclabel\n"
            "41 23 0:56 /adb/modules/a/system/bin /system/bin/x ro,relatime - overlay KSU ro\n"
            "42 23 0:57 / /mnt/none rw - tmpfs none rw\n"
            "43 23 0:58 / /mnt/empty rw unbindable - tmpfs  rw\n";
    struct zd_mount *v;
    size_t n;
    CHECK(zd_mountinfo_parse(text, strlen(text), &v, &n), "valid");
    CHECK(n == 5);
    CHECK(v[0].mnt_id == 22 && strcmp(v[0].root, "/") == 0 && strcmp(v[0].mount_point, "/proc") == 0 &&
          v[0].source && strcmp(v[0].source, "proc") == 0);
    CHECK(strcmp(v[1].mount_point, "/data/adb/modules") == 0);
    CHECK(v[1].source && strcmp(v[1].source, "/dev/block/loop0") == 0);
    CHECK(strcmp(v[2].root, "/adb/modules/a/system/bin") == 0);
    CHECK(v[2].source && strcmp(v[2].source, "KSU") == 0);
    CHECK(v[3].source == NULL, "\"none\" is no source");
    CHECK(v[4].source == NULL, "an empty source is no source");
    zd_mountinfo_free(v, n);
}

static void escaped_paths_are_decoded(void) {
    const char *t = "50 1 0:1 /a\\134b /mnt/a\\040b rw - tmpfs my\\011src rw\n"
                    "51 1 0:1 / /mnt/x\\9y\\04 rw - tmpfs tmpfs rw";
    struct zd_mount *v;
    size_t n;
    CHECK(zd_mountinfo_parse(t, strlen(t), &v, &n) && n == 2);
    CHECK(strcmp(v[0].mount_point, "/mnt/a b") == 0, "%s", v[0].mount_point);
    CHECK(strcmp(v[0].root, "/a\\b") == 0, "%s", v[0].root);
    CHECK(v[0].source && strcmp(v[0].source, "my\tsrc") == 0);
    CHECK(strcmp(v[1].mount_point, "/mnt/x\\9y\\04") == 0, "not an escape: kept as written");
    zd_mountinfo_free(v, n);
}

static void adb_overlays_are_flagged(void) {
    const char *t =
            "60 1 0:70 / /system/etc rw - overlay overlay rw,lowerdir=/system/etc:/data/adb/modules/m/system/etc\n"
            "61 1 0:71 / /vendor/lib rw - overlay overlay rw,lowerdir+=/data/adb/m,lowerdir+=/vendor/lib\n"
            "62 1 0:72 / /product rw - overlay overlay rw,lowerdir=/product,datadir+=/data/adb/x\n"
            "63 1 0:73 / /odm rw - overlay overlay rw,lowerdir=/odm,upperdir=/data/adbx/u,workdir=/data/w\n"
            "64 1 0:74 / /mnt/t rw - tmpfs tmpfs rw,lowerdir=/data/adb/m\n"
            "65 1 0:75 / /oem rw - overlayfs overlayfs ro,upperdir=/data/adb,workdir=/data/adb/w\n"
            "66 1 0:76 / /mnt/s rw - overlay overlay rw,lowerdir=/mnt/a\\040/data/adb/q";
    struct zd_mount *v;
    size_t n;
    CHECK(zd_mountinfo_parse(t, strlen(t), &v, &n) && n == 7);
    CHECK(v[0].adb_overlay, "a lowerdir layer under /data/adb");
    CHECK(v[1].adb_overlay, "lowerdir+");
    CHECK(v[2].adb_overlay, "datadir+");
    CHECK(!v[3].adb_overlay, "/data/adbx is not /data/adb");
    CHECK(!v[4].adb_overlay, "only overlay file systems");
    CHECK(v[5].adb_overlay, "overlayfs, /data/adb itself");
    CHECK(!v[6].adb_overlay, "a path that only contains /data/adb");
    zd_mountinfo_free(v, n);
}

bool zd_test_unmount_targets(const char *path, struct strv *out);

// NyaZygisk f719d85: every /data/adb path and every loop image mounted under /data/adb, for
// every root; deepest first; "/" and unrelated mounts stay.
static void unmount_covers_every_adb_path_and_loop_image(void) {
    char *d = tmpdir("umt"), p[512];
    snprintf(p, sizeof(p), "%s/mi", d);
    put(p, "20 1 8:1 / / rw - ext4 /dev/root rw\n"
           "30 20 7:5 / /data/adb/metamodule/mnt rw - ext4 /dev/block/loop5 rw\n"
           "31 20 7:5 /m/system/bin /system/bin/x rw - ext4 /dev/block/loop5 rw\n"
           "32 20 8:2 /adb/ksu/bin /system/bin/su rw - f2fs /dev/block/dm-9 rw\n"
           "33 20 8:2 /adb /mnt/adb rw - f2fs /dev/block/dm-9 rw\n"
           "34 20 8:2 /adbx /mnt/n rw - f2fs /dev/block/dm-9 rw\n"
           "35 20 7:6 / /mnt/other rw - ext4 /dev/block/loop6 rw\n"
           "36 20 0:9 / /data/adb/tmp rw - tmpfs tmpfs rw\n"
           "37 20 0:10 / /debug_ramdisk rw - tmpfs magisk rw\n");
    struct strv t = {0};
    CHECK(zd_test_unmount_targets(p, &t));
    const char *want[] = {"/debug_ramdisk", "/data/adb/tmp", "/mnt/adb", "/system/bin/su", "/system/bin/x",
                          "/data/adb/metamodule/mnt"};
    CHECK(t.n == 6, "got %zu", t.n);
    for (size_t i = 0; i < 6; i++) CHECK(strcmp(t.v[i], want[i]) == 0, "%zu: %s", i, t.v[i]);
    strv_free(&t);
    rm_rf(d);
    free(d);
}

static bool mi_ok(const char *t) {
    struct zd_mount *v;
    size_t n;
    if (!zd_mountinfo_parse(t, strlen(t), &v, &n)) return false;
    zd_mountinfo_free(v, n);
    return true;
}

static void a_malformed_line_fails_the_whole_read(void) {
    CHECK(!mi_ok("22 1 0:21 / /proc rw - proc proc rw\nbroken line\n"));
    CHECK(!mi_ok("x 1 0:21 / /proc rw - proc proc rw"), "mount id must be a number");
    CHECK(!mi_ok("22 1 0:21 / /proc rw shared:x - proc proc rw"), "tag values are numbers");
    CHECK(!mi_ok("22 1 0:21 / /proc rw shared:5 proc proc rw"), "the separator is required");
    CHECK(!mi_ok("22 1 0:21 / /proc rw - proc proc"), "super options are required");
    struct zd_mount *v;
    size_t n;
    CHECK(zd_mountinfo_parse("", 0, &v, &n) && n == 0);
    zd_mountinfo_free(v, n);
}

// ------------------------------------------------------------------------------ fdpass

// Descriptors of this test's own memfds open in this process.
static size_t open_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    size_t n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) != NULL) {
        char p[64], l[256];
        snprintf(p, sizeof(p), "/proc/self/fd/%s", e->d_name);
        ssize_t r = readlink(p, l, sizeof(l) - 1);
        if (r > 0) {
            l[r] = '\0';
            if (strncmp(l, "/memfd:kz-fdpass-test", 21) == 0) n++;
        }
    }
    if (d) closedir(d);
    return n;
}

static void pair(int ty, int sv[2]) { CHECK(socketpair(AF_UNIX, ty | SOCK_CLOEXEC, 0, sv) == 0); }

static void send_with_fds(int sock, const void *payload, size_t pn, const int *fds, size_t nfds) {
    struct iovec iov = {(void *) payload, pn};
    struct msghdr msg = {0};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    union {
        char buf[256];
        struct cmsghdr a;
    } u;
    memset(&u, 0, sizeof(u));
    if (nfds) {
        size_t len = nfds * sizeof(int);
        msg.msg_control = u.buf;
        msg.msg_controllen = CMSG_SPACE(len);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(len);
        memcpy(CMSG_DATA(c), fds, len);
    }
    CHECK(sendmsg(sock, &msg, MSG_NOSIGNAL) >= 0);
}

static int memfd(void) {
    int fd = memfd_create("kz-fdpass-test", MFD_CLOEXEC);
    CHECK(fd >= 0);
    return fd;
}

// One receive with `nfds` memfds attached: ok, cloexec, leaked fds.
static void one_case(int ty, const char *payload, size_t pn, size_t nfds, bool *ok, bool *cloexec, long *leaked) {
    int sv[2];
    pair(ty, sv);
    int fds[4];
    for (size_t i = 0; i < nfds; i++) fds[i] = memfd();
    send_with_fds(sv[1], payload, pn, fds, nfds);
    for (size_t i = 0; i < nfds; i++) close(fds[i]);
    long before = (long) open_fds();
    int r = zd_recv_fd_cloexec(sv[0]);
    *ok = r >= 0;
    *cloexec = r >= 0 && (fcntl(r, F_GETFD) & FD_CLOEXEC);
    if (r >= 0) close(r);
    *leaked = (long) open_fds() - before;
    close(sv[0]), close(sv[1]);
}

static void one_fd_stream_and_dgram(void) {
    int tys[] = {SOCK_STREAM, SOCK_DGRAM};
    for (int i = 0; i < 2; i++) {
        bool ok, ce;
        long lk;
        one_case(tys[i], "x", 1, 1, &ok, &ce, &lk);
        CHECK(ok && ce && lk == 0, "ty %d: ok=%d cloexec=%d leaked=%ld", tys[i], ok, ce, lk);
    }
}

static void extra_fds_are_closed(void) {
    for (size_t n = 2; n <= 3; n++) {
        bool ok, ce;
        long lk;
        one_case(SOCK_DGRAM, "x", 1, n, &ok, &ce, &lk);
        CHECK(!ok && lk == 0, "%zu fds: ok=%d leaked=%ld", n, ok, lk);
    }
}

static void no_fd_is_an_error_without_leak(void) {
    bool ok, ce;
    long lk;
    one_case(SOCK_DGRAM, "x", 1, 0, &ok, &ce, &lk);
    CHECK(!ok && lk == 0);
}

// A zero-length datagram can carry SCM_RIGHTS; it must not cost the root daemon a descriptor.
static void zero_byte_datagram_with_fd_does_not_leak(void) {
    bool ok, ce;
    long lk;
    one_case(SOCK_DGRAM, "", 0, 1, &ok, &ce, &lk);
    CHECK(!ok && lk == 0, "zero-byte datagram: ok=%d leaked=%ld", ok, lk);
    int sv[2];
    pair(SOCK_DGRAM, sv);
    size_t before = open_fds();
    for (int i = 0; i < 100; i++) {
        int fd = memfd();
        send_with_fds(sv[1], "", 0, &fd, 1);
        close(fd);
        int r = zd_recv_fd_cloexec(sv[0]);
        if (r >= 0) close(r);
    }
    size_t after = open_fds();
    close(sv[0]), close(sv[1]);
    CHECK(after == before, "100 zero-byte datagrams leaked %ld fds", (long) after - (long) before);
}

static void closed_stream_peer(void) {
    int sv[2];
    pair(SOCK_STREAM, sv);
    close(sv[1]);
    size_t before = open_fds();
    CHECK(zd_recv_fd_cloexec(sv[0]) < 0);
    CHECK(open_fds() == before);
    close(sv[0]);
}

// Contract over the daemon sources: every descriptor the daemon creates itself is CLOEXEC
// (companions are started with fork+exec and would inherit the listener and helper pipes).
static void daemon_creates_only_cloexec_sockets_and_pipes(void) {
    const char *dir = getenv("ZD_SRC");
    CHECK(dir != NULL, "ZD_SRC not set");
    DIR *d = opendir(dir);
    CHECK(d != NULL);
    struct sb bad = {0};
    struct dirent *e;
    size_t files = 0;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l < 3 || strcmp(e->d_name + l - 2, ".c") != 0) continue;
        files++;
        char *p = xasprintf("%s/%s", dir, e->d_name);
        size_t n;
        char *src = read_file(p, &n, 0, NULL);
        CHECK(src != NULL);
        const char *cur = src, *end = src + n, *line;
        size_t len;
        int ln = 0;
        while (next_line(&cur, end, &line, &len)) {
            ln++;
            char *code = xstrndup(line, len);
            char *cm = strstr(code, "//");
            if (cm) *cm = '\0';
            struct {
                const char *call, *need;
            } rules[] = {
                    {" socket(", "SOCK_CLOEXEC"}, {"(socket(", "SOCK_CLOEXEC"},
                    {"socketpair(", "SOCK_CLOEXEC"}, {"pipe2(", "O_CLOEXEC"},
                    {" open(", "O_CLOEXEC"}, {"(open(", "O_CLOEXEC"},
                    {"eventfd(", "EFD_CLOEXEC"}, {"inotify_init1(", "IN_CLOEXEC"},
                    {"memfd_create(", "MFD_CLOEXEC"}, {"accept4(", "SOCK_CLOEXEC"},
                    {"recvmsg(", "MSG_CMSG_CLOEXEC"},
            };
            for (size_t i = 0; i < sizeof(rules) / sizeof(*rules); i++)
                if (strstr(code, rules[i].call) && !strstr(code, rules[i].need))
                    sb_addf(&bad, "%s:%d: %s\n", e->d_name, ln, code);
            const char *never[] = {" pipe(", "(pipe(", " accept(", " dup(", "(dup(", "fopen(", "inotify_init()"};
            for (size_t i = 0; i < sizeof(never) / sizeof(*never); i++)
                if (strstr(code, never[i])) sb_addf(&bad, "%s:%d: %s\n", e->d_name, ln, code);
            free(code);
        }
        free(src);
        free(p);
    }
    closedir(d);
    CHECK(files >= 8, "only %zu sources in %s", files, dir);
    CHECK(bad.len == 0, "fds created without CLOEXEC:\n%s", sb_str(&bad));
}

// ------------------------------------------------------------------------------ 16 KB pages

// The companion's dlopen on a 16 KB page kernel: app compat is turned on only there, and only
// when the linker has the call (before Android 16 it has not).
static void appcompat_16kb_only_on_16kb_pages_and_only_if_the_linker_has_it(void) {
    CHECK(dlsym(RTLD_DEFAULT, "__loader_android_set_16kb_appcompat_mode") == NULL);
    CHECK(!zd_16kb_appcompat(16384), "no linker call: nothing to turn on");
    void *l = dlopen(getenv("ZD_LINKER16K"), RTLD_NOW | RTLD_GLOBAL);
    CHECK(l != NULL, "%s", dlerror());
    const int *last = dlsym(l, "linker16k_last");
    CHECK(last != NULL && *last == -1);
    CHECK(!zd_16kb_appcompat(4096) && *last == -1, "4 KB pages: not called");
    CHECK(!zd_16kb_appcompat(65536) && *last == -1, "64 KB pages: not called");
    CHECK(!zd_16kb_appcompat(-1) && *last == -1, "sysconf failure: not called");
    CHECK(zd_16kb_appcompat(16384) && *last == 1, "16 KB pages: turned on");
    dlclose(l);
}

// ------------------------------------------------------------------------------ zn_targets

static void supported_targets(void) {
    const char *z[] = {"name=zygote", "name=zygote64", "name=zygote32", "name=app_process64", "name=app_process32",
                       "path=/system/bin/app_process64", "path=/system/bin/app_process32", "path=/system/bin/app_process"};
    for (size_t i = 0; i < 8; i++) CHECK(zd_zn_classify(z[i], strlen(z[i])) == ZN_TARGET_ZYGOTE, "%s", z[i]);
    const char *h[] = {"name=hyos_spawner", "path=/system_ext/bin/hyos_spawner", "path=/system/bin/hyos_spawner"};
    for (size_t i = 0; i < 3; i++) CHECK(zd_zn_classify(h[i], strlen(h[i])) == ZN_TARGET_HYOS, "%s", h[i]);
}

static void native_and_init_targets_are_unsupported(void) {
    const char *u[] = {"path=/system/bin/surfaceflinger", "name=netd", "name=system_server", "name=init",
                       "path=/vendor/bin/hw/android.hardware.audio.service", "path=/system/bin/app_process64x",
                       "name=", "path=", "zygote", "/system/bin/app_process64"};
    for (size_t i = 0; i < 10; i++) CHECK(zd_zn_classify(u[i], strlen(u[i])) == ZN_TARGET_UNSUPPORTED, "%s", u[i]);
}

static void description_marks_unsupported_targets(void) {
    const char *content = "name=zygote companion lib/a.so\n\npath=/system/bin/surfaceflinger lib/b.so\nbogus\nname=hyos_spawner lib/c.so\n";
    struct strv un = {0};
    char *t = zd_zn_describe(content, strlen(content), &un);
    CHECK(strcmp(t, "name=zygote, path=/system/bin/surfaceflinger (unsupported: not a Zygote or hyos_spawner process; see zn_services), name=hyos_spawner") == 0, "%s", t);
    CHECK(un.n == 1 && strcmp(un.v[0], "path=/system/bin/surfaceflinger") == 0);
    free(t);
    strv_free(&un);
    // zn_services=1: native services are served, init never.
    const char *svc = "path=/system/bin/surfaceflinger lib/b.so\nname=init lib/d.so\nname=zygote lib/a.so\n";
    t = zd_zn_describe_ex(svc, strlen(svc), true, &un);
    CHECK(strcmp(t, "path=/system/bin/surfaceflinger (native service), name=init (unsupported: init), name=zygote") == 0, "%s", t);
    CHECK(un.n == 1 && strcmp(un.v[0], "name=init") == 0);
    free(t);
    strv_free(&un);
    CHECK(zd_zn_is_init_target("path=/system/bin/init", 21) && zd_zn_is_init_target("name=init", 9));
    CHECK(!zd_zn_is_init_target("name=initx", 10) && !zd_zn_is_init_target("name=netd", 9));
    t = zd_zn_describe("", 0, NULL);
    CHECK(strcmp(t, "unknown") == 0);
    free(t);
    t = zd_zn_describe("only_one_token\n", 15, NULL);
    CHECK(strcmp(t, "unknown") == 0);
    free(t);
}

const struct test_case tests_misc[] = {
        {"settings_tests::denylist_mode_values_and_default", denylist_mode_values_and_default},
        {"settings_tests::dmesg_log_off_by_default", dmesg_log_off_by_default},
        {"settings_tests::zygisk_only_off_by_default", zygisk_only_off_by_default},
        {"settings_tests::zn_services_off_by_default", zn_services_off_by_default},
        {"settings_tests::launch_status_median_p90", launch_status_median_p90},
        {"settings_tests::load_result_codes", load_result_codes},
        {"settings_tests::elf_dirty_kb_estimate", elf_dirty_kb_estimate},
        {"settings_tests::module_scope_rules", module_scope_rules},
        {"settings_tests::scope_skip_bits_cases", scope_skip_bits_cases},
        {"settings_tests::scope_skip_bits_match_read_modules", scope_skip_bits_match_read_modules},
        {"skip_map_tests::skip_lookup_asks_when_unsure", skip_lookup_asks_when_unsure},
        {"settings_tests::module_cost_ema_and_status", module_cost_ema_and_status},
        {"settings_tests::events_log_is_capped", events_log_is_capped},
        {"settings_tests::modules_status_text_is_sanitized", modules_status_text_is_sanitized},
        {"settings_tests::modules_status_text_names_the_reject_cause", modules_status_text_names_the_reject_cause},
        {"settings_tests::module_json_matches_the_old_serde_output", module_json_matches_the_old_serde_output},
        {"pool_tests::starts_with_min_workers", starts_with_min_workers},
        {"pool_tests::grows_under_load_never_past_max_and_runs_every_job", grows_under_load_never_past_max_and_runs_every_job},
        {"pool_tests::shrinks_back_to_min_after_idle", shrinks_back_to_min_after_idle},
        {"pool_tests::full_queue_hands_the_job_back", full_queue_hands_the_job_back},
        {"pool_tests::small_stacks_run_jobs_and_retire_hook_fires_once_per_extra_worker", small_stacks_run_jobs_and_retire_hook_fires_once_per_extra_worker},
        {"mountinfo_tests::parses_the_fields_the_daemon_uses", parses_the_fields_the_daemon_uses},
        {"mountinfo_tests::escaped_paths_are_decoded", escaped_paths_are_decoded},
        {"mountinfo_tests::adb_overlays_are_flagged", adb_overlays_are_flagged},
        {"mountinfo_tests::a_malformed_line_fails_the_whole_read", a_malformed_line_fails_the_whole_read},
        {"mountinfo_tests::unmount_covers_every_adb_path_and_loop_image", unmount_covers_every_adb_path_and_loop_image},
        {"fdpass_tests::one_fd_stream_and_dgram", one_fd_stream_and_dgram},
        {"fdpass_tests::extra_fds_are_closed", extra_fds_are_closed},
        {"fdpass_tests::no_fd_is_an_error_without_leak", no_fd_is_an_error_without_leak},
        {"fdpass_tests::zero_byte_datagram_with_fd_does_not_leak", zero_byte_datagram_with_fd_does_not_leak},
        {"fdpass_tests::closed_stream_peer", closed_stream_peer},
        {"fdpass_tests::daemon_creates_only_cloexec_sockets_and_pipes", daemon_creates_only_cloexec_sockets_and_pipes},
        {"companion_tests::appcompat_16kb_only_on_16kb_pages_and_only_if_the_linker_has_it", appcompat_16kb_only_on_16kb_pages_and_only_if_the_linker_has_it},
        {"zn_targets_tests::supported_targets", supported_targets},
        {"zn_targets_tests::native_and_init_targets_are_unsupported", native_and_init_targets_are_unsupported},
        {"zn_targets_tests::description_marks_unsupported_targets", description_marks_unsupported_targets},
        {NULL, NULL},
};
