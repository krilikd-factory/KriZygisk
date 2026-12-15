// Shared memory the daemon publishes (one memfd, read-only for clients): the uid -> process
// flags cache, then the "no module loads in this app id" map. Written by zygiskd.c, read by
// common/daemon.c. Older clients map only the flag cache and never see the map.
#pragma once

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

#define ZKD_SHM_SLOTS 8192
#define ZKD_SKIP_MAGIC 0x31535a4bu // "KZS1"
#define ZKD_APP_IDS 100000

struct zkd_shm_flags {
    _Atomic uint32_t version; // seqlock: odd while a writer is inside
    struct {
        _Atomic uint32_t uid, flags;
    } entries[ZKD_SHM_SLOTS];
};

// stat() of scope.prop or scope.auto when the map was computed; all zero: the file was missing.
struct zkd_scope_key {
    uint64_t dev, ino, size;
    int64_t mtime_ns, ctime_ns;
};

struct zkd_skip_region {
    _Atomic uint32_t seq; // its own seqlock, apart from the flag cache's
    uint32_t magic, valid, pad;
    struct zkd_scope_key key[2]; // scope.prop, scope.auto
    uint8_t bits[ZKD_APP_IDS / 8]; // bit (uid % 100000): 1 = ReadModules would serve no module
};

#define ZKD_SKIP_OFFSET ((sizeof(struct zkd_shm_flags) + 7) & ~(size_t) 7)
#define ZKD_SHM_SIZE (ZKD_SKIP_OFFSET + sizeof(struct zkd_skip_region))

_Static_assert(sizeof(struct zkd_shm_flags) == 4 + ZKD_SHM_SLOTS * 8, "flag cache layout (v4.1 clients map this much)");
_Static_assert(sizeof(struct zkd_scope_key) == 40, "scope key");

// The key both sides compare: a rename brings a new inode, a write in place a new ctime (which
// user space cannot set). false on an error other than a missing file (then: ask the daemon).
static inline bool zkd_scope_key_of(const char *path, struct zkd_scope_key *k) {
    struct stat st;
    memset(k, 0, sizeof(*k));
    if (stat(path, &st) != 0) return errno == ENOENT;
    k->dev = (uint64_t) st.st_dev, k->ino = (uint64_t) st.st_ino, k->size = (uint64_t) st.st_size;
    k->mtime_ns = (int64_t) st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
    k->ctime_ns = (int64_t) st.st_ctim.tv_sec * 1000000000 + st.st_ctim.tv_nsec;
    return true;
}
