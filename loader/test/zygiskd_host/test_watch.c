// tests.rs: the config watcher, the transactional exclusion store and the cache ordering
// (B11 matrix). Real Linux inotify on temporary directories; the only synthetic input is the
// IN_Q_OVERFLOW record, fed through the same parser as kernel events.
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>

#include "test.h"
#include "zd.h"

static const char LIST[] =
        "com.example.alpha 10001 0 /data/user/0/a default 3003\n"
        "com.example.beta 10002 0 /data/user/0/b default 3003\n"
        "com.shared.one 10050 0 /data/user/0/s1 default 3003\n"
        "com.shared.two 10050 0 /data/user/0/s2 default 3003\n"
        "android 1000 0 /data/system platform 3003\n";

struct env {
    char *t, *dir, *cfg, *list;
};

static struct env env(const char *tag) {
    struct env e;
    e.t = tmpdir(tag);
    e.dir = xasprintf("%s/work", e.t);
    mkdirs(e.dir);
    e.list = xasprintf("%s/packages.list", e.t);
    put(e.list, LIST);
    e.cfg = xasprintf("%s/config.prop", e.dir);
    return e;
}

static void env_free(struct env *e) {
    rm_rf(e->t);
    free(e->t), free(e->dir), free(e->cfg), free(e->list);
}

// What the WebUI does: write config.prop.tmp, then rename it over config.prop.
static void save_atomic(const char *cfg, const char *text) {
    char *tmp = xasprintf("%s.tmp", cfg);
    put(tmp, text);
    CHECK(rename(tmp, cfg) == 0);
    free(tmp);
}

struct result {
    int trig;
    struct zd_rc rc;
};

struct running {
    struct zd_store *store;
    struct zd_watch_status status;
    pthread_mutex_t lock;
    struct result results[256];
    size_t nresults;
    atomic_bool failed;
    struct zd_watcher *watcher;
    void (*on_initial)(struct running *);
    const char *cfg;
};

static size_t batches(struct running *r) {
    pthread_mutex_lock(&r->lock);
    size_t n = r->nresults;
    pthread_mutex_unlock(&r->lock);
    return n;
}

static struct result last(struct running *r) {
    pthread_mutex_lock(&r->lock);
    struct result x = r->nresults ? r->results[r->nresults - 1] : (struct result){-1, {255, 0}};
    pthread_mutex_unlock(&r->lock);
    return x;
}

struct wb {
    struct running *r;
    size_t n;
};
static bool wb_f(void *p) { return batches(((struct wb *) p)->r) >= ((struct wb *) p)->n; }
static bool wait_batches(struct running *r, size_t n, int ms) {
    struct wb w = {r, n};
    return wait_for(ms, wb_f, &w);
}

static void on_batch(void *ctx, int t) {
    struct running *r = ctx;
    struct zd_rc rc = zd_store_reconcile(r->store);
    if (t == TRIG_INITIAL && r->on_initial) r->on_initial(r);
    pthread_mutex_lock(&r->lock);
    if (r->nresults < 256) r->results[r->nresults++] = (struct result){t, rc};
    pthread_mutex_unlock(&r->lock);
}

static void on_failure(void *ctx) {
    struct running *r = ctx;
    zd_store_set_degraded(r->store, true);
    atomic_store(&r->failed, true);
}

static struct running *start_with(struct env *e, zd_inotify_init_fn init,
                                  void (*on_initial)(struct running *)) {
    struct running *r = calloc(1, sizeof(*r));
    r->store = zd_store_new(e->cfg, e->list);
    pthread_mutex_init(&r->lock, NULL);
    r->on_initial = on_initial;
    r->cfg = e->cfg;
    struct zd_watch_hooks h = {on_batch, on_failure, r};
    r->watcher = zd_watch_spawn(e->cfg, e->list, NULL, &h, &r->status, init);
    return r;
}

static struct running *start(struct env *e) { return start_with(e, zd_inotify_init, NULL); }

static bool stop(struct running *r) {
    bool ok = zd_watch_stop_and_join(r->watcher, 2000);
    r->watcher = NULL;
    return ok;
}

static void finish(struct running *r) {
    if (r->watcher) CHECK(stop(r));
    zd_store_free(r->store);
    free(r);
}

static bool rc_is(struct zd_rc a, int kind, int err) {
    return a.kind == kind && (kind != RC_ERROR || a.err == err);
}

static uint64_t ld(_Atomic uint64_t *v) { return atomic_load(v); }

// ------------------------------------------------------------------------------ parse contract

static void parse_contract(void) {
    struct zd_excl_config c;
    const char *t = "# comment\r\nexclude_apps=com.a, com.b ,,\r\nexclude_unmount=0\r\ncustom_linker=1\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_NONE);
    CHECK(c.pkgs.n == 2);
    CHECK(!c.unmount);
    zd_excl_config_free(&c);
    CHECK(zd_parse_config("", 0, &c) == LE_NONE && c.unmount, "absent key keeps exclude_unmount=1");
    t = "exclude_apps=\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_NONE && c.pkgs.n == 0);
    // duplicates: the last line wins (as before)
    t = "exclude_apps=com.a\nexclude_apps=com.b\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_NONE && c.pkgs.n == 1);
    zd_excl_config_free(&c);
    t = "exclude_apps=com.a\nexclude_ap";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_MALFORMED, "a cut-off line");
    CHECK(zd_parse_config("=x\n", 3, &c) == LE_MALFORMED);
    t = "exclude_unmount=yes\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_BAD_VALUE);
    t = "exclude_apps=com.a;rm -rf /\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_BAD_PACKAGE);
    t = "exclude_apps=$(id)\n";
    CHECK(zd_parse_config(t, strlen(t), &c) == LE_BAD_PACKAGE);
    CHECK(zd_parse_config("exclude_apps=com.a\0\n", 20, &c) == LE_NUL);
    CHECK(zd_parse_config("a=\xff\xfe", 4, &c) == LE_NOT_UTF8);
    char *big = malloc(ZD_MAX_CONFIG_BYTES + 1);
    memset(big, '#', ZD_MAX_CONFIG_BYTES + 1);
    CHECK(zd_parse_config(big, ZD_MAX_CONFIG_BYTES + 1, &c) == LE_TOO_LARGE);
    free(big);
}

// ------------------------------------------------------------------------------ B11 matrix

// B11-1: An existing config is loaded once, correctly.
static void b11_01_initial_load_once(void) {
    struct env e = env("b1");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    sleep_ms(400);
    CHECK(batches(r) == 1 && r->results[0].trig == TRIG_INITIAL &&
          rc_is(r->results[0].rc, RC_INITIAL, 0));
    CHECK(zd_store_lookup(r->store, 10001).unmount == 1);
    CHECK(zd_store_stats(r->store).reload_total == 1);
    CHECK(atomic_load(&r->status.mode) == WM_INOTIFY);
    CHECK(atomic_load(&r->status.watch_state) == WS_ACTIVE);
    finish(r);
    env_free(&e);
}

// B11-2: A direct write ends with IN_CLOSE_WRITE and is applied.
static void b11_02_direct_write(void) {
    struct env e = env("b2");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    put(e.cfg, "exclude_apps=com.example.beta\n");
    CHECK(wait_batches(r, 2, 2000));
    CHECK(rc_is(last(r).rc, RC_APPLIED, 0));
    CHECK(zd_store_lookup(r->store, 10002).unmount == 1);
    finish(r);
    env_free(&e);
}

// B11-3: The WebUI's .tmp + rename is applied, and the watch survives repeated saves.
static void b11_03_atomic_rename_keeps_watch(void) {
    struct env e = env("b3");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    const char *pk[] = {"com.example.alpha", "com.example.beta", "com.example.alpha"};
    for (int i = 0; i < 3; i++) {
        char t[64];
        snprintf(t, sizeof(t), "exclude_apps=%s\n", pk[i]);
        save_atomic(e.cfg, t);
        CHECK(wait_batches(r, 2 + (size_t) i, 2000), "save %d not seen", i);
        CHECK(rc_is(last(r).rc, RC_APPLIED, 0));
    }
    CHECK(zd_store_lookup(r->store, 10001).unmount == 1);
    CHECK(zd_store_lookup(r->store, 10002).unmount == -1);
    finish(r);
    env_free(&e);
}

// B11-4: A burst of saves is coalesced into a bounded number of reconciles; the last wins.
static void b11_04_burst_coalesced(void) {
    struct env e = env("b4");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    for (int i = 0; i < 60; i++) {
        char t[96];
        snprintf(t, sizeof(t), "exclude_apps=%s\nexclude_unmount=%d\n",
                 i % 2 == 0 ? "com.example.alpha" : "com.example.beta", i % 2);
        save_atomic(e.cfg, t);
    }
    save_atomic(e.cfg, "exclude_apps=com.example.beta\nexclude_unmount=0\n");
    sleep_ms(ZD_MAX_DELAY_MS + 600);
    size_t n = batches(r) - 1;
    CHECK(n >= 1 && n <= 3, "61 saves -> %zu reconciles", n);
    CHECK(zd_store_lookup(r->store, 10002).unmount == 0, "the final state did not win");
    CHECK(zd_store_lookup(r->store, 10001).unmount == -1);
    CHECK(ld(&r->status.coalesced_events_total) >= 61);
    finish(r);
    env_free(&e);
}

// B11-5: The same content written again changes neither the generation nor the cache.
static void b11_05_same_content_unchanged(void) {
    struct env e = env("b5");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint64_t g = zd_store_generation(r->store);
    save_atomic(e.cfg, "# reordered, same meaning\nexclude_apps= com.example.alpha \n");
    CHECK(wait_batches(r, 2, 2000));
    CHECK(rc_is(last(r).rc, RC_UNCHANGED, 0));
    CHECK(zd_store_generation(r->store) == g);
    finish(r);
    env_free(&e);
}

static bool ws_ancestor(void *p) { return atomic_load(&((struct running *) p)->status.watch_state) == WS_ANCESTOR; }
static bool ws_active(void *p) { return atomic_load(&((struct running *) p)->status.watch_state) == WS_ACTIVE; }
static bool alpha_none(void *p) { return zd_store_lookup(((struct running *) p)->store, 10001).unmount == -1; }
static bool alpha_on(void *p) { return zd_store_lookup(((struct running *) p)->store, 10001).unmount == 1; }
static bool beta_on(void *p) { return zd_store_lookup(((struct running *) p)->store, 10002).unmount == 1; }

// B11-6: Delete -> recreate of the file, and of the watched directory, without polling.
static void b11_06_delete_recreate_file_and_dir(void) {
    struct env e = env("b6");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    CHECK(unlink(e.cfg) == 0);
    CHECK(wait_batches(r, 2, 2000));
    CHECK(rc_is(last(r).rc, RC_APPLIED, 0), "intentional delete = defaults");
    CHECK(zd_store_lookup(r->store, 10001).unmount == -1);
    save_atomic(e.cfg, "exclude_apps=com.example.alpha\n");
    CHECK(wait_batches(r, 3, 2000));
    CHECK(zd_store_lookup(r->store, 10001).unmount == 1);

    // The whole directory goes away: the nearest ancestor is watched for it.
    rm_rf(e.dir);
    CHECK(wait_for(2000, ws_ancestor, r));
    CHECK(wait_for(2000, alpha_none, r));
    // Let the batch for the delete finish (its quiet period is a bounded, event-started wait).
    sleep_ms(ZD_MAX_DELAY_MS + 200);
    uint64_t wake = ld(&r->status.wakeups_total);
    sleep_ms(1500);
    CHECK(ld(&r->status.wakeups_total) == wake, "woke up while the directory is gone (polling)");
    mkdirs(e.dir);
    CHECK(wait_for(2000, ws_active, r), "directory came back, watch not re-established");
    save_atomic(e.cfg, "exclude_apps=com.example.beta\n");
    CHECK(wait_for(2000, beta_on, r));
    CHECK(ld(&r->status.rewatch_total) >= 2);
    finish(r);
    env_free(&e);
}

// B11-7 + 8: Malformed, partial, invalid UTF-8 and oversized files keep the last good list
// (no generation change), and a later valid file is applied.
static void b11_07_08_errors_keep_lkg_then_recover(void) {
    struct env e = env("b7");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint64_t g = zd_store_generation(r->store);
    size_t n = 1;
    char *big = malloc(ZD_MAX_CONFIG_BYTES + 10);
    memset(big, '#', ZD_MAX_CONFIG_BYTES + 10);
    struct {
        const char *b;
        size_t n;
        int code;
    } bad[] = {
            {"exclude_apps=com.example.beta\nexclude_unm", 41, LE_MALFORMED},
            {"a=\xc3\x28", 4, LE_NOT_UTF8},
            {"exclude_unmount=2\n", 18, LE_BAD_VALUE},
            {"exclude_apps=com.x\0\n", 20, LE_NUL},
            {big, ZD_MAX_CONFIG_BYTES + 10, LE_TOO_LARGE},
    };
    char *tmp = xasprintf("%s.tmp", e.cfg);
    for (size_t i = 0; i < 5; i++) {
        put_n(tmp, bad[i].b, bad[i].n);
        CHECK(rename(tmp, e.cfg) == 0);
        n++;
        CHECK(wait_batches(r, n, 2000));
        CHECK(rc_is(last(r).rc, RC_ERROR, bad[i].code), "case %zu", i);
        CHECK(zd_store_generation(r->store) == g, "an error moved the generation");
        CHECK(zd_store_lookup(r->store, 10001).unmount == 1, "last-known-good lost on %zu", i);
        CHECK(zd_store_stats(r->store).last_error == bad[i].code);
    }
    free(tmp);
    free(big);
    save_atomic(e.cfg, "exclude_apps=com.example.beta\n");
    n++;
    CHECK(wait_batches(r, n, 2000));
    CHECK(rc_is(last(r).rc, RC_APPLIED, 0));
    CHECK(zd_store_lookup(r->store, 10002).unmount == 1);
    CHECK(zd_store_lookup(r->store, 10001).unmount == -1);
    finish(r);
    env_free(&e);
}

// B11-9: A valid empty list is a deliberate clear: applied, generation up.
static void b11_09_valid_empty_list_applies(void) {
    struct env e = env("b9");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint64_t g = zd_store_generation(r->store);
    save_atomic(e.cfg, "exclude_apps=\n");
    CHECK(wait_batches(r, 2, 2000));
    CHECK(rc_is(last(r).rc, RC_APPLIED, 0));
    CHECK(zd_store_generation(r->store) > g);
    CHECK(zd_store_lookup(r->store, 10001).unmount == -1);
    finish(r);
    env_free(&e);
}

static size_t overflow_record(uint8_t *buf) {
    struct inotify_event ev = {.wd = -1, .mask = IN_Q_OVERFLOW, .cookie = 0, .len = 0};
    memcpy(buf, &ev, sizeof(ev));
    return sizeof(ev);
}

// B11-10: IN_Q_OVERFLOW: counted, watches rebuilt, full reconcile, then idle again.
static void b11_10_overflow_full_reconcile_no_busy_loop(void) {
    struct env e = env("b10");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint8_t rec[64];
    zd_watch_inject(r->watcher, rec, overflow_record(rec));
    CHECK(wait_batches(r, 2, 2000));
    CHECK(last(r).trig == TRIG_FULL);
    CHECK(ld(&r->status.overflow_total) == 1);
    CHECK(atomic_load(&r->status.watch_state) == WS_ACTIVE);
    uint64_t w = ld(&r->status.wakeups_total);
    sleep_ms(1000);
    CHECK(ld(&r->status.wakeups_total) == w, "woke up after the overflow was handled");
    save_atomic(e.cfg, "exclude_apps=com.example.alpha\n");
    CHECK(wait_batches(r, 3, 2000), "events lost after the rebuild");
    finish(r);
    env_free(&e);
}

// B11-11: Other files in the directory never trigger a reload.
static void b11_11_unrelated_files_ignored(void) {
    struct env e = env("b11");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    char *ws = xasprintf("%s/watcher.status", e.dir), *wso = xasprintf("%s/watcher.status.old", e.dir);
    char *tmp = xasprintf("%s/config.prop.tmp", e.dir), *mp = xasprintf("%s/module.prop", e.dir);
    char *sp = xasprintf("%s/spoof.prop", e.dir);
    put(ws, "x=1\n");
    CHECK(rename(ws, wso) == 0);
    put(tmp, "exclude_apps=com.example.alpha\n");
    put(mp, "id=krizygisk\n");
    put(sp, "ro.debuggable=0\n");
    CHECK(unlink(mp) == 0);
    sleep_ms(600);
    CHECK(batches(r) == 1, "an unrelated file triggered a reload");
    CHECK(ld(&r->status.ignored_events_total) >= 5);
    CHECK(zd_store_stats(r->store).reload_total == 1);
    free(ws), free(wso), free(tmp), free(mp), free(sp);
    finish(r);
    env_free(&e);
}

static void noop_handler(int s) { (void) s; }
static bool interrupted(void *p) { return ld(&((struct running *) p)->status.interrupted_total) >= 1; }

// B11-12: EINTR in poll and a transient read error do not end the thread or spin.
static void b11_12_eintr_and_transient_read_error(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = noop_handler;
    sa.sa_flags = 0; // no SA_RESTART: poll() returns EINTR
    sigaction(SIGUSR2, &sa, NULL);
    struct env e = env("b12");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    pthread_t tid = zd_watch_pthread(r->watcher);
    for (int i = 0; i < 5; i++) {
        pthread_kill(tid, SIGUSR2);
        sleep_ms(30);
    }
    CHECK(wait_for(1000, interrupted, r));
    // A transient read error: config.prop is (briefly) a directory.
    CHECK(unlink(e.cfg) == 0);
    CHECK(wait_batches(r, 2, 2000));
    char *x = xasprintf("%s/x", e.dir);
    CHECK(mkdir(x, 0755) == 0);
    CHECK(rename(x, e.cfg) == 0);
    CHECK(wait_batches(r, 3, 2000));
    CHECK(rc_is(last(r).rc, RC_ERROR, LE_IO));
    CHECK(rmdir(e.cfg) == 0);
    CHECK(wait_batches(r, 4, 2000));
    save_atomic(e.cfg, "exclude_apps=com.example.beta\n");
    CHECK(wait_batches(r, 5, 2000));
    CHECK(zd_store_lookup(r->store, 10002).unmount == 1);
    CHECK(atomic_load(&r->status.mode) == WM_INOTIFY, "thread ended");
    CHECK(!atomic_load(&r->failed));
    free(x);
    finish(r);
    env_free(&e);
}

static int failing_init(void) {
    errno = EMFILE;
    return -1;
}

struct cachectx {
    struct zd_store *store;
    bool allowed;
    pthread_mutex_t lock;
    int64_t uid[8];
    int8_t val[8];
    size_t n;
    uint32_t ins_uid;
    int8_t ins_val;
};

static uint64_t cc_current(void *p) { return zd_store_generation(((struct cachectx *) p)->store); }
static bool cc_allowed(void *p) { return ((struct cachectx *) p)->allowed; }
static void cc_put(struct cachectx *c, uint32_t uid, int8_t v) {
    for (size_t i = 0; i < c->n; i++)
        if (c->uid[i] == uid) {
            c->val[i] = v;
            return;
        }
    c->uid[c->n] = uid;
    c->val[c->n++] = v;
}
static void cc_insert(void *p) {
    struct cachectx *c = p;
    cc_put(c, c->ins_uid, c->ins_val);
}
static void cc_clear(void *p) { ((struct cachectx *) p)->n = 0; }
static bool cc_get(struct cachectx *c, uint32_t uid, int8_t *v) {
    for (size_t i = 0; i < c->n; i++)
        if (c->uid[i] == uid) {
            *v = c->val[i];
            return true;
        }
    return false;
}

// B11-13: inotify unavailable: degraded mode - no thread, per-request reads, no cache.
static void b11_13_init_failure_degraded(void) {
    struct env e = env("b13");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start_with(&e, failing_init, NULL);
    CHECK(r->watcher == NULL, "a thread started without inotify");
    CHECK(atomic_load(&r->failed));
    CHECK(zd_store_degraded(r->store));
    CHECK(atomic_load(&r->status.mode) == WM_DEGRADED);
    CHECK(zd_watch_last_error(&r->status) && strcmp(zd_watch_last_error(&r->status), "inotify_init") == 0);
    CHECK(zd_store_lookup(r->store, 10001).unmount == 1);
    // A change is seen by the very next lookup, with no watcher at all.
    save_atomic(e.cfg, "exclude_apps=com.example.beta\n");
    struct zd_lookup lk = zd_store_lookup(r->store, 10002);
    CHECK(lk.unmount == 1);
    CHECK(zd_rc_changed(lk.result));
    // The cache refuses entries while the watcher is not running.
    struct cachectx c = {.store = r->store, .allowed = false, .ins_uid = 10002, .ins_val = 1};
    pthread_mutex_init(&c.lock, NULL);
    CHECK(!zd_cache_insert_if_current(&c.lock, lk.generation, cc_current, cc_allowed, cc_insert, &c));
    CHECK(c.n == 0);
    finish(r);
    env_free(&e);
}

// B11-14: stop() wakes the blocked poll and the thread joins within the bound.
static void b11_14_stop_wakes_and_joins(void) {
    struct env e = env("b14");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    sleep_ms(200); // blocked in poll(-1) now
    uint64_t t = mono_ns();
    CHECK(stop(r), "did not join");
    CHECK(mono_ns() - t < 500000000ull, "join took %llu ms", (unsigned long long) ((mono_ns() - t) / 1000000));
    CHECK(atomic_load(&r->status.mode) == WM_STOPPED);
    finish(r);
    env_free(&e);
}

// B11-15: The cache race, step by step: an answer computed from the old list must not land in
// the cache after the new list was published and the cache cleared.
struct race {
    struct cachectx *c;
    bool guarded;
    pthread_barrier_t computed, published;
    bool inserted;
};

static void *race_worker(void *p) {
    struct race *x = p;
    struct zd_lookup lk = zd_store_lookup(x->c->store, 10001); // from the list excluding alpha
    pthread_barrier_wait(&x->computed);
    pthread_barrier_wait(&x->published); // the reload happens here
    if (x->guarded) {
        x->c->ins_uid = 10001;
        x->c->ins_val = lk.unmount;
        x->inserted = zd_cache_insert_if_current(&x->c->lock, lk.generation, cc_current, cc_allowed,
                                                 cc_insert, x->c);
    } else {
        pthread_mutex_lock(&x->c->lock);
        cc_put(x->c, 10001, lk.unmount);
        pthread_mutex_unlock(&x->c->lock);
        x->inserted = true;
    }
    return NULL;
}

static void b11_15_cache_race_deterministic(void) {
    struct env e = env("b15");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct zd_store *store = zd_store_new(e.cfg, e.list);
    CHECK(rc_is(zd_store_reconcile(store), RC_INITIAL, 0));
    struct cachectx c = {.store = store, .allowed = true};
    pthread_mutex_init(&c.lock, NULL);
    for (int guarded = 1; guarded >= 0; guarded--) {
        c.n = 0;
        save_atomic(e.cfg, "exclude_apps=com.example.alpha\n");
        zd_store_reconcile(store);
        struct race x = {.c = &c, .guarded = guarded};
        pthread_barrier_init(&x.computed, NULL, 2);
        pthread_barrier_init(&x.published, NULL, 2);
        pthread_t t;
        pthread_create(&t, NULL, race_worker, &x);
        pthread_barrier_wait(&x.computed);
        save_atomic(e.cfg, "exclude_apps=\n");
        CHECK(rc_is(zd_store_reconcile(store), RC_APPLIED, 0));
        zd_cache_invalidate(&c.lock, cc_clear, &c);
        pthread_barrier_wait(&x.published);
        pthread_join(t, NULL);
        int8_t v = 0;
        bool stale = cc_get(&c, 10001, &v) && v == 1;
        if (guarded) CHECK(!x.inserted && !stale, "guarded store left a stale answer");
        else CHECK(stale, "the unguarded protocol should show the stale answer (the bug this guards)");
    }
    zd_store_free(store);
    env_free(&e);
}

// 15b. Stress: lookups and reloads in parallel; after the last reload no cached answer may
// disagree with the published list.
struct stress {
    struct cachectx *c;
    atomic_bool stop;
    atomic_ulong inserts;
};

struct ins {
    struct cachectx *c;
    uint32_t uid;
    int8_t v;
};
static uint64_t ins_current(void *p) { return zd_store_generation(((struct ins *) p)->c->store); }
static bool ins_allowed(void *p) { (void) p; return true; }
static void ins_do(void *p) {
    struct ins *i = p;
    cc_put(i->c, i->uid, i->v);
}

static void *stress_worker(void *p) {
    struct stress *s = p;
    while (!atomic_load(&s->stop)) {
        for (uint32_t uid = 10001; uid <= 10002; uid++) {
            struct zd_lookup lk = zd_store_lookup(s->c->store, uid);
            struct ins i = {s->c, uid, lk.unmount};
            if (zd_cache_insert_if_current(&s->c->lock, lk.generation, ins_current, ins_allowed, ins_do, &i))
                atomic_fetch_add(&s->inserts, 1);
        }
    }
    return NULL;
}

static void b11_15b_cache_race_stress(void) {
    struct env e = env("b15b");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct zd_store *store = zd_store_new(e.cfg, e.list);
    zd_store_reconcile(store);
    struct cachectx c = {.store = store, .allowed = true};
    pthread_mutex_init(&c.lock, NULL);
    struct stress s = {.c = &c};
    pthread_t w[4];
    for (int i = 0; i < 4; i++) pthread_create(&w[i], NULL, stress_worker, &s);
    const int rounds = 400;
    for (int i = 0; i < rounds; i++) {
        save_atomic(e.cfg, i % 2 == 0 ? "exclude_apps=com.example.beta\n" : "exclude_apps=com.example.alpha\n");
        if (zd_rc_changed(zd_store_reconcile(store))) zd_cache_invalidate(&c.lock, cc_clear, &c);
    }
    atomic_store(&s.stop, true);
    for (int i = 0; i < 4; i++) pthread_join(w[i], NULL);
    for (size_t i = 0; i < c.n; i++)
        CHECK(c.val[i] == zd_store_lookup(store, (uint32_t) c.uid[i]).unmount,
              "stale cached answer for %lld after %d reloads", (long long) c.uid[i], rounds);
    CHECK(atomic_load(&s.inserts) > 0);
    fprintf(stderr, "cache stress: %d reloads, %lu guarded inserts\n", rounds, atomic_load(&s.inserts));
    zd_store_free(store);
    env_free(&e);
}

// B11-16: packages.list: lazy reload on change, the shared-uid all-or-none rule, system uids.
static void b11_16_packages_list_and_shared_uid(void) {
    struct env e = env("b16");
    put(e.cfg, "exclude_apps=com.shared.one,android\n");
    struct zd_store *store = zd_store_new(e.cfg, e.list);
    CHECK(zd_store_lookup(store, 10050).unmount == -1, "one of two shared-uid packages excluded the uid");
    CHECK(zd_store_lookup(store, 1000).unmount == -1, "a system uid matched");
    put(e.cfg, "exclude_apps=com.shared.one,com.shared.two\n");
    CHECK(zd_store_lookup(store, 10050).unmount == 1, "lazy config reload");
    // A new package joins the shared uid (packages.list is not watched): the lazy check sees it.
    char *l = xasprintf("%scom.shared.three 10050 0 /data/user/0/s3 default 3003\n", LIST);
    put(e.list, l);
    free(l);
    struct zd_lookup lk = zd_store_lookup(store, 10050);
    CHECK(lk.unmount == -1, "packages.list change not picked up");
    CHECK(zd_rc_changed(lk.result));
    // packages.list unreadable while a list is configured: keep the last good answer.
    CHECK(unlink(e.list) == 0);
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    CHECK(rc_is(zd_store_reconcile(store), RC_ERROR, LE_PACKAGES_LIST));
    CHECK(zd_store_lookup(store, 10050).unmount == -1);
    zd_store_free(store);
    env_free(&e);
}

// B11-17: The status snapshot has counts and codes only - no package name, value or path.
static void b11_17_status_sanitized(void) {
    struct env e = env("b17");
    put(e.cfg, "exclude_apps=com.example.alpha\nexclude_unmount=0\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    save_atomic(e.cfg, "exclude_apps=com.secret.bank\nexclude_unmount=2\n");
    CHECK(wait_batches(r, 2, 2000));
    struct zd_excl_stats st = zd_store_stats(r->store);
    char *text = zd_watch_render_status(&r->status, &st, zd_store_generation(r->store));
    const char *keys[] = {"watcher_mode=inotify", "watcher_watch_state=active", "reload_total=2",
                          "reload_success=1", "reload_error=1", "reload_unchanged=0",
                          "coalesced_events_total=", "overflow_total=0", "rewatch_total=0", "\nwakeups=", "\nignored=",
                          "last_result=error", "last_error=bad_value", "last_reload_monotonic_ms=",
                          "generation=1"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++)
        CHECK(strstr(text, keys[i]) != NULL, "missing %s in\n%s", keys[i], text);
    const char *leaks[] = {"com.", "secret", "alpha", "exclude_", "/", "packages"};
    for (size_t i = 0; i < sizeof(leaks) / sizeof(*leaks); i++)
        CHECK(strstr(text, leaks[i]) == NULL, "status leaks %s:\n%s", leaks[i], text);
    free(text);
    finish(r);
    env_free(&e);
}

// B11-18: Healthy idle: 65 s with no reload, no status tick and no timed wakeup at all.
static void b11_18_idle_65s_no_wakeups(void) {
    struct env e = env("b18");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    sleep_ms(300);
    uint64_t w0 = ld(&r->status.wakeups_total), t0 = zd_store_stats(r->store).reload_total;
    size_t b0 = batches(r);
    sleep_ms(65000);
    uint64_t w1 = ld(&r->status.wakeups_total), t1 = zd_store_stats(r->store).reload_total;
    size_t b1 = batches(r);
    fprintf(stderr, "idle 65 s: wakeups %llu -> %llu, batches %zu -> %zu, reloads %llu -> %llu\n",
            (unsigned long long) w0, (unsigned long long) w1, b0, b1, (unsigned long long) t0,
            (unsigned long long) t1);
    CHECK(w0 == w1 && b0 == b1 && t0 == t1);
    finish(r);
    env_free(&e);
}

// B11-19: A change right after the watch was registered and the first read was taken is not
// lost: it is queued, and a second reconcile publishes it.
static void save_beta(struct running *r) { save_atomic(r->cfg, "exclude_apps=com.example.beta\n"); }

static void b11_19_change_after_registration_not_lost(void) {
    struct env e = env("b19");
    put(e.cfg, "exclude_apps=com.example.alpha\n");
    struct running *r = start_with(&e, zd_inotify_init, save_beta);
    CHECK(wait_batches(r, 2, 2000), "the change between the first read and the loop was lost");
    CHECK(r->results[0].trig == TRIG_INITIAL && rc_is(r->results[0].rc, RC_INITIAL, 0));
    CHECK(rc_is(last(r).rc, RC_APPLIED, 0));
    CHECK(zd_store_lookup(r->store, 10002).unmount == 1);
    CHECK(zd_store_lookup(r->store, 10001).unmount == -1);
    finish(r);
    env_free(&e);
}

// The parent directory missing at start: the ancestor is watched, then the directory and the
// file appear and are picked up without a timer.
static void b11_06b_dir_missing_at_start(void) {
    struct env e = env("b6b");
    rm_rf(e.dir);
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    CHECK(atomic_load(&r->status.watch_state) == WS_ANCESTOR);
    mkdirs(e.dir);
    CHECK(wait_for(2000, ws_active, r));
    save_atomic(e.cfg, "exclude_apps=com.example.alpha\n");
    CHECK(wait_for(2000, alpha_on, r));
    finish(r);
    env_free(&e);
}

static size_t rec(uint8_t *b, int wd, uint32_t mask, const char *name, size_t padded) {
    struct inotify_event ev = {.wd = wd, .mask = mask, .cookie = 0, .len = (uint32_t) padded};
    memcpy(b, &ev, sizeof(ev));
    memset(b + sizeof(ev), 0, padded);
    if (name) memcpy(b + sizeof(ev), name, strlen(name));
    return sizeof(ev) + padded;
}

// The parser on hostile buffers: truncated records and odd names never panic.
static void classify_truncated_and_names(void) {
    uint8_t buf[128];
    size_t n = overflow_record(buf);
    buf[n++] = 1, buf[n++] = 2, buf[n++] = 3; // a partial trailing record
    struct zd_actions a = zd_watch_classify(buf, n, 1, -1, "config.prop", "");
    CHECK(a.overflow && a.rewatch);
    n = rec(buf, 1, IN_CLOSE_WRITE, "config.prop", 16);
    CHECK(zd_watch_classify(buf, n, 1, -1, "config.prop", "").relevant == 1);
    CHECK(zd_watch_classify(buf, n, 1, -1, "config.pro", "").relevant == 0);
    CHECK(zd_watch_classify(buf, n, 2, -1, "config.prop", "").relevant == 0, "another descriptor");
}

// Debounce wait: rounded up, a save costs a handful of wakeups (not ~2000).
static void debounce_wait_does_not_spin(void) {
    struct env e = env("spin");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint64_t worst = 0;
    for (int i = 0; i < 5; i++) {
        sleep_ms(300);
        uint64_t w0 = ld(&r->status.wakeups_total);
        char t[64];
        snprintf(t, sizeof(t), "exclude_apps=com.example.spin%d\n", i);
        save_atomic(e.cfg, t);
        CHECK(wait_batches(r, 2 + (size_t) i, 3000), "save %d produced no batch", i);
        sleep_ms(300);
        uint64_t d = ld(&r->status.wakeups_total) - w0;
        if (d > worst) worst = d;
    }
    fprintf(stderr, "debounce_wait_does_not_spin: worst %llu wakeups for one save\n", (unsigned long long) worst);
    CHECK(worst <= 8, "debounce wait spun: %llu wakeups for one save", (unsigned long long) worst);
    finish(r);
    env_free(&e);
}

// ------------------------------------------------------------------------------ packages.list watch

static void save_list_atomic(const char *list, const char *text) {
    char *tmp = xasprintf("%s.tmp", list);
    put(tmp, text);
    CHECK(rename(tmp, list) == 0);
    free(tmp);
}

// A packages.list rewrite triggers a reconcile by itself; unrelated files are ignored.
static void packages_list_watch_reconciles_on_change(void) {
    struct env e = env("pl");
    put(e.cfg, "exclude_apps=com.example.beta\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    CHECK(atomic_load(&r->status.list_watch) == LW_ACTIVE);
    uint64_t g0 = zd_store_generation(r->store);

    // Same directory, other names: no batch.
    char *xml = xasprintf("%s/packages.xml", e.t), *tmp = xasprintf("%s/packages.list.tmp", e.t);
    put(xml, "<packages/>");
    put(tmp, "x");
    CHECK(unlink(tmp) == 0);
    sleep_ms(600);
    CHECK(batches(r) == 1, "an unrelated file triggered a reload");

    // beta reinstalled under a new uid: the watcher publishes it with no lookup involved.
    struct sb nl = {0};
    const char *at = strstr(LIST, "com.example.beta 10002");
    sb_add(&nl, LIST, (size_t) (at - LIST));
    sb_adds(&nl, "com.example.beta 10007");
    sb_adds(&nl, at + strlen("com.example.beta 10002"));
    save_list_atomic(e.list, sb_str(&nl));
    sb_free(&nl);
    CHECK(wait_batches(r, 2, 2000), "packages.list change not seen by the watcher");
    CHECK(last(r).trig == TRIG_FULL && rc_is(last(r).rc, RC_APPLIED, 0));
    CHECK(zd_store_generation(r->store) > g0);

    // An in-place write (close after write) counts too.
    put(e.list, LIST);
    CHECK(wait_batches(r, 3, 2000));
    CHECK(zd_store_lookup(r->store, 10002).unmount == 1);
    CHECK(zd_store_lookup(r->store, 10007).unmount == -1);

    struct zd_excl_stats st = zd_store_stats(r->store);
    char *text = zd_watch_render_status(&r->status, &st, zd_store_generation(r->store));
    CHECK(strstr(text, "app_list_watch=active\n") != NULL, "%s", text);
    free(text), free(xml), free(tmp);
    finish(r);
    env_free(&e);
}

// Writes to the other files of /data/system wake nobody; the list is followed across a
// replacement, a removal (its directory is watched then) and its return.
static void packages_list_watch_follows_the_file(void) {
    struct env e = env("plf");
    put(e.cfg, "exclude_apps=com.example.beta\n");
    struct running *r = start(&e);
    CHECK(wait_batches(r, 1, 2000));
    uint64_t w0 = atomic_load(&r->status.wakeups_total);
    char *other = xasprintf("%s/appops.xml", e.t);
    for (int i = 0; i < 50; i++) save_list_atomic(other, "x"), sleep_ms(2);
    CHECK(atomic_load(&r->status.wakeups_total) == w0, "other files woke the watcher");
    for (int i = 0; i < 2; i++) {
        uint64_t b = batches(r);
        CHECK(unlink(e.list) == 0);
        CHECK(wait_batches(r, b + 1, 2000), "removal %d not seen", i);
        b = batches(r);
        save_list_atomic(e.list, LIST);
        CHECK(wait_batches(r, b + 1, 2000), "return %d not seen", i);
        b = batches(r);
        save_list_atomic(e.list, LIST);
        CHECK(wait_batches(r, b + 1, 2000), "replacement %d not seen", i);
    }
    // A burst: the last content wins.
    for (int i = 0; i < 300; i++) {
        struct sb nl = {0};
        sb_addf(&nl, "com.example.beta %d 0 /d x none\n", 10100 + i);
        save_list_atomic(e.list, sb_str(&nl));
        sb_free(&nl);
    }
    sleep_ms(1500);
    CHECK(zd_store_lookup(r->store, 10399).unmount == 1);
    CHECK(atomic_load(&r->status.list_watch) == LW_ACTIVE);
    free(other);
    finish(r);
    env_free(&e);
}

struct plu {
    struct zd_store *store;
    atomic_int n;
};
static void plu_batch(void *p, int t) {
    (void) t;
    struct plu *x = p;
    zd_store_reconcile(x->store);
    atomic_fetch_add(&x->n, 1);
}
static void plu_fail(void *p) { (void) p; }
static bool plu_ge1(void *p) { return atomic_load(&((struct plu *) p)->n) >= 1; }
static bool plu_ge2(void *p) { return atomic_load(&((struct plu *) p)->n) >= 2; }

// The list watch is best effort: if it cannot be set up the config watch runs as before.
static void packages_list_watch_unavailable_keeps_config_watch(void) {
    struct env e = env("plu");
    struct plu x = {.store = zd_store_new(e.cfg, e.list)};
    struct zd_watch_status status;
    memset(&status, 0, sizeof(status));
    struct zd_watch_hooks h = {plu_batch, plu_fail, &x};
    char *missing = xasprintf("%s/no-such-dir/packages.list", e.t);
    struct zd_watcher *w = zd_watch_spawn(e.cfg, missing, NULL, &h, &status, zd_inotify_init);
    CHECK(w != NULL);
    CHECK(wait_for(2000, plu_ge1, &x));
    CHECK(atomic_load(&status.list_watch) == LW_UNAVAILABLE);
    CHECK(atomic_load(&status.mode) == WM_INOTIFY);
    save_atomic(e.cfg, "exclude_apps=com.example.alpha\n");
    CHECK(wait_for(2000, plu_ge2, &x));
    CHECK(zd_store_lookup(x.store, 10001).unmount == 1);
    CHECK(zd_watch_stop_and_join(w, 2000));
    zd_store_free(x.store);
    free(missing);
    env_free(&e);
}

// The list parser: only exact `packages.list` names on the list descriptor count, and the
// directory going away asks for a re-watch.
static void classify_list_names_and_self_gone(void) {
    uint8_t b[128];
    const char *n = "packages.list";
    size_t l = rec(b, 3, IN_MOVED_TO, n, 16);
    CHECK(zd_watch_classify_list(b, l, 3, n, -1).relevant == 1);
    l = rec(b, 3, IN_CLOSE_WRITE, n, 16);
    CHECK(zd_watch_classify_list(b, l, 3, n, -1).relevant == 1);
    l = rec(b, 4, IN_MOVED_TO, n, 16);
    CHECK(zd_watch_classify_list(b, l, 3, n, -1).relevant == 0);
    l = rec(b, 3, IN_MOVED_TO, "packages.list.tmp", 24);
    struct zd_actions a = zd_watch_classify_list(b, l, 3, n, -1);
    CHECK(a.relevant == 0 && a.ignored == 1);
    l = rec(b, 3, IN_DELETE_SELF, NULL, 0);
    CHECK(zd_watch_classify_list(b, l, 3, n, -1).rewatch);
    l = overflow_record(b);
    b[l++] = 9, b[l++] = 9;
    a = zd_watch_classify_list(b, l, 3, n, -1);
    CHECK(a.overflow && !a.rewatch);
}

// Under Magisk the list descriptor also watches magisk.db's directory: a DenyList or root
// grant change (magisk.db written in place, a journal created and removed) makes a batch,
// other files there do not, and the packages.list watch keeps working.
static void magisk_db_watch_batches_on_change(void) {
    struct env e = env("mdb");
    char *db = xasprintf("%s/adb/magisk.db", e.t), *adb = xasprintf("%s/adb", e.t);
    mkdirs(adb);
    put(db, "v1");
    struct plu x = {.store = zd_store_new(e.cfg, e.list)};
    struct zd_watch_status status;
    memset(&status, 0, sizeof(status));
    struct zd_watch_hooks h = {plu_batch, plu_fail, &x};
    struct zd_watcher *w = zd_watch_spawn(e.cfg, e.list, db, &h, &status, zd_inotify_init);
    CHECK(w != NULL);
    CHECK(wait_for(2000, plu_ge1, &x));
    CHECK(atomic_load(&status.list_watch) == LW_ACTIVE && atomic_load(&status.db_watch) == LW_ACTIVE);
    char *other = xasprintf("%s/adb/modules.img", e.t), *journal = xasprintf("%s-journal", db);
    put(other, "x");
    sleep_ms(600);
    CHECK(atomic_load(&x.n) == 1, "an unrelated file in /data/adb made a batch");
    // In place, as magiskd writes it (the file stays open there: IN_MODIFY).
    FILE *f = fopen(db, "r+");
    CHECK(f != NULL);
    fputs("v2", f);
    fflush(f);
    CHECK(wait_for(2000, plu_ge2, &x), "a magisk.db write made no batch");
    fclose(f);
    sleep_ms(600);
    int n = atomic_load(&x.n);
    put(journal, "j");
    CHECK(unlink(journal) == 0);
    for (int i = 0; i < 100 && atomic_load(&x.n) == n; i++) sleep_ms(20);
    CHECK(atomic_load(&x.n) > n, "the journal made no batch");
    struct zd_excl_stats st = zd_store_stats(x.store);
    char *text = zd_watch_render_status(&status, &st, 0);
    CHECK(strstr(text, "app_list_watch=active\nmagisk_db_watch=active\n") != NULL, "%s", text);
    CHECK(zd_watch_stop_and_join(w, 2000));
    zd_store_free(x.store);
    free(text), free(other), free(journal), free(db), free(adb);
    env_free(&e);
}

static void classify_list_magisk_db_prefix(void) {
    uint8_t b[128];
    size_t l = rec(b, 5, IN_MODIFY, "magisk.db-wal", 16);
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).relevant == 1);
    l = rec(b, 5, IN_DELETE, "magisk.db-journal", 24);
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).relevant == 1);
    l = rec(b, 5, IN_MODIFY, "packages.list", 16); // the other directory's name, wrong wd
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).ignored == 1);
    l = rec(b, 3, IN_MODIFY, "packages.list", 16); // IN_MODIFY alone is not a list rewrite
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).ignored == 1);
    l = rec(b, 5, IN_CLOSE_WRITE, ".allowlist", 16); // KernelSU, written by the kernel
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).relevant == 1);
    l = rec(b, 5, IN_MOVED_TO, "package_config", 16); // APatch
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).relevant == 1);
    l = rec(b, 5, IN_MODIFY, "magisk", 8);
    CHECK(zd_watch_classify_list(b, l, 3, "packages.list", 5).ignored == 1);
}

const struct test_case tests_watch[] = {
        {"tests::parse_contract", parse_contract},
        {"tests::b11_01_initial_load_once", b11_01_initial_load_once},
        {"tests::b11_02_direct_write", b11_02_direct_write},
        {"tests::b11_03_atomic_rename_keeps_watch", b11_03_atomic_rename_keeps_watch},
        {"tests::b11_04_burst_coalesced", b11_04_burst_coalesced},
        {"tests::b11_05_same_content_unchanged", b11_05_same_content_unchanged},
        {"tests::b11_06_delete_recreate_file_and_dir", b11_06_delete_recreate_file_and_dir},
        {"tests::b11_06b_dir_missing_at_start", b11_06b_dir_missing_at_start},
        {"tests::b11_07_08_errors_keep_lkg_then_recover", b11_07_08_errors_keep_lkg_then_recover},
        {"tests::b11_09_valid_empty_list_applies", b11_09_valid_empty_list_applies},
        {"tests::b11_10_overflow_full_reconcile_no_busy_loop", b11_10_overflow_full_reconcile_no_busy_loop},
        {"tests::b11_11_unrelated_files_ignored", b11_11_unrelated_files_ignored},
        {"tests::b11_12_eintr_and_transient_read_error", b11_12_eintr_and_transient_read_error},
        {"tests::b11_13_init_failure_degraded", b11_13_init_failure_degraded},
        {"tests::b11_14_stop_wakes_and_joins", b11_14_stop_wakes_and_joins},
        {"tests::b11_15_cache_race_deterministic", b11_15_cache_race_deterministic},
        {"tests::b11_15b_cache_race_stress", b11_15b_cache_race_stress},
        {"tests::b11_16_packages_list_and_shared_uid", b11_16_packages_list_and_shared_uid},
        {"tests::b11_17_status_sanitized", b11_17_status_sanitized},
        {"tests::b11_18_idle_65s_no_wakeups", b11_18_idle_65s_no_wakeups},
        {"tests::b11_19_change_after_registration_not_lost", b11_19_change_after_registration_not_lost},
        {"tests::classify_truncated_and_names", classify_truncated_and_names},
        {"tests::debounce_wait_does_not_spin", debounce_wait_does_not_spin},
        {"tests::packages_list_watch_follows_the_file", packages_list_watch_follows_the_file},
        {"tests::packages_list_watch_reconciles_on_change", packages_list_watch_reconciles_on_change},
        {"tests::packages_list_watch_unavailable_keeps_config_watch", packages_list_watch_unavailable_keeps_config_watch},
        {"tests::classify_list_names_and_self_gone", classify_list_names_and_self_gone},
        {"tests::magisk_db_watch_batches_on_change", magisk_db_watch_batches_on_change},
        {"tests::classify_list_magisk_db_prefix", classify_list_magisk_db_prefix},
        {NULL, NULL},
};
