// magisk.c: the Magisk snapshot (magisk.db through `magisk --sqlite`, and packages.list) that
// replaced the per-uid `pm list packages` and `magisk --sqlite` spawns (NyaZygisk f1e7add).
// A fake `magisk` on PATH answers from files the cases change and counts its calls.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "test.h"
#include "zd.h"

static const char LIST[] =
        "com.topjohnwu.magisk 10100 0 /data/user/0/com.topjohnwu.magisk default none\n"
        "com.target.bank 10210 0 /data/user/0/com.target.bank default 3003\n"
        "com.peer.other 10220 0 /data/user/0/com.peer.other default none\n"
        "com.peer.one 10220 0 /data/user/0/com.peer.one default none\n"
        "broken line\n";

struct fake {
    char *t, *db, *list, *calls, *req, *pol, *deny, *failing;
};

// An installed package: its data directory under user_de, owned by its uid.
static void install(const char *pkg, uid_t uid) {
    char *d = xasprintf("%s/%s", zd_path_user_de, pkg);
    mkdirs(d);
    CHECK(chown(d, uid, uid) == 0);
    free(d);
}

static struct fake fake(const char *tag, const char *variant) {
    struct fake f;
    f.t = tmpdir(tag);
    char *bin = xasprintf("%s/bin", f.t), *adb = xasprintf("%s/adb", f.t);
    mkdirs(bin), mkdirs(adb);
    f.db = xasprintf("%s/magisk.db", adb);
    f.list = xasprintf("%s/packages.list", f.t);
    f.calls = xasprintf("%s/calls", f.t);
    f.req = xasprintf("%s/requester", f.t);
    f.pol = xasprintf("%s/policies", f.t);
    f.deny = xasprintf("%s/denylist", f.t);
    f.failing = xasprintf("%s/failing", f.t);
    put(f.db, "db");
    put(f.list, LIST);
    put(f.req, "value=com.repackaged.stub\n");
    put(f.pol, "u=10155 0\nu=2000 0\n");
    put(f.deny, "package_name=com.target.bank\npackage_name=com.peer.one\n");
    char *script = xasprintf("%s/magisk", bin);
    char *body = xasprintf("#!/bin/sh\ncase \"$1\" in -V) echo 26402; exit;; -v) echo '%s'; exit;; esac\n"
                           "echo \"$2\" >> '%s'\n[ -f '%s' ] && exit 1\n"
                           "case \"$2\" in *requester*) cat '%s';; *policies*) cat '%s';;\n"
                           "*denylist*) [ -f '%s' ] || exit 1; cat '%s';; esac\n",
                           variant, f.calls, f.failing, f.req, f.pol, f.deny, f.deny);
    put(script, body);
    chmod(script, 0755);
    char *path = xasprintf("%s:%s", bin, getenv("PATH") ? getenv("PATH") : "/usr/bin:/bin");
    setenv("PATH", path, 1);
    zd_path_magisk_db = f.db;
    zd_path_magisk_wal = xasprintf("%s-wal", f.db);
    zd_path_packages = f.list;
    zd_path_user_de = xasprintf("%s/user_de", f.t);
    free(path), free(body), free(script), free(bin), free(adb);
    return f;
}

static void drop(struct fake *f) {
    rm_rf(f->t);
    char **all[] = {&f->t, &f->db, &f->list, &f->calls, &f->req, &f->pol, &f->deny, &f->failing};
    for (size_t i = 0; i < sizeof(all) / sizeof(*all); i++) free(*all[i]);
}

static int calls(struct fake *f) {
    char *t = get(f->calls);
    int n = 0;
    for (const char *p = t; p && *p; p++) n += *p == '\n';
    free(t);
    unlink(f->calls);
    return n;
}

static void grow(const char *path, const char *more) {
    FILE *fp = fopen(path, "a");
    CHECK(fp != NULL);
    fputs(more, fp);
    fclose(fp);
}

#define Q(what, uid) zd_mg_query(ZD_MG_##what, uid)

static void answers_from_sqlite_and_packages_list_without_pm(void) {
    struct fake f = fake("mga", "27.0:MAGISK:R");
    install("com.topjohnwu.magisk", 10100);
    CHECK(zd_mg_detect() == ZD_V_SUPPORTED);
    CHECK(zd_mg_refresh() && zd_mg_loaded());
    CHECK(Q(GRANTED, 10155) && Q(GRANTED, 2000) && !Q(GRANTED, 10156) && !Q(GRANTED, 1015));
    // DenyList by app id: a secondary user, and a uid shared with a listed package.
    CHECK(Q(DENIED, 10210) && Q(DENIED, 1010210) && Q(DENIED, 10220));
    CHECK(!Q(DENIED, 10100) && !Q(DENIED, -1));
    // The requester is not installed: the variant's package answers.
    CHECK(Q(MANAGER, 10100) && !Q(MANAGER, 10210));
    // An installed requester wins over the official package, without a new snapshot.
    install("com.repackaged.stub", 10300);
    CHECK(!zd_mg_refresh() && Q(MANAGER, 10300) && !Q(MANAGER, 10100));
    drop(&f);
}

// A detected variant that is not installed (Kitsune here): any known manager package answers.
// A fork without a denylist table keeps the rest.
static void variant_fallback_and_no_denylist_table(void) {
    struct fake f = fake("mgv", "27001-kitsune");
    install("com.topjohnwu.magisk", 10100);
    unlink(f.deny);
    put(f.req, "");
    CHECK(zd_mg_detect() == ZD_V_SUPPORTED);
    CHECK(zd_mg_refresh() && zd_mg_loaded());
    CHECK(Q(MANAGER, 10100) && !Q(MANAGER, 10155));
    CHECK(Q(GRANTED, 10155) && !Q(DENIED, 10210));
    drop(&f);
}

static void refresh_reads_again_only_on_change(void) {
    struct fake f = fake("mgr", "27.0:MAGISK:R");
    CHECK(!zd_mg_loaded() && zd_mg_generation() == 0);
    CHECK(zd_mg_refresh() && zd_mg_loaded() && zd_mg_generation() == 1);
    CHECK(calls(&f) == 3);
    // Nothing changed: no spawn, no new generation, and none per query either.
    CHECK(!zd_mg_refresh() && zd_mg_generation() == 1);
    CHECK(Q(GRANTED, 10155) && Q(DENIED, 10210) && calls(&f) == 0);
    // packages.list rewritten for an app the answers do not depend on: read, no change.
    grow(f.list, "com.other.app 10400 0 /data/user/0/o default none\n");
    CHECK(!zd_mg_refresh() && calls(&f) == 0 && zd_mg_generation() == 1);
    // The DenyList app reinstalled under another uid: a change without starting magisk.
    put(f.list, "com.topjohnwu.magisk 10100 0 /data/user/0/m default none\n"
                "com.target.bank 10500 0 /data/user/0/t default none\n");
    CHECK(zd_mg_refresh() && calls(&f) == 0 && zd_mg_generation() == 2);
    CHECK(Q(DENIED, 10500) && !Q(DENIED, 10210));
    // A root grant revoked and another given: magisk.db is written.
    put(f.pol, "u=10600 0\n");
    grow(f.db, "+");
    CHECK(zd_mg_refresh() && calls(&f) == 3 && zd_mg_generation() == 3);
    CHECK(Q(GRANTED, 10600) && !Q(GRANTED, 10155));
    // A rollback journal alone is no write yet; the -wal file of WAL mode is one.
    char *journal = xasprintf("%s-journal", f.db);
    put(journal, "j");
    CHECK(!zd_mg_refresh() && calls(&f) == 0);
    put(zd_path_magisk_wal, "w");
    CHECK(zd_mg_refresh() && calls(&f) == 3 && zd_mg_generation() == 4);
    free(journal);
    drop(&f);
}

static void failed_query_keeps_answers_and_blocks_first_cache(void) {
    struct fake f = fake("mgf", "27.0:MAGISK:R");
    put(f.failing, "");
    // magiskd not answering at boot: nothing loaded, so nothing may be cached.
    CHECK(!zd_mg_refresh() && !zd_mg_loaded() && zd_mg_generation() == 0);
    CHECK(calls(&f) == 1, "the other queries ran after the first failed");
    CHECK(!Q(GRANTED, 10155));
    // The next request tries again, and once magisk answers the snapshot is there.
    CHECK(!zd_mg_refresh() && calls(&f) == 1);
    unlink(f.failing);
    CHECK(zd_mg_refresh() && zd_mg_loaded() && Q(GRANTED, 10155));
    calls(&f);
    // A later failure keeps the last good answers.
    put(f.failing, "");
    put(f.pol, "");
    grow(f.db, "+");
    CHECK(!zd_mg_refresh() && zd_mg_loaded() && Q(GRANTED, 10155) && Q(DENIED, 10210));
    CHECK(calls(&f) == 1);
    drop(&f);
}

// A timed grant ("for 10 minutes" in Magisk) ends without any file changing.
static void timed_grant_ends_by_itself(void) {
    struct fake f = fake("mgt", "27.0:MAGISK:R");
    long long now = (long long) time(NULL);
    char *pol = xasprintf("u=10155 0\nu=10156 %lld\nu=10157 %lld\nu=10158 %lld\n", now + 600, now - 1, now + 2);
    put(f.pol, pol);
    CHECK(zd_mg_refresh());
    CHECK(Q(GRANTED, 10155) && !Q(TIMED, 10155));
    CHECK(Q(GRANTED, 10156) && Q(TIMED, 10156));
    CHECK(!Q(GRANTED, 10157) && !Q(TIMED, 10157));
    CHECK(Q(GRANTED, 10158) && Q(TIMED, 10158));
    CHECK(!Q(GRANTED, 1015) && !Q(TIMED, 1015));
    char *q = get(f.calls);
    CHECK(q && strstr(q, "ifnull(until,0)") != NULL, "%s", q);
    free(q);
    calls(&f);
    sleep(3);
    CHECK(!zd_mg_refresh() && calls(&f) == 0);
    CHECK(!Q(GRANTED, 10158) && !Q(TIMED, 10158) && Q(GRANTED, 10156));
    free(pol);
    drop(&f);
}

const struct test_case tests_magisk[] = {
        {"magisk::timed_grant_ends_by_itself", timed_grant_ends_by_itself},
        {"magisk::answers_from_sqlite_and_packages_list_without_pm", answers_from_sqlite_and_packages_list_without_pm},
        {"magisk::variant_fallback_and_no_denylist_table", variant_fallback_and_no_denylist_table},
        {"magisk::refresh_reads_again_only_on_change", refresh_reads_again_only_on_change},
        {"magisk::failed_query_keeps_answers_and_blocks_first_cache", failed_query_keeps_answers_and_blocks_first_cache},
        {NULL, NULL},
};
