// Why a Zygisk module whose zygisk_module_entry returned cannot be used (host-tested in
// loader/test/module_verdict_host). Kept free of JNI and the loader so a host test builds it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zkd_daemon.h"

/// module_abi of the Zygisk API, the same for v1-v5: what a module passes to registerModule.
struct module_abi_v1 {
    long api_version;
    void *impl;
    void (*preAppSpecialize)(void *, void *);
    void (*postAppSpecialize)(void *, const void *);
    void (*preServerSpecialize)(void *, void *);
    void (*postServerSpecialize)(void *, const void *);
};

/// 0 when the module can be used, else the ZKD_LOAD_REJECTED_* cause the daemon reports.
/// `m`: what registerModule accepted (NULL if it was never called or refused the version);
/// `api_refused`: registerModule was called with a version outside 1..max_api.
/// A NULL impl or callback is never accepted: the loader calls each of them unconditionally.
static inline uint8_t zkd_module_verdict(const struct module_abi_v1 *m, bool api_refused, long max_api) {
    if (m == NULL) return api_refused ? ZKD_LOAD_REJECTED_API : ZKD_LOAD_REJECTED_UNREGISTERED;
    if (m->api_version < 1 || m->api_version > max_api) return ZKD_LOAD_REJECTED_API;
    return m->impl && m->preAppSpecialize && m->postAppSpecialize && m->preServerSpecialize &&
                   m->postServerSpecialize
               ? 0
               : ZKD_LOAD_REJECTED_INCOMPLETE;
}
