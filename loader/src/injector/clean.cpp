#include <elf.h>
#include <linux/memfd.h>
#include <linux/mman.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <stdlib.h>
#include <unistd.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include <lsplt.hpp>

#ifndef PR_SET_VMA
#define PR_SET_VMA 0x53564d41
#endif
#ifndef PR_SET_VMA_ANON_NAME
#define PR_SET_VMA_ANON_NAME 0
#endif

#include "atexit.hpp"
#include "cfi.hpp"
#include "config_prop.hpp"
#include "fwd_config.hpp"
#include "dl.hpp"
#include "fossil.hpp"
#include "line_reader.hpp"
#include "logging.hpp"
#include "module.hpp"
#include "solist.hpp"
#include "zygisk.hpp"

extern "C" int __cxa_atexit(void (*fn)(void *), void *arg, void *dso);
extern "C" void __cxa_finalize(void *dso);

// Fallback when libc's private atexit table cannot be reached or locked: let libc compact
// the table itself through its public API. Registering a page worth of harmless free(NULL)
// handlers under one private cookie and finalizing that cookie at once makes bionic's
// __cxa_finalize recompact the array, which drops the entries cleared when our modules were
// unloaded. No private state is touched, no code is patched, the callbacks live in libc; the
// append counter is not rewound (only the private path can do that).
static void compact_atexit_public() {
    static char cookie;
    const long pg = sysconf(_SC_PAGESIZE);
    const size_t per_page = (pg > 0 ? static_cast<size_t>(pg) : 4096) / (3 * sizeof(void *)) + 1;
    size_t accepted = 0;
    while (accepted < per_page && __cxa_atexit(free, nullptr, &cookie) == 0) accepted++;
    if (accepted > 0) __cxa_finalize(&cookie);
    LOGV("atexit: public compaction with %zu/%zu temporary entries", accepted, per_page);
}

void clean_libc_trace() {
    const auto status = Atexit::scrubFingerprint();
    if (status == Atexit::ScrubStatus::kNoArray || status == Atexit::ScrubStatus::kNoLock ||
        status == Atexit::ScrubStatus::kLockBusy) {
        compact_atexit_public();
        LOGW("atexit: private scrub unavailable (%s), compacted through libc's API",
             Atexit::describe(status));
    } else if (status != Atexit::ScrubStatus::kDone &&
               status != Atexit::ScrubStatus::kNothingToScrub) {
        LOGW("atexit fingerprint left in place: %s", Atexit::describe(status));
    }
}

bool clean_linker_trace(const char *path, size_t loaded_modules, size_t unloaded_modules,
                        bool unload_soinfo, uintptr_t *out_base, size_t *out_size) {
    LOGV("cleaning linker trace for path %s", path);
    const bool dropped = Linker::dropSoPath(path, unload_soinfo, out_base, out_size);

    if (debug_bisect(fwd_config::kBisectNoCounters)) {
        LOGV("debug_bisect C: linker counters left as they are");
    } else if (unload_soinfo && dropped) {
        Linker::resetCounters(loaded_modules, loaded_modules);
    } else {
        Linker::resetCounters(loaded_modules, unloaded_modules);
    }
    return dropped;
}

// True if config.prop contains exactly this "key=value" line.
static bool config_line_present(const char *line) { return config_prop::scan(&line, 1, true) != 0; }

// The switches the root ptracer parsed from config.prop and forwarded to entry(). Once valid,
// every reader below answers from this copy and no longer opens config.prop (NyaZygisk v2.7-460).
namespace {
struct ForwardedConfig {
    bool valid = false;
    bool anonymous_memory = false;
    bool custom_linker = false;
    bool memfd_cover = true;  // on unless config.prop opts out
    unsigned bisect = 0;      // fwd_config::kBisect* bits, debug only
};
ForwardedConfig g_forwarded;
}  // namespace

void install_forwarded_config(unsigned bits) {
    g_forwarded.anonymous_memory = (bits & fwd_config::kAnonMem) != 0;
    g_forwarded.custom_linker = (bits & fwd_config::kCustomLinker) != 0;
    g_forwarded.memfd_cover = (bits & fwd_config::kMemfdCover) != 0;
    g_forwarded.bisect = bits & fwd_config::kBisectMask;
    g_forwarded.valid = true;
}

bool debug_bisect(unsigned bit) { return g_forwarded.valid && (g_forwarded.bisect & bit) != 0; }

bool is_anonymous_memory_enabled() {
    if (g_forwarded.valid) return g_forwarded.anonymous_memory;
    return config_line_present("anonymous_memory=1");
}

// Opt-in, like anonymous_memory: the custom module loader (loader/src/linker/) is
// experimental, so a missing config.prop (fresh install) or a config without the key
// keeps the plain android_dlopen_ext path until the WebUI explicitly turns it on.
bool is_custom_linker_enabled() {
    if (g_forwarded.valid) return g_forwarded.custom_linker;
    return config_line_present("custom_linker=1");
}

// PLT hook engine for ZN modules: yukiplt (default), bytehook, or lsplt. With a forwarded
// config the engine is installed directly (see entry()), so this file-backed check is only
// reached on the fallback path.
bool is_lsplt_engine_configured() { return config_line_present("plt_engine=lsplt"); }

// Back a covered mapping with a memfd instead of anonymous memory: what the anonymous_memory
// path does unless config.prop turns it off. There is no WebUI switch for it on purpose. The
// cover is strictly the better of the two shapes wherever the policy allows an executable
// memfd mapping, and where it does not, open() finds out and the anonymous path runs instead,
// so there is nothing for a user to decide. "memfd_cover=0" is the escape hatch for a device
// where the fallback itself misbehaves. With anonymous_memory off, none of this runs at all.
bool is_memfd_cover_enabled() {
    if (g_forwarded.valid) return g_forwarded.memfd_cover;
    return !config_line_present("memfd_cover=0");
}

// Per-launch snapshot. Without a forwarded config Zygote reads config.prop once right before it
// forks (or specializes) and the new process answers every later question - one per loaded
// module, plus the ZN loader's - from that copy instead of opening config.prop again each time.
// The copy is only used by the process it was taken for: a fork child (pid differs from the
// taker's pid), or the specialized process itself. With a forwarded config the snapshot is
// filled from that copy, so neither Zygote nor the child ever opens config.prop.
namespace {
struct ConfigSnapshot {
    pid_t taker = 0;
    bool for_child = false;
    bool anonymous_memory = false;
    bool custom_linker = false;
    bool memfd_cover = false;
};
ConfigSnapshot g_config_snapshot;

bool snapshot_applies() {
    const ConfigSnapshot &s = g_config_snapshot;
    if (s.taker == 0) return false;
    return s.for_child ? getpid() != s.taker : getpid() == s.taker;
}
}  // namespace

void take_config_snapshot(bool for_child) {
    if (g_forwarded.valid) {
        // The root ptracer already parsed config.prop; fill the snapshot from the forwarded copy
        // so this fork path never opens the file.
        g_config_snapshot.anonymous_memory = g_forwarded.anonymous_memory;
        g_config_snapshot.custom_linker = g_forwarded.custom_linker;
        g_config_snapshot.memfd_cover = g_forwarded.memfd_cover;
        g_config_snapshot.for_child = for_child;
        g_config_snapshot.taker = getpid();
        return;
    }
    static const char *const kNeedles[] = {"anonymous_memory=1", "custom_linker=1",
                                           "memfd_cover=0"};
    const unsigned found = config_prop::scan(kNeedles, 3, false);
    g_config_snapshot.anonymous_memory = (found & 1u) != 0;
    g_config_snapshot.custom_linker = (found & 2u) != 0;
    // The only opt-out line; its absence leaves the cover on.
    g_config_snapshot.memfd_cover = (found & 4u) == 0;
    g_config_snapshot.for_child = for_child;
    g_config_snapshot.taker = getpid();
}

// A native service (ZN_OTHER) usually may not read config.prop at all: the injector reads it and
// sends the two switches over the bootstrap socket; they apply to this process like a snapshot.
void set_config_snapshot(bool anonymous_memory, bool custom_linker, bool memfd_cover) {
    g_config_snapshot.anonymous_memory = anonymous_memory;
    g_config_snapshot.custom_linker = custom_linker;
    g_config_snapshot.memfd_cover = memfd_cover;
    g_config_snapshot.for_child = false;
    g_config_snapshot.taker = getpid();
}

bool config_snapshot_anonymous_memory() { return g_config_snapshot.anonymous_memory; }

bool config_anonymous_memory() {
    return snapshot_applies() ? g_config_snapshot.anonymous_memory : is_anonymous_memory_enabled();
}

bool config_custom_linker() {
    return snapshot_applies() ? g_config_snapshot.custom_linker : is_custom_linker_enabled();
}

bool config_memfd_cover() {
    return snapshot_applies() ? g_config_snapshot.memfd_cover : is_memfd_cover_enabled();
}

static size_t page_size() {
    long sz = sysconf(_SC_PAGESIZE);
    return sz > 0 ? static_cast<size_t>(sz) : 4096;
}

static inline uintptr_t page_down(uintptr_t addr, size_t pg) {
    return addr & ~(static_cast<uintptr_t>(pg) - 1);
}

static inline uintptr_t page_up(uintptr_t addr, size_t pg) {
    return (addr + pg - 1) & ~(static_cast<uintptr_t>(pg) - 1);
}

static inline uintptr_t elf_runtime_address(ElfW(Addr) load_bias, ElfW(Addr) value) {
    return static_cast<uintptr_t>(load_bias + value);
}

/* Android bionic CFI shadow format */
constexpr uintptr_t kCfiShadowGranularity = 18;  // 256KB
constexpr uintptr_t kCfiShadowEntrySize = sizeof(uint16_t);

struct CfiShadowRange {
    uintptr_t start = 0;
    uintptr_t end = 0;
    std::vector<std::pair<uintptr_t, uintptr_t>> readable_spans;
};

static inline uintptr_t cfi_shadow_offset(uintptr_t addr) {
    return (addr >> kCfiShadowGranularity) << 1;
}

static bool find_cfi_shadow(CfiShadowRange *out) {
    LineReader maps("/proc/self/maps");
    CfiShadowRange run, best;
    while (const char *line = maps.next()) {
        if (strstr(line, "[anon:cfi shadow]") == nullptr) continue;
        unsigned long start = 0, end = 0;
        char perms[5] = {};
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) < 2) continue;
        if (run.end != 0 && run.end == start) {
            run.end = end;
        } else {
            run.start = start;
            run.end = end;
            run.readable_spans.clear();
        }
        if (perms[0] == 'r') {
            if (!run.readable_spans.empty() && run.readable_spans.back().second == start) {
                run.readable_spans.back().second = end;
            } else {
                run.readable_spans.emplace_back(start, end);
            }
        }
        if (run.end - run.start > best.end - best.start) best = run;
    }
    if (best.end == 0) return false;
    *out = std::move(best);
    return true;
}

// The shadow pages over [dst, dst_end), writable until cfi_seal: find_cfi_shadow always
// reports the shadow read-only, as bionic keeps it.
struct CfiPages {
    uintptr_t start;
    uintptr_t end;
};
static bool cfi_unseal(uintptr_t dst, uintptr_t dst_end, CfiPages *pages) {
    size_t pg = page_size();
    pages->start = page_down(dst, pg);
    pages->end = page_up(dst_end, pg);
    if (mprotect(reinterpret_cast<void *>(pages->start), pages->end - pages->start,
                 PROT_READ | PROT_WRITE) != 0) {
        LOGE("cfi-shadow: make writable failed");
        return false;
    }
    return true;
}
static bool cfi_seal(const CfiPages &pages) {
    if (mprotect(reinterpret_cast<void *>(pages.start), pages.end - pages.start, PROT_READ) != 0) {
        LOGE("cfi-shadow: restore protection failed");
        return false;
    }
    return true;
}

static bool sync_cfi_shadow(uintptr_t old_start, uintptr_t new_start, size_t size) {
    if (old_start == new_start || size == 0) return true;

    CfiShadowRange shadow;
    if (!find_cfi_shadow(&shadow)) return true;

    uintptr_t old_end = old_start + size - 1;
    uintptr_t new_end = new_start + size - 1;
    uintptr_t src = shadow.start + cfi_shadow_offset(old_start);
    uintptr_t src_end = shadow.start + cfi_shadow_offset(old_end) + kCfiShadowEntrySize;
    uintptr_t dst = shadow.start + cfi_shadow_offset(new_start);
    uintptr_t dst_end = shadow.start + cfi_shadow_offset(new_end) + kCfiShadowEntrySize;
    if (src < shadow.start || src_end > shadow.end || dst < shadow.start ||
        dst_end > shadow.end || src_end < src || dst_end < dst) {
        LOGE("cfi-shadow: range outside shadow map");
        return false;
    }

    CfiPages pages;
    if (!cfi_unseal(dst, dst_end, &pages)) return false;
    memmove(reinterpret_cast<void *>(dst), reinterpret_cast<const void *>(src),
            dst_end - dst);
    return cfi_seal(pages);
}

SavedCfiShadow backup_cfi_shadow(uintptr_t base, size_t size) {
    SavedCfiShadow saved;
    if (base == 0 || size == 0) return saved;

    CfiShadowRange shadow;
    if (!find_cfi_shadow(&shadow)) return saved;

    uintptr_t end = base + size - 1;
    uintptr_t src = shadow.start + cfi_shadow_offset(base);
    uintptr_t src_end = shadow.start + cfi_shadow_offset(end) + kCfiShadowEntrySize;
    if (src < shadow.start || src_end > shadow.end || src_end <= src) {
        return saved;
    }

    size_t byte_len = src_end - src;
    saved.dst_addr = src;
    saved.shadow_data.assign(byte_len, 0);
    for (const auto &[r_start, r_end] : shadow.readable_spans) {
        uintptr_t copy_start = std::max(src, r_start);
        uintptr_t copy_end = std::min(src_end, r_end);
        if (copy_start < copy_end) {
            memcpy(saved.shadow_data.data() + (copy_start - src),
                   reinterpret_cast<const void *>(copy_start), copy_end - copy_start);
        }
    }
    LOGV("cfi-shadow: backed up %zu bytes for [%p, %p]", byte_len,
         reinterpret_cast<void *>(base), reinterpret_cast<void *>(base + size));
    return saved;
}

bool restore_cfi_shadow(const SavedCfiShadow &saved) {
    if (saved.dst_addr == 0 || saved.shadow_data.empty()) return true;

    CfiShadowRange shadow;
    if (!find_cfi_shadow(&shadow)) return false;

    uintptr_t dst = saved.dst_addr;
    size_t byte_len = saved.shadow_data.size();
    uintptr_t dst_end = dst + byte_len;
    if (dst < shadow.start || dst_end > shadow.end) {
        LOGE("cfi-shadow: range outside shadow map");
        return false;
    }

    CfiPages pages;
    if (!cfi_unseal(dst, dst_end, &pages)) return false;
    memcpy(reinterpret_cast<void *>(dst), saved.shadow_data.data(), byte_len);
    if (!cfi_seal(pages)) return false;
    LOGV("cfi-shadow: restored %zu bytes at %p", byte_len, reinterpret_cast<void *>(dst));
    return true;
}

// bionic reserves the shadow once and never moves it (a fork keeps it at the same address),
// so one scan of /proc/self/maps serves every module of an app start, not one scan each.
// A range the remembered shadow does not cover scans again before giving up. The end is
// published after the start, so a reader that sees an end also sees its start.
static uintptr_t s_cfi_start;
static std::atomic<uintptr_t> s_cfi_end{0};

static uintptr_t remember_cfi_shadow() {
    CfiShadowRange shadow;
    if (!find_cfi_shadow(&shadow)) return 0;  // device/process without cross-DSO CFI
    s_cfi_start = shadow.start;
    s_cfi_end.store(shadow.end, std::memory_order_release);
    return shadow.end;
}

void prime_cfi_shadow() {
    // Once, in the Zygote: a scan there is not counted in the /proc/self/io of the forked app.
    static bool tried;
    if (tried) return;
    tried = true;
    if (s_cfi_end.load(std::memory_order_acquire) == 0) remember_cfi_shadow();
}

// Mark [base, base + size) unchecked in the CFI shadow and return the slots that changed
// (bit i = i-th slot from the slot of base), or with `undo` set to such a return value,
// put exactly those slots back to invalid. The shadow pages stay readable, holding zeros
// again, as bionic leaves them after a dlclose.
static uint64_t cfi_rewrite(uintptr_t base, size_t size, uint64_t undo) {
    uintptr_t start = 0, shadow_end = 0, dst = 0, dst_end = 0;
    for (bool fresh = false;; fresh = true) {
        shadow_end = fresh ? 0 : s_cfi_end.load(std::memory_order_acquire);
        if (shadow_end == 0) {
            if ((shadow_end = remember_cfi_shadow()) == 0) return 0;
            fresh = true;
        }
        start = s_cfi_start;
        dst = start + cfi_shadow_offset(base);
        dst_end = start + cfi_shadow_offset(base + size - 1) + kCfiShadowEntrySize;
        if (dst >= start && dst_end <= shadow_end && dst_end > dst) break;
        if (fresh) {
            LOGE("cfi-shadow: range outside shadow map");
            return 0;
        }
    }

    CfiPages pages;
    if (!cfi_unseal(dst, dst_end, &pages)) return 0;

    uint64_t slots = 0;
    if (undo) {
        linker::CfiUnmarkRange(start, shadow_end, base, undo);
    } else {
        linker::CfiMarkUncheckedRange(start, shadow_end, base, size, &slots);
    }
    cfi_seal(pages);
    return slots;
}

uint64_t register_cfi_unchecked(uintptr_t base, size_t size) {
    return base != 0 && size != 0 ? cfi_rewrite(base, size, 0) : 0;
}

void unregister_cfi_unchecked(uintptr_t base, size_t size, uint64_t slots) {
    if (slots) cfi_rewrite(base, size, slots);
}

void clear_cfi_shadow_for_unmap(uintptr_t base, size_t size) {
    if (base == 0 || size == 0 || size - 1 > UINTPTR_MAX - base) return;
    CfiShadowRange shadow;
    if (!find_cfi_shadow(&shadow)) return;  // device/process without cross-DSO CFI
    struct Self {
        std::vector<lsplt::MapInfo> maps;
        uintptr_t base, end;
    } self{scan_map_infos(), base, base + size};
    // Cannot tell which granules are shared: leave them as bionic set them.
    if (self.maps.empty()) return;
    const uintptr_t dst = shadow.start + cfi_shadow_offset(base);
    const uintptr_t dst_end = shadow.start + cfi_shadow_offset(self.end - 1) + kCfiShadowEntrySize;
    if (dst < shadow.start || dst_end > shadow.end || dst_end <= dst) return;
    auto shared = [](uintptr_t lo, uintptr_t hi, void *ctx) {
        const auto *s = static_cast<const Self *>(ctx);
        for (const auto &m : s->maps) {
            if ((m.perms & PROT_EXEC) && (m.end <= s->base || m.start >= s->end) &&
                m.start < hi && m.end > lo)
                return true;
        }
        return false;
    };
    // Only pages bionic already made readable can hold a non-zero slot.
    for (const auto &[lo, hi] : shadow.readable_spans) {
        const uintptr_t from = std::max(lo, dst), to = std::min(hi, dst_end);
        CfiPages pages;
        if (from >= to || !cfi_unseal(from, to, &pages)) continue;
        linker::CfiClearUnchecked(shadow.start, from, to, shared, &self);
        cfi_seal(pages);
    }
}

struct MapRange {
    uintptr_t start = 0;
    uintptr_t end = 0;
    int prot = 0;
};

// How much of a mapped image's ELF identity is erased from the anonymized copy.
enum class Scrub {
    kHeader,          // the file header only: safe for any image, ours or a module's
    kHeaderAndPhdrs,  // also the program headers: only for an image nothing will walk
};

// Erases the ELF identity from the scratch copy, before it replaces the original.
//
// A process has no ordinary anonymous mapping whose first four bytes are "\x7fELF".
// Listing the unnamed anonymous regions in /proc/self/maps and reading four bytes from
// each one is the cheapest way there is to find a library that was loaded from memory
// and then anonymized, so it is the first check worth defeating. The bytes never exist
// at the target address: they are removed from the copy while it still sits at its own
// scratch address, and the mremap below publishes the already-clean page.
static void scrub_elf_identity(void *copy, size_t size, Scrub level) {
    if (size < sizeof(ElfW(Ehdr))) return;
    auto *bytes = static_cast<unsigned char *>(copy);
    if (memcmp(bytes, ELFMAG, SELFMAG) != 0) return;

    ElfW(Ehdr) ehdr;
    memcpy(&ehdr, bytes, sizeof(ehdr));
    memset(bytes, 0, sizeof(ehdr));

    if (level != Scrub::kHeaderAndPhdrs) return;
    // The program headers say the same thing the magic says: the p_offset / p_vaddr /
    // p_flags triples of the PT_LOAD entries reconstruct the exact segment layout the
    // region was mapped with, which is what identifies a group of anonymous ranges as
    // one loaded ELF image. Only erased for libzygisk.so, which clean_linker_trace has
    // already dropped from the linker's solist by this point, so dl_iterate_phdr will
    // never hand these headers to an unwinder or to anything else.
    if (ehdr.e_phoff == 0 || ehdr.e_phentsize != sizeof(ElfW(Phdr)) || ehdr.e_phnum == 0)
        return;
    const size_t table = static_cast<size_t>(ehdr.e_phnum) * sizeof(ElfW(Phdr));
    if (ehdr.e_phoff >= size || table > size - ehdr.e_phoff) return;
    memset(bytes + ehdr.e_phoff, 0, table);
}

// The name the anonymized range carries in /proc/self/maps.
//
// Upstream leaves it empty, and an unnamed *executable* anonymous mapping is itself the
// finding: in an ART process every executable anonymous region the runtime owns is named
// through PR_SET_VMA_ANON_NAME, so the nameless one is the entry that does not belong.
// An executable range therefore takes the name ART gives its JIT code cache -- the one
// executable anonymous mapping an app legitimately has, and present in every process
// that has JITted anything. A writable range takes the name bionic gives a library's
// .bss, which is what sits next to code in a normal image. A read-only range keeps no
// name: anonymous read-only memory is unremarkable in any process, and naming it would
// make it conspicuous again.
static const char *cover_name(int prot) {
    if (prot & PROT_EXEC) return "dalvik-jit-code-cache";
    if (prot & PROT_WRITE) return ".bss";
    return nullptr;
}

// Protection the replacement must end up with: the range's own, minus the write bit when
// this range is RWX and the caller asked to drop it. Computed before anything is mapped so
// the replacement is built at its final protection and the target goes straight from its old
// one to this, with no intermediate state. An earlier version mmap'd the copy with every bit
// the target would ever need (so an executable range's copy was RWX from the start) and only
// narrowed it with a second mprotect AFTER the swap, which left every executable range
// briefly writable and executable at once. v2.4 never had this window; match it.
static int final_prot_of(const MapRange &r, bool clear_write_permission) {
    const bool was_rwx =
        (r.prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) == (PROT_READ | PROT_WRITE | PROT_EXEC);
    return (clear_write_permission && was_rwx) ? (r.prot & ~PROT_WRITE) : r.prot;
}

// Copies the range into `dst` and erases the ELF identity there. The source is made readable
// for the copy when it was not, and put back exactly as it was afterwards.
static bool copy_scrubbed(const MapRange &r, void *dst, Scrub scrub) {
    const size_t size = r.end - r.start;
    void *addr = reinterpret_cast<void *>(r.start);
    const bool added_read = (r.prot & PROT_READ) == 0;
    if (added_read && mprotect(addr, size, r.prot | PROT_READ) != 0) {
        PLOGE("maps-spoof: make source readable failed [%p, %p]", addr,
              reinterpret_cast<void *>(r.end));
        return false;
    }
    memcpy(dst, addr, size);
    scrub_elf_identity(dst, size, scrub);
    if (added_read && mprotect(addr, size, r.prot) != 0) {
        PLOGE("maps-spoof: restore source protection failed [%p, %p]", addr,
              reinterpret_cast<void *>(r.end));
        return false;
    }
    return true;
}

// Moves the finished replacement, already at its final protection and still at its own
// scratch address, over the target range. `src` is released either way.
static bool publish_over(void *src, const MapRange &r, int final_prot) {
    const size_t size = r.end - r.start;
    void *addr = reinterpret_cast<void *>(r.start);
    if (mremap(src, size, size, MREMAP_MAYMOVE | MREMAP_FIXED, addr) == MAP_FAILED) {
        PLOGE("maps-spoof: mremap failed [%p, %p]", addr, reinterpret_cast<void *>(r.end));
        munmap(src, size);
        return false;
    }
    if (final_prot != r.prot) {
        LOGV("maps-spoof: cleared write permission for [%p, %p]", addr,
             reinterpret_cast<void *>(r.end));
    }
    return true;
}

// Instruction cache and CFI shadow for a range that is now executable at its new backing.
static void finish_executable(const MapRange &r) {
    if ((r.prot & PROT_EXEC) == 0) return;
    const size_t size = r.end - r.start;
    sync_cfi_shadow(r.start, r.start, size);
    __builtin___clear_cache(reinterpret_cast<char *>(r.start),
                            reinterpret_cast<char *>(r.start + size));
}

// The memfd that backs every covered mapping in this process, in place of anonymous memory.
//
// Anonymizing a mapping takes its path away, and v4.4 gave the result a cover name. Neither
// answers what a scan actually reads. On Android 10 and later ART's JIT code cache is a memfd
// created as "jit-cache" and mapped with MemMap::MapFile (runtime/jit/jit_memory_region.cc),
// so the one executable mapping a clean app process has is file-backed; the anonymous path
// ART falls back to maps a single region named "data-code-cache". An *anonymous executable*
// mapping is therefore the anomaly whatever it is called, and naming one after the JIT cache
// claims to be a thing that on such a device is never anonymous.
//
// v4.7 matches the shape /proc/<pid>/maps actually shows for that cache. From a clean app on
// a OnePlus device running Android 16 (its own JIT region, inode 78610):
//
//     48363000-4a363000 r--s 00000000 00:01 78610  /memfd:jit-cache (deleted)
//     4a363000-4c363000 r-xs 02000000 00:01 78610  [anon_shmem:dalvik-jit-code-cache]
//   70d0e4b000-70d2e4b000 rw-s 00000000 00:01 78610  /memfd:jit-cache (deleted)
//   70d7ff4000-70d9ff4000 rw-s 02000000 00:01 78610  /memfd:jit-cache (deleted)
//
// Three things in it that v4.6's cover got wrong, and this one follows:
//   - One inode for the whole process, not one per run. The cover is a single memfd held for
//     the process's life, so a scan that counts inodes under this name sees one more than a
//     clean process has, not one per image covered.
//   - MAP_SHARED, not MAP_PRIVATE: every view ART has of that inode is "s". A private view of
//     a memfd is a combination ART never produces.
//   - The executable view carries a PR_SET_VMA_ANON_NAME, which a kernel that supports naming
//     shmem renders as "[anon_shmem:<name>]" - the line above is what that looks like. v4.6
//     left it out on the belief that prctl refuses a file-backed mapping; that line is the
//     proof it does not. The read-only and writable views carry no name, as ART's do not.
// Data offsets start at 0 and executable ones at kCoverExecRegion, because ART's executable
// view sits in the upper half of the capacity it reserved (02000000 above) and never at 0.
// The file is sparse: the pages between are never touched and cost nothing.
//
// Executing from a process's own memfd is what the JIT does, so the policy rule this needs is
// the one ART needs (the ZN stub slab in zn_hook.cpp already relies on it). Where a policy
// refuses it anyway, the probe in open() finds out before anything is published and every
// range falls back to the anonymous path with no change in behaviour.
//
// The cost, stated plainly: the fd stays open and the mapping is shared, so the bytes keep a
// writable alias - which is exactly what the rw-s lines above are for ART's own code cache,
// and only reachable through a descriptor private to this process.
class CoverImage {
public:
    // Where executable reservations start, and half of what ART reserves by default; the
    // device line above has the executable view at this offset.
    static constexpr off_t kCoverExecRegion = 32 << 20;

    // One per process. The injector covers maps only at zygote preload and at specialization,
    // both of which run before the process has threads of its own, so the cursors below need
    // no lock.
    static CoverImage &instance() {
        static CoverImage cover;
        return cover;
    }

    // The verdict, the descriptor and the cursors belong to the process that made them. A fork
    // copies all three into the child: a refusal decided under Zygote's SELinux domain would then
    // keep every app on the anonymous path although the app's own domain maps an executable memfd
    // (its ART JIT cache is one), and a cover Zygote did open would put one inode into every app
    // at once - a shared inode across processes that no clean app has. So a process that did not
    // decide the verdict itself probes again and opens its own memfd.
    bool ready() {
        const pid_t self = static_cast<pid_t>(syscall(__NR_getpid));
        if (!tried_ || owner_ != self) {
            if (tried_) LOGV("maps-cover: verdict inherited from pid %d, probing again", owner_);
            drop_inherited();
            tried_ = true;
            owner_ = self;
            usable_ = open();
        }
        return usable_;
    }

    int fd() const { return fd_; }

    // Hands out `size` bytes for a mapping that will end up executable or not, and grows the
    // file to cover them. Executable and non-executable reservations come from their own
    // regions, so the two never share a page.
    bool reserve(size_t size, bool exec, off_t *off) {
        if (fd_ < 0 || size == 0) return false;
        off_t &next = exec ? exec_next_ : data_next_;
        const off_t limit = exec ? kCoverExecRegion * 2 : kCoverExecRegion;
        if (static_cast<off_t>(size) > limit - next) return false;  // region full
        const off_t at = next;
        const off_t end = at + static_cast<off_t>(size);
        if (end > length_ && ftruncate(fd_, end) != 0) {
            PLOGE("maps-cover: ftruncate to %lld failed", static_cast<long long>(end));
            return false;
        }
        if (end > length_) length_ = end;
        next = end;
        *off = at;
        return true;
    }

    // Covering for this process is done: drop the descriptor so /proc/<pid>/fd no longer shows
    // an open "/memfd:jit-cache". A clean app does not hold that fd - ART maps its own jit cache
    // and lets the mappings keep the memfd alive without an open descriptor (confirmed on device:
    // a non-injected app's /proc/<pid>/fd lists no jit-cache memfd, while an injected one lists
    // exactly this cover). The published views and the writable alias stay mapped and fully
    // usable - a mapping keeps the memfd alive on its own - so hooks installed later still patch
    // through the writable alias. Idempotent. Any cover pass that runs after this finds fd_ < 0
    // (reserve) / usable_ == false (ready) and takes the anonymous path, the same fallback used
    // when policy refuses an executable memfd, so sealing never crashes and never leaves a range
    // uncovered: at worst a late range is anonymous instead of memfd-backed. A fork reopens its
    // own cover through ready()/drop_inherited as before, unaffected by a parent's seal.
    void seal() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        usable_ = false;
    }

private:
    CoverImage() = default;
    CoverImage(const CoverImage &) = delete;
    CoverImage &operator=(const CoverImage &) = delete;

    // Forget a parent's cover. Its descriptor is closed only in this process; the parent's
    // mappings keep their own reference to the memfd, so nothing already published moves.
    void drop_inherited() {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
        usable_ = false;
        length_ = 0;
        data_next_ = 0;
        exec_next_ = kCoverExecRegion;
    }

    bool open() {
        const int fd = static_cast<int>(syscall(__NR_memfd_create, kCoverMemfdName, MFD_CLOEXEC));
        if (fd < 0) {
            PLOGE("maps-cover: memfd_create failed");
            return false;
        }
        // The one permission this path needs that the anonymous path does not: mapping the
        // descriptor executable, and shared at that. SELinux decides it at mmap, so a refusal
        // surfaces here, with nothing of any target touched yet and the anonymous path still
        // available for every range. The probe sits at the executable region's own offset,
        // which is where the real mappings will be.
        const size_t pg = page_size();
        if (pg == 0 || ftruncate(fd, kCoverExecRegion + static_cast<off_t>(pg)) != 0) {
            PLOGE("maps-cover: ftruncate for the probe failed");
            ::close(fd);
            return false;
        }
        void *probe = mmap(nullptr, pg, PROT_READ | PROT_EXEC, MAP_SHARED, fd, kCoverExecRegion);
        if (probe == MAP_FAILED) {
            PLOGE("maps-cover: policy refuses an executable memfd mapping, using anonymous");
            ::close(fd);
            return false;
        }
        munmap(probe, pg);
        fd_ = fd;
        length_ = kCoverExecRegion + static_cast<off_t>(pg);
        LOGV("maps-cover: executable memfd probe ok, cover ready (fd=%d)", fd);
        return true;
    }

    int fd_ = -1;
    pid_t owner_ = 0;
    bool tried_ = false;
    bool usable_ = false;
    off_t length_ = 0;
    off_t data_next_ = 0;
    off_t exec_next_ = kCoverExecRegion;
};

// Replacement cut from the process's cover memfd. The bytes are written through a shared view
// at a scratch address, which is dropped again, and the published view is mapped MAP_SHARED
// from the same offset, which is the shape ART's own code cache has.
static bool replace_from_cover(CoverImage &cover, const MapRange &r, int final_prot, Scrub scrub) {
    const size_t size = r.end - r.start;
    void *addr = reinterpret_cast<void *>(r.start);
    off_t off = 0;
    if (!cover.reserve(size, (final_prot & PROT_EXEC) != 0, &off)) {
        LOGV("maps-cover: reserve failed (region full?) size=%zu exec=%d", size,
             (final_prot & PROT_EXEC) != 0);
        return false;
    }

    void *fill = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, cover.fd(), off);
    if (fill == MAP_FAILED) {
        PLOGE("maps-cover: writable view at offset %lld failed", static_cast<long long>(off));
        return false;
    }
    const bool copied = copy_scrubbed(r, fill, scrub);
    munmap(fill, size);
    if (!copied) return false;

    void *copy = mmap(nullptr, size, final_prot, MAP_SHARED, cover.fd(), off);
    if (copy == MAP_FAILED) {
        PLOGE("maps-cover: shared view at offset %lld failed", static_cast<long long>(off));
        return false;
    }
    if (final_prot & PROT_EXEC) {
        __builtin___clear_cache(reinterpret_cast<char *>(copy),
                                reinterpret_cast<char *>(copy) + size);
    }
    if (!publish_over(copy, r, final_prot)) return false;
    // Only the executable view is named, as only ART's is: a kernel that supports naming shmem
    // then prints "[anon_shmem:dalvik-jit-code-cache]" for it and the memfd's own path for the
    // rest, which is line for line what a clean process shows. On a kernel without it the
    // prctl fails, the line keeps the path, and that is what ART's own view shows there too.
    if (final_prot & PROT_EXEC) {
        prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, addr, size, cover_name(final_prot));
    }
    finish_executable(r);
    return true;
}

// Replacement cut from anonymous memory: the path every build had before memfd_cover, and the
// one a run falls back to when the cover is off or the policy refuses it.
static bool replace_with_anon(const MapRange &r, int final_prot, Scrub scrub) {
    const size_t size = r.end - r.start;
    void *addr = reinterpret_cast<void *>(r.start);

    // The scratch copy only needs RW to receive the copy below.
    void *copy = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (copy == MAP_FAILED) {
        LOGV("maps-spoof: mmap preflight failed for [%p, %p]", addr,
             reinterpret_cast<void *>(r.end));
        return false;
    }
    if (!copy_scrubbed(r, copy, scrub)) {
        munmap(copy, size);
        return false;
    }
    if (final_prot & PROT_EXEC) {
        // Flush the newly copied pages to PoU before mprotect/mremap publishes them at `addr`,
        // so no thread can fetch stale data before the post-mremap invalidation completes.
        __builtin___clear_cache(reinterpret_cast<char *>(copy),
                                reinterpret_cast<char *>(copy) + size);
    }
    // Apply the final permissions while the copy is still at its own, harmless address: an
    // execmem denial surfaces here, before the original mapping is touched at all. This also
    // folds in the optional write-bit drop, scoped to exactly the range this call matched and
    // is about to replace anyway - never a fresh scan of /proc/self/maps for "any RWX entry",
    // which would also catch other subsystems' legitimate RWX mappings (ART's JIT cache, a GPU
    // shader compiler cache) that have nothing to do with our module. Downgrading one of those
    // breaks its owner the next time it writes to memory it still believes is writable.
    if (mprotect(copy, size, final_prot) != 0) {
        PLOGE("maps-spoof: set replacement permissions failed [%p, %p]", addr,
              reinterpret_cast<void *>(r.end));
        munmap(copy, size);
        return false;
    }
    if (!publish_over(copy, r, final_prot)) return false;

    // The mremap already removed the file path from /proc/self/maps. What the range is called
    // from here on is cover_name's decision; a null name leaves it unnamed. Never
    // "dalvik-DEX data" on executable pages: DEX data is never executable, and the pairing is
    // an immediate detection on its own.
    prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, addr, size, cover_name(final_prot));
    finish_executable(r);
    return true;
}

static int anonymize_ranges(const MapRange *ranges, int nr, bool clear_write_permission = false,
                            Scrub scrub = Scrub::kHeader) {
    const bool want_cover = config_memfd_cover();
    // Diagnostics only: LOGV compiles to nothing under NDEBUG, so the release build is byte for
    // byte what it was before this instrumentation (the installed-size budget and the reproducible
    // job both depend on that). The debug build keeps the lines and prints the cover decision.
    LOGV("maps-cover: anonymize nr=%d want_cover=%d", nr, want_cover);
    int done = 0;
    for (int i = 0; i < nr; ++i) {
        if (ranges[i].end <= ranges[i].start) continue;
        const int final_prot = final_prot_of(ranges[i], clear_write_permission);
        // One memfd serves the whole process, so adjacent ranges of the same kind land at
        // adjacent offsets in it and there is nothing to group: what v4.6 grouped runs for was
        // to make the segments of one image share an inode, and now they all do.
        if (want_cover && CoverImage::instance().ready() &&
            replace_from_cover(CoverImage::instance(), ranges[i], final_prot, scrub)) {
            LOGV("maps-cover: range[%d] prot=%d -> COVER", i, final_prot);
            ++done;
            continue;
        }
        LOGV("maps-cover: range[%d] prot=%d -> ANON (want_cover=%d)", i, final_prot, want_cover);
        if (replace_with_anon(ranges[i], final_prot, scrub)) ++done;
    }
    return done;
}

struct LoadedObjectScan {
    uintptr_t address = 0;
    MapRange ranges[64]{};
    int count = 0;
};

static void add_loaded_range(LoadedObjectScan *scan, uintptr_t start, uintptr_t end, int prot) {
    if (scan->count >= static_cast<int>(std::size(scan->ranges)) || end <= start) return;
    scan->ranges[scan->count++] = {start, end, prot};
}

static int collect_loaded_object(dl_phdr_info *info, size_t, void *data) {
    auto *scan = static_cast<LoadedObjectScan *>(data);
    const size_t pg = page_size();
    if (pg == 0) return 0;

    bool contains = false;
    for (size_t i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) &ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD) continue;
        uintptr_t start = elf_runtime_address(info->dlpi_addr, ph.p_vaddr);
        if (ph.p_memsz > UINTPTR_MAX - start) continue;
        if (scan->address >= start && scan->address < start + ph.p_memsz) {
            contains = true;
            break;
        }
    }
    if (!contains) return 0;

    uintptr_t relro_start = 0;
    uintptr_t relro_end = 0;
    for (size_t i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) &ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_GNU_RELRO) continue;
        uintptr_t start = elf_runtime_address(info->dlpi_addr, ph.p_vaddr);
        if (ph.p_memsz > UINTPTR_MAX - start ||
            start + ph.p_memsz > UINTPTR_MAX - (pg - 1))
            continue;
        relro_start = page_down(start, pg);
        relro_end = page_up(start + ph.p_memsz, pg);
        break;
    }

    for (size_t i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) &ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD || ph.p_filesz == 0) continue;
        uintptr_t file_start = elf_runtime_address(info->dlpi_addr, ph.p_vaddr);
        if (ph.p_filesz > UINTPTR_MAX - file_start ||
            file_start + ph.p_filesz > UINTPTR_MAX - (pg - 1))
            continue;
        uintptr_t start = page_down(file_start, pg);
        uintptr_t end = page_up(file_start + ph.p_filesz, pg);
        int prot = (ph.p_flags & PF_R ? PROT_READ : 0) |
                   (ph.p_flags & PF_W ? PROT_WRITE : 0) |
                   (ph.p_flags & PF_X ? PROT_EXEC : 0);

        uintptr_t protected_start = std::max(start, relro_start);
        uintptr_t protected_end = std::min(end, relro_end);
        if (relro_end <= relro_start || protected_end <= protected_start) {
            add_loaded_range(scan, start, end, prot);
            continue;
        }
        add_loaded_range(scan, start, protected_start, prot);
        add_loaded_range(scan, protected_start, protected_end, prot & ~PROT_WRITE);
        add_loaded_range(scan, protected_end, end, prot);
    }
    return 1;
}

static int normalize_loaded_ranges(MapRange *ranges, int count) {
    std::sort(ranges, ranges + count, [](const MapRange &a, const MapRange &b) {
        return a.start < b.start || (a.start == b.start && a.end < b.end);
    });
    int output = 0;
    for (int i = 0; i < count; ++i) {
        MapRange range = ranges[i];
        if (output > 0 && range.start < ranges[output - 1].end)
            range.start = ranges[output - 1].end;
        if (range.end <= range.start)
            continue;
        if (output > 0 && ranges[output - 1].end == range.start &&
            ranges[output - 1].prot == range.prot) {
            ranges[output - 1].end = range.end;
            continue;
        }
        ranges[output++] = range;
    }
    return output;
}

int spoof_loaded_object_maps(uintptr_t address, bool private_only) {
    (void) private_only;
    if (address == 0) return 0;
#if defined(__arm__)
    address &= ~static_cast<uintptr_t>(1);
#endif
    LoadedObjectScan scan;
    scan.address = address;
    if (dl_iterate_phdr(collect_loaded_object, &scan) == 0 || scan.count == 0)
        return 0;
    scan.count = normalize_loaded_ranges(scan.ranges, scan.count);
    int done = anonymize_ranges(scan.ranges, scan.count);
    LOGV("maps-spoof: anonymized %d/%d loaded-object segment(s) for addr %p", done,
         scan.count, reinterpret_cast<void *>(address));
    return done;
}

// Anonymize this process's mappings of one dev:inode. Shared by spoof_fd_maps (identity read
// from a live descriptor) and spoof_module_maps (identities captured at load). A module memfd's
// mapping keeps its dev:inode in /proc/<pid>/maps after the descriptor is closed and the name
// turns "(deleted)", so matching on identity needs no compiled-in name and survives a per-boot
// or cross-version memfd name.
// One pass over /proc/self/maps covers all `count` identities (it was one pass per module).
static int anonymize_by_identity(const MapIdentity *ids, size_t count, bool private_only,
                                 bool clear_write_permission) {
    MapRange ranges[64];
    int nr = 0;
    LineReader maps("/proc/self/maps");
    const char *line;
    while (nr < 64 && (line = maps.next()) != nullptr) {
        unsigned long start = 0, end = 0;
        unsigned int dev_major = 0, dev_minor = 0;
        uint64_t inode = 0;  // wider than unsigned long on the 32-bit ABIs
        char perms[5] = {};
        if (sscanf(line, "%lx-%lx %4s %*s %x:%x %" SCNu64, &start, &end, perms,
                   &dev_major, &dev_minor, &inode) != 6)
            continue;
        const dev_t dev = makedev(dev_major, dev_minor);
        size_t i = 0;
        while (i < count && (ids[i].dev != dev || ids[i].ino != static_cast<ino_t>(inode))) ++i;
        if (i == count) continue;
        if (private_only && perms[3] != 'p')
            continue;
        int prot = (perms[0] == 'r' ? PROT_READ : 0) |
                   (perms[1] == 'w' ? PROT_WRITE : 0) |
                   (perms[2] == 'x' ? PROT_EXEC : 0);
        ranges[nr++] = {start, end, prot};
    }

    // Scrub::kHeader, never kHeaderAndPhdrs: a module's soinfo can still be live and
    // dl_iterate_phdr would hand a walker its zeroed program headers (same choice the former
    // name-based path made through spoof_virtual_maps with scrub_phdrs=false).
    return anonymize_ranges(ranges, nr, clear_write_permission, Scrub::kHeader);
}

int spoof_fd_maps(int fd, bool private_only) {
    struct stat st{};
    if (fd < 0 || fstat(fd, &st) != 0) return 0;
    const MapIdentity id{static_cast<dev_t>(st.st_dev), static_cast<ino_t>(st.st_ino)};
    int done = anonymize_by_identity(&id, 1, private_only, /*clear_write_permission=*/false);
    LOGV("maps-spoof: anonymized %d segment(s) for fd=%d", done, fd);
    return done;
}

int spoof_virtual_maps(const char *path_substr, bool private_only, bool clear_write_permission,
                       bool scrub_phdrs) {
    if (path_substr == nullptr || path_substr[0] == '\0') return 0;
    MapRange ranges[64];
    int nr = 0;

    LineReader maps("/proc/self/maps");
    const char *line;
    while (nr < 64 && (line = maps.next()) != nullptr) {
        if (strstr(line, path_substr) == nullptr) continue;
        unsigned long start = 0, end = 0;
        char perms[5] = {};
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) != 3) continue;
        if (private_only && perms[3] != 'p') continue;
        int prot = (perms[0] == 'r' ? PROT_READ : 0) |
                   (perms[1] == 'w' ? PROT_WRITE : 0) |
                   (perms[2] == 'x' ? PROT_EXEC : 0);
        ranges[nr++] = {start, end, prot};
    }

    int done = anonymize_ranges(ranges, nr, clear_write_permission,
                                scrub_phdrs ? Scrub::kHeaderAndPhdrs : Scrub::kHeader);
    LOGV("maps-spoof: anonymized %d/%d segment(s) matching '%s'", done, nr, path_substr);
    return done;
}


void spoof_module_maps(const MapIdentity *ids, size_t count, bool clear_write_permission) {
    // Match our module mappings by the dev:inode captured when each module was loaded
    // (HookContext::module_map_identity), not by a compiled-in "/memfd:<name>" needle. The
    // daemon gives these memfds a per-boot name (zygiskd.c), so there is no fixed, public,
    // fork-specific string in /proc/<pid>/maps for a detector to key on; the identity is the
    // same whatever the daemon called the memfd, which also keeps the scrub correct when a hot
    // install leaves an older Zygote's injector resident over a newer daemon. On kernels
    // without memfd_create the daemon hands out an unlinked work-directory file instead; its
    // mapping carries the same dev:inode, so this one path covers it too (NyaZygisk c624e58),
    // and the former "/.<name>." fallback needle is no longer needed.
    //
    // clear_write_permission is forwarded straight into the same anonymize pass that matched
    // these identities, so the write bit is only ever dropped from a range we just verified is
    // one of our module's own (memfd-derived) mappings — never from a fresh, unscoped
    // /proc/self/maps rescan for "any RWX entry", which would also catch other subsystems'
    // legitimate RWX mappings (ART's JIT cache, a GPU shader compiler cache, ...).
    //
    // A pass takes at most 64 ranges; a full pass anonymized them all, so they no longer match
    // and the next pass finds the rest.
    if (ids == nullptr || count == 0) return;
    while (anonymize_by_identity(ids, count, /*private_only=*/true, clear_write_permission) == 64) {
    }
}

// Call once this process has finished covering (after the final self-spoof): closes the cover
// memfd descriptor so /proc/<pid>/fd stops listing an open "/memfd:jit-cache" that a clean app
// never holds. Safe to call even when the cover was never used or is already sealed.
void seal_cover() { CoverImage::instance().seal(); }

void spoof_zygote_fossil(char *search_from, char *search_to, const char *anchor) {
    Fossil::MountArgv suspicious_fossil = Fossil::MountArgv::find(search_from, search_to);
    if (!suspicious_fossil.isValid()) {
        LOGV("no valid fossil found on the stack");
        return;
    }
    suspicious_fossil.dump("current fossil");

    if (suspicious_fossil.getTarget().find(anchor) != std::string::npos) {
        LOGV("stack fossil appears to be the legitimate 'ref_profiles' entry");
        return;
    }

    auto mount_entries = Fossil::parseMountInfo();
    std::optional<Fossil::MountInfoEntry> clean_template_opt;
    for (size_t i = 1; i < mount_entries.size(); ++i) {
        if (mount_entries[i - 1].target.find(anchor) != std::string::npos &&
            mount_entries[i].is_suspicious) {
            clean_template_opt = mount_entries[i - 1];
            break;
        }
    }
    if (!clean_template_opt) {
        LOGV("no suspicious mount was found in mountinfo to identify a template");
        return;
    }
    const Fossil::MountInfoEntry &clean_entry = *clean_template_opt;
    LOGV("using preceding entry as the clean spoof template: '%s'", clean_entry.target.c_str());

    Fossil::MountInfoEntry bounded_entry = clean_entry;
    const size_t available_slot = suspicious_fossil.getFossilSize() + suspicious_fossil.getRemnantSize();
    const size_t max_until_end = static_cast<size_t>(search_to - suspicious_fossil.getStartAddress());
    const size_t max_capacity = std::min(available_slot, max_until_end);

    Fossil::MountArgv clean_fossil_to_write(bounded_entry, suspicious_fossil.getStartAddress(),
                                            suspicious_fossil.getBaseFlags());
    if (clean_fossil_to_write.getFossilSize() > max_capacity) {
        bounded_entry.mount_options = "rw,seclabel,relatime";
        clean_fossil_to_write = Fossil::MountArgv(bounded_entry, suspicious_fossil.getStartAddress(),
                                                  suspicious_fossil.getBaseFlags());
    }

    suspicious_fossil.cleanMemory();
    if (clean_fossil_to_write.getFossilSize() <= max_capacity) {
        clean_fossil_to_write.dump("spoofed fossil");
        clean_fossil_to_write.writeToMemory();
    } else {
        LOGW("spoofed fossil (%zu bytes) exceeds stack slot (%zu bytes), zeroed suspicious fossil only",
             clean_fossil_to_write.getFossilSize(), max_capacity);
    }
}
