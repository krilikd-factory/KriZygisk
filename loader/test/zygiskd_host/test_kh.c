// kernel_hiding_tests.rs: who owns per-app unmounting. The SUSFS probe runs real child
// processes: small shell scripts stand in for the tool.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "test.h"
#include "zd.h"

static char *script(const char *dir, const char *name, const char *body) {
    char *p = xasprintf("%s/%s", dir, name);
    char *text = xasprintf("#!/bin/sh\n%s\n", body);
    put(p, text);
    free(text);
    chmod(p, 0755);
    return p;
}

#define MODE(s) zd_kh_parse_mode(s, strlen(s))

static void mode_defaults_to_auto(void) {
    CHECK(MODE("") == KH_AUTO);
    CHECK(MODE("anonymous_memory=1\n") == KH_AUTO);
    CHECK(MODE("kernel_hiding=maybe\n") == KH_AUTO);
    CHECK(MODE("# kernel_hiding=off\n") == KH_AUTO);
}

static void mode_values(void) {
    CHECK(MODE("kernel_hiding=on") == KH_ON);
    CHECK(MODE("kernel_hiding=1\n") == KH_ON);
    CHECK(MODE("x=1\nkernel_hiding=off\r\n") == KH_OFF);
    CHECK(MODE("kernel_hiding=0 \n") == KH_OFF);
    CHECK(MODE("kernel_hiding=auto\nkernel_hiding=off\n") == KH_AUTO);
    CHECK(MODE("kernel_hiding=bad\nkernel_hiding=off\n") == KH_OFF);
}

static void susfs_version_accepts_real_shapes(void) {
    const char *cases[][2] = {{"v1.5.9\n", "v1.5.9"}, {"1.5.12", "1.5.12"},
                              {"\n  v2.0.0-r1  \nextra\n", "v2.0.0-r1"}, {"V1.4.2", "V1.4.2"},
                              {"v1.5", "v1.5"}};
    for (size_t i = 0; i < 5; i++) {
        char v[33];
        CHECK(zd_kh_parse_susfs_version(cases[i][0], strlen(cases[i][0]), v) && strcmp(v, cases[i][1]) == 0,
              "%s", cases[i][0]);
    }
}

static void susfs_version_rejects_noise(void) {
    const char *cases[] = {"", "\n\n", "Usage: ksu_susfs <cmd>", "unsupported", "v1", "1.x.2",
                           "v12345.1", "v1.5.9 (kernel)", "v1.5.9;rm",
                           "v1.5.9-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        char v[33];
        CHECK(!zd_kh_parse_susfs_version(cases[i], strlen(cases[i]), v), "%s", cases[i]);
    }
}

static void decide_matrix(void) {
    uint8_t all[] = {SUSFS_DETECTED, SUSFS_ABSENT, SUSFS_NO_ANSWER, SUSFS_NOT_PROBED};
    for (size_t i = 0; i < 4; i++) {
        for (uint8_t m = KH_AUTO; m <= KH_OFF; m++) CHECK(!zd_kh_decide(m, false, all[i]));
        CHECK(!zd_kh_decide(KH_OFF, true, all[i]));
        CHECK(zd_kh_decide(KH_ON, true, all[i]));
    }
    CHECK(zd_kh_decide(KH_AUTO, true, SUSFS_DETECTED));
    CHECK(!zd_kh_decide(KH_AUTO, true, SUSFS_ABSENT));
    CHECK(!zd_kh_decide(KH_AUTO, true, SUSFS_NO_ANSWER));
}

static void probe_absent_when_no_tool(void) {
    char *d = tmpdir("kh");
    char *a = xasprintf("%s/ksu_susfs", d), *b = xasprintf("%s/susfs", d);
    const char *bins[] = {a, b};
    struct zd_kh k = {0};
    zd_kh_probe_susfs(bins, 2, &k);
    CHECK(k.susfs == SUSFS_ABSENT);
    free(a), free(b);
    rm_rf(d);
    free(d);
}

static void probe_detects_version_and_passes_args(void) {
    char *d = tmpdir("kh");
    char *a = script(d, "ksu_susfs", "[ \"$1 $2\" = \"show version\" ] && echo v1.5.9 || echo bad");
    const char *bins[] = {a};
    struct zd_kh k = {0};
    zd_kh_probe_susfs(bins, 1, &k);
    CHECK(k.susfs == SUSFS_DETECTED && strcmp(k.version, "v1.5.9") == 0);
    free(a);
    rm_rf(d);
    free(d);
}

static void probe_falls_through_to_second_tool(void) {
    char *d = tmpdir("kh");
    char *a = script(d, "ksu_susfs", "echo 'Usage: nothing'; exit 1");
    char *b = script(d, "susfs", "echo 1.5.12");
    const char *bins[] = {a, b};
    struct zd_kh k = {0};
    zd_kh_probe_susfs(bins, 2, &k);
    CHECK(k.susfs == SUSFS_DETECTED && strcmp(k.version, "1.5.12") == 0);
    char *missing = xasprintf("%s/missing", d);
    const char *bins2[] = {missing, b};
    memset(&k, 0, sizeof(k));
    zd_kh_probe_susfs(bins2, 2, &k);
    CHECK(k.susfs == SUSFS_DETECTED && strcmp(k.version, "1.5.12") == 0);
    free(a), free(b), free(missing);
    rm_rf(d);
    free(d);
}

static void probe_no_answer_when_tool_says_nothing_useful(void) {
    char *d = tmpdir("kh");
    char *a = script(d, "ksu_susfs", "exit 0");
    char *b = script(d, "susfs", "echo unsupported >&2; exit 2");
    const char *bins[] = {a, b};
    struct zd_kh k = {0};
    zd_kh_probe_susfs(bins, 2, &k);
    CHECK(k.susfs == SUSFS_NO_ANSWER);
    free(a), free(b);
    rm_rf(d);
    free(d);
}

static void probe_times_out_on_hanging_tool(void) {
    char *d = tmpdir("kh");
    char *a = script(d, "ksu_susfs", "exec sleep 30");
    const char *bins[] = {a};
    struct zd_kh k = {0};
    uint64_t t = mono_ns();
    zd_kh_probe_susfs(bins, 1, &k);
    CHECK(k.susfs == SUSFS_NO_ANSWER);
    CHECK(mono_ns() - t < 5000000000ull, "probe took %llu ms", (unsigned long long) ((mono_ns() - t) / 1000000));
    free(a);
    rm_rf(d);
    free(d);
}

static void status_text_is_fixed_codes(void) {
    struct zd_kh d = {KH_AUTO, SUSFS_DETECTED, true, "v1.5.9"};
    char *t = zd_kh_status_text(&d);
    CHECK(strcmp(t, "schema=1\nmode=auto\nsusfs=detected\nsusfs_version=v1.5.9\nunmount_owner=kernel\n") == 0, "%s", t);
    free(t);
    d = (struct zd_kh){KH_OFF, SUSFS_NOT_PROBED, false, ""};
    t = zd_kh_status_text(&d);
    CHECK(strcmp(t, "schema=1\nmode=off\nsusfs=not_probed\nsusfs_version=\nunmount_owner=krizygisk\n") == 0, "%s", t);
    free(t);
    d = (struct zd_kh){KH_ON, SUSFS_ABSENT, true, ""};
    t = zd_kh_status_text(&d);
    CHECK(strstr(t, "susfs=absent\n"));
    free(t);
    d = (struct zd_kh){KH_AUTO, SUSFS_NO_ANSWER, false, ""};
    t = zd_kh_status_text(&d);
    CHECK(strstr(t, "susfs=no_answer\n"));
    free(t);
}

static void write_status_is_atomic_and_overwrites(void) {
    char *dir = tmpdir("kh");
    struct zd_kh d = {KH_OFF, SUSFS_NOT_PROBED, false, ""};
    char *p = xasprintf("%s/kernel_hiding.status", dir), *tmp = xasprintf("%s.tmp", p);
    put(p, "old");
    zd_kh_write_status(dir, &d);
    char *got = get(p), *want = zd_kh_status_text(&d);
    CHECK(got && strcmp(got, want) == 0);
    CHECK(!path_exists(tmp));
    free(got), free(want), free(p), free(tmp);
    rm_rf(dir);
    free(dir);
}

static void init_is_once_and_respects_off(void) {
    char *dir = tmpdir("kh");
    char *cfg = xasprintf("%s/config.prop", dir);
    put(cfg, "kernel_hiding=off\n");
    CHECK(!zd_kh_kernel_owns());
    const struct zd_kh *first = zd_kh_init(cfg, true);
    CHECK(first->mode == KH_OFF);
    CHECK(first->susfs == SUSFS_NOT_PROBED);
    CHECK(!first->kernel_owns);
    struct zd_kh copy = *first;
    // A later config change does not flip the decision inside one daemon lifetime.
    put(cfg, "kernel_hiding=on\n");
    const struct zd_kh *second = zd_kh_init(cfg, true);
    CHECK(memcmp(second, &copy, sizeof(copy)) == 0);
    CHECK(!zd_kh_kernel_owns());
    free(cfg);
    rm_rf(dir);
    free(dir);
}

const struct test_case tests_kh[] = {
        {"kernel_hiding_tests::mode_defaults_to_auto", mode_defaults_to_auto},
        {"kernel_hiding_tests::mode_values", mode_values},
        {"kernel_hiding_tests::susfs_version_accepts_real_shapes", susfs_version_accepts_real_shapes},
        {"kernel_hiding_tests::susfs_version_rejects_noise", susfs_version_rejects_noise},
        {"kernel_hiding_tests::decide_matrix", decide_matrix},
        {"kernel_hiding_tests::probe_absent_when_no_tool", probe_absent_when_no_tool},
        {"kernel_hiding_tests::probe_detects_version_and_passes_args", probe_detects_version_and_passes_args},
        {"kernel_hiding_tests::probe_falls_through_to_second_tool", probe_falls_through_to_second_tool},
        {"kernel_hiding_tests::probe_no_answer_when_tool_says_nothing_useful", probe_no_answer_when_tool_says_nothing_useful},
        {"kernel_hiding_tests::probe_times_out_on_hanging_tool", probe_times_out_on_hanging_tool},
        {"kernel_hiding_tests::status_text_is_fixed_codes", status_text_is_fixed_codes},
        {"kernel_hiding_tests::write_status_is_atomic_and_overwrites", write_status_is_atomic_and_overwrites},
        {"kernel_hiding_tests::init_is_once_and_respects_off", init_is_once_and_respects_off},
        {NULL, NULL},
};
