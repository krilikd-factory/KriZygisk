// Host test for zkd_module_verdict (loader/src/include/zkd_module_verdict.h): the result a
// Zygisk module is reported with after its entry ran. The NULL impl case is how a module made
// only for another Zygisk looks here; it must stay refused (rejected_incomplete).
#include <stdio.h>
#include <stdlib.h>

#include "zkd_module_verdict.h"

#define MAX_API 5 /* ZYGISK_API_VERSION of loader/src/include/api.hpp */

static int failures;

static void pre(void *impl, void *args) { (void) impl, (void) args; }
static void post(void *impl, const void *args) { (void) impl, (void) args; }
static int self;

static struct module_abi_v1 full(long version) {
    struct module_abi_v1 m = {version, &self, pre, post, pre, post};
    return m;
}

static void expect(const char *what, const struct module_abi_v1 *m, bool refused, uint8_t want) {
    uint8_t got = zkd_module_verdict(m, refused, MAX_API);
    printf("%s %-44s -> %u\n", got == want ? "ok  " : "FAIL", what, got);
    failures += got != want;
}

int main(void) {
    struct module_abi_v1 m;
    // Every API version the loader has, fully registered: usable.
    for (long v = 1; v <= MAX_API; v++) {
        m = full(v);
        expect("complete module", &m, false, 0);
    }
    // registerModule refused a version outside 1..5, or was never called.
    expect("API version refused (registerModule false)", NULL, true, ZKD_LOAD_REJECTED_API);
    expect("entry returned without registerModule", NULL, false, ZKD_LOAD_REJECTED_UNREGISTERED);
    // Registered, then the module changed its own api_version field.
    m = full(MAX_API + 1);
    expect("api_version changed to 6 after register", &m, false, ZKD_LOAD_REJECTED_API);
    m = full(0);
    expect("api_version changed to 0 after register", &m, false, ZKD_LOAD_REJECTED_API);
    // A refused attempt followed by a good one counts as registered.
    m = full(MAX_API);
    expect("refused once, then registered", &m, true, 0);
    // impl or any callback left NULL: still refused, never called.
    m = full(MAX_API), m.impl = NULL;
    expect("impl NULL (made for another Zygisk)", &m, false, ZKD_LOAD_REJECTED_INCOMPLETE);
    m = full(MAX_API), m.preAppSpecialize = NULL;
    expect("preAppSpecialize NULL", &m, false, ZKD_LOAD_REJECTED_INCOMPLETE);
    m = full(MAX_API), m.postAppSpecialize = NULL;
    expect("postAppSpecialize NULL", &m, false, ZKD_LOAD_REJECTED_INCOMPLETE);
    m = full(2), m.preServerSpecialize = NULL;
    expect("preServerSpecialize NULL (v2)", &m, false, ZKD_LOAD_REJECTED_INCOMPLETE);
    m = full(1), m.postServerSpecialize = NULL;
    expect("postServerSpecialize NULL (v1)", &m, false, ZKD_LOAD_REJECTED_INCOMPLETE);
    // The numbers the daemon maps (zd.h LOAD_REJECTED_*); 4 stays the causeless pre-v3.5 code.
    bool codes = ZKD_LOAD_REJECTED == 4 && ZKD_LOAD_REJECTED_API == 5 && ZKD_LOAD_REJECTED_UNREGISTERED == 6 &&
                 ZKD_LOAD_REJECTED_INCOMPLETE == 7;
    printf("%s codes 4, 5, 6, 7\n", codes ? "ok  " : "FAIL");
    failures += !codes;
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
