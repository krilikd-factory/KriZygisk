#include "zn_hook.hpp"

#include <dlfcn.h>
#include <pthread.h>
#include <linux/memfd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#if defined(__riscv)
#include <dobby_compat.h>
#else
#include <bytehook.h>
#include <dobby.h>
#include <yukiplt.h>
#endif

#include <lsplt.hpp>

#include "config_prop.hpp"
#include "quiesce.hpp"
#include "zn_chain.hpp"
// LSPlt's ELF reader: the slot set LSPlt itself would patch for a symbol.
#include "../external/lsplt/lsplt/src/main/jni/elf_util.hpp"

#include "elf_util.h"
#include "linker.hpp"
#include "../linker/vma_name.hpp"
#include "logging.hpp"
#include "zygisk.hpp"

namespace zn::hook {

namespace {

std::atomic<PltEngine> g_plt_engine{PltEngine::kYukiPlt};
std::atomic<bool> g_plt_engine_initialized{false};

#ifndef __riscv
std::atomic<bool> g_yukiplt_used{false};
// pthread_once rather than std::call_once: same once-only semantics without libc++'s
// __call_once (its own mutex and condition variable) in the binary.
pthread_once_t g_bytehook_init_once = PTHREAD_ONCE_INIT;
int g_bytehook_init_result = -1;

bool bytehookInit() {
    pthread_once(&g_bytehook_init_once, [] {
        g_bytehook_init_result = bytehook_init(BYTEHOOK_MODE_MANUAL, false);
        if (g_bytehook_init_result == 0) {
            LOGD("ZN hook: ByteHook engine initialized successfully");
            Dl_info dli{};
            if (dladdr(reinterpret_cast<const void*>(&bytehookInit), &dli) != 0 &&
                dli.dli_fname != nullptr && dli.dli_fname[0] != '\0') {
                bytehook_add_ignore(dli.dli_fname);
            }
        }
    });
    if (g_bytehook_init_result != 0) {
        LOGE("ZN hook: bytehook_init failed: %d", g_bytehook_init_result);
        return false;
    }
    return true;
}

extern "C" void bytehookHookedCallback(bytehook_stub_t stub, int status_code,
                                       const char* caller_path_name, const char* sym_name,
                                       void* new_func, void* prev_func, void* arg) {
    (void)stub;
    (void)caller_path_name;
    (void)sym_name;
    (void)new_func;
    // Handle both ORIG_ADDR (fired before the GOT write) and OK (after) so the
    // dispatch slot is populated before any concurrent caller can enter the hook.
    if ((status_code == BYTEHOOK_STATUS_CODE_ORIG_ADDR ||
         status_code == BYTEHOOK_STATUS_CODE_OK) &&
        prev_func != nullptr) {
        auto* out = static_cast<void**>(arg);
        // *out may already hold the value zn_hook read from the slot beforehand; the
        // value ByteHook observed itself takes precedence.
        if (out != nullptr) {
            __atomic_store_n(out, prev_func, __ATOMIC_RELEASE);
        }
    }
}
#endif

// Dobby writes code only through DobbyCodePatch; marking the target lets the wrapped
// DobbyCodePatch (quiesce.cpp) hold the other threads outside it while the bytes change,
// and tell here when a patch was refused: Dobby itself reports success either way.
static bool dobby_destroy_quiesced(void* target) {
    quiesce::ScopedTarget scope(target);
    return DobbyDestroy(target) == RT_SUCCESS && !scope.refused();
}

// A Dobby inline hook relocates the target's overwritten prologue into a trampoline inside a Dobby
// code arena, which Dobby maps as anonymous executable memory with no VMA name - an "r-xp, no file,
// no name" region, the one two-field test a maps scanner needs, since ART names every executable
// region it owns (linker/vma_name.hpp). *orig points into that arena after a successful hook, so
// name the page holding it the way ART names its JIT code. Done from here, not inside Dobby: Dobby
// is a submodule the build takes verbatim from its pinned commit, so a change there would not ship.
static void name_dobby_trampoline(dobby_dummy_func_t* orig) {
    if (orig == nullptr || *orig == nullptr) return;
    const long raw_pg = sysconf(_SC_PAGESIZE);
    const size_t pg = raw_pg > 0 ? static_cast<size_t>(raw_pg) : 4096;
    const auto addr = reinterpret_cast<uintptr_t>(*orig) & ~(static_cast<uintptr_t>(pg) - 1);
    linker_vma::SetName(reinterpret_cast<void*>(addr), pg, linker_vma::kCodeName);
}

static bool dobby_hook_quiesced(void* target, dobby_dummy_func_t replace, dobby_dummy_func_t* orig) {
    {
        quiesce::ScopedTarget scope(target);
        if (DobbyHook(target, replace, orig) != RT_SUCCESS) return false;
        if (!scope.refused()) {
            name_dobby_trampoline(orig);
            return true;
        }
    }
    // Nothing was written to the target (a refusal stops every later patch of its scope),
    // so forgetting Dobby's record of the hook is the whole rollback.
    dobby_destroy_quiesced(target);
    return false;
}

// ---------------------------------------------------------------------------
// Paired RX / RW Tail-Jump Stub Pool
//
// Each slab maps 2 contiguous pages:
//   [base,      base + pg) : immutable PROT_READ | PROT_EXEC dispatch stubs
//   [base + pg, base + 2pg): permanently PROT_READ | PROT_WRITE void* target slots
//
// Every stub performs an ABI-transparent tail jump to *slot (preserving all
// argument/FP registers, stack layout, and return address). Updating a chain
// head or next link is a single atomic pointer store on the RW page — no
// mprotect, no W+X pages, and no icache flush on subsequent hooks/unhooks.
// Slabs are intentionally retained for process lifetime so in-flight threads
// executing a stub can never fault after an unhook.
// ---------------------------------------------------------------------------

struct StubSlot {
    void* code = nullptr;
    void** data = nullptr;

    explicit operator bool() const { return code != nullptr && data != nullptr; }
};

class StubPool {
public:
    static constexpr size_t kSlotSize = 16;

    static StubSlot alloc(void* initial_target) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (slabs_.empty() || slabs_.back().next_idx >= slabs_.back().capacity) {
            if (!allocateSlabLocked()) {
                return {};
            }
        }
        Slab& slab = slabs_.back();
        const size_t idx = slab.next_idx++;
        StubSlot slot;
        slot.code = reinterpret_cast<void*>(slab.code_base + idx * kSlotSize);
        slot.data = reinterpret_cast<void**>(slab.data_base) + idx;
        __atomic_store_n(slot.data, initial_target, __ATOMIC_RELEASE);
        return slot;
    }

    static size_t slabCount() {
        std::lock_guard<std::mutex> lk(mutex_);
        return slabs_.size();
    }

private:
    struct Slab {
        uintptr_t code_base = 0;
        uintptr_t data_base = 0;
        size_t capacity = 0;
        size_t next_idx = 0;
    };

    static bool emitTailJump(uint8_t* code, uintptr_t code_addr, uintptr_t data_addr) {
#if defined(__aarch64__)
        const int64_t delta = static_cast<int64_t>(data_addr) - static_cast<int64_t>(code_addr + 8);
        if ((delta & 3) != 0 || delta < -(1LL << 20) || delta >= (1LL << 20)) {
            return false;
        }
        const uint32_t imm19 = static_cast<uint32_t>(delta >> 2) & 0x7ffffu;
        const uint32_t insns[4] = {
            0xd50324dfu,                     // bti jc (NOP without FEAT_BTI)
            0xd50339bfu,                     // dmb ishld (orders GOT load before slot load)
            0x58000010u | (imm19 << 5),      // ldr x16, [pc, #delta]
            0xd61f0200u,                     // br  x16 (BTI-c compatible)
        };
        memcpy(code, insns, sizeof(insns));
        return true;
#elif defined(__arm__)
        (void)code_addr;
        // ARM-mode interworking stub: reaches any 32-bit data_addr regardless of page size
        // and branches cleanly to both ARM (bit0=0) and Thumb (bit0=1) targets.
        const uint32_t insns[4] = {
            0xe59fc004u,                          // ldr ip, [pc, #4]  (loads data_addr at +12)
            0xe59cc000u,                          // ldr ip, [ip, #0]  (loads *data_addr)
            0xe12fff1cu,                          // bx  ip
            static_cast<uint32_t>(data_addr),     // .word data_addr
        };
        memcpy(code, insns, sizeof(insns));
        return true;
#elif defined(__x86_64__)
        const int64_t disp = static_cast<int64_t>(data_addr) - static_cast<int64_t>(code_addr + 10);
        if (disp < INT32_MIN || disp > INT32_MAX) {
            return false;
        }
        const int32_t disp32 = static_cast<int32_t>(disp);
        memset(code, 0x90, kSlotSize);
        code[0] = 0xf3;  // endbr64
        code[1] = 0x0f;
        code[2] = 0x1e;
        code[3] = 0xfa;
        code[4] = 0xff;  // jmp qword ptr [rip + disp32]
        code[5] = 0x25;
        memcpy(code + 6, &disp32, sizeof(disp32));
        return true;
#elif defined(__i386__)
        (void)code_addr;
        const uint32_t abs_addr = static_cast<uint32_t>(data_addr);
        memset(code, 0x90, kSlotSize);
        code[0] = 0xff;  // jmp dword ptr [abs_addr]
        code[1] = 0x25;
        memcpy(code + 2, &abs_addr, sizeof(abs_addr));
        return true;
#elif defined(__riscv) && __riscv_xlen == 64
        const int64_t delta = static_cast<int64_t>(data_addr) - static_cast<int64_t>(code_addr);
        if (delta < -(1LL << 31) || delta >= (1LL << 31) - 0x800) {
            return false;
        }
        const int32_t hi20 = static_cast<int32_t>((delta + 0x800) & ~0xfffLL);
        const int32_t lo12 = static_cast<int32_t>(delta - hi20);
        const uint32_t insns[4] = {
            static_cast<uint32_t>(hi20) | (6u << 7) | 0x17u,                        // auipc t1, hi20
            ((static_cast<uint32_t>(lo12) & 0xfffu) << 20) | (6u << 15) | (3u << 12) |
                (6u << 7) | 0x03u,                                                  // ld t1, lo12(t1)
            (6u << 15) | 0x67u,                                                     // jr t1
            0x00000013u,                                                            // nop
        };
        memcpy(code, insns, sizeof(insns));
        return true;
#else
        (void)code;
        (void)code_addr;
        (void)data_addr;
        return false;
#endif
    }

    static bool mapCodeViaMemfd(uintptr_t code_base, size_t pg) {
        int mfd = static_cast<int>(syscall(__NR_memfd_create, "data-code-cache", MFD_CLOEXEC));
        if (mfd < 0) {
            PLOGE("ZN hook: memfd_create for stub slab failed");
            return false;
        }
        const auto* src = reinterpret_cast<const uint8_t*>(code_base);
        size_t written = 0;
        while (written < pg) {
            ssize_t n = write(mfd, src + written, pg - written);
            if (n > 0) {
                written += static_cast<size_t>(n);
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                PLOGE("ZN hook: write stub slab memfd failed");
                close(mfd);
                return false;
            }
        }
        void* rx = mmap(reinterpret_cast<void*>(code_base), pg, PROT_READ | PROT_EXEC,
                        MAP_PRIVATE | MAP_FIXED, mfd, 0);
        close(mfd);
        if (rx == MAP_FAILED) {
            PLOGE("ZN hook: mmap(PROT_READ|PROT_EXEC) stub slab memfd failed");
            return false;
        }
        __builtin___clear_cache(reinterpret_cast<char*>(code_base),
                                reinterpret_cast<char*>(code_base + pg));
        return true;
    }

    static bool allocateSlabLocked() {
        long raw_pg = sysconf(_SC_PAGESIZE);
        const size_t pg = raw_pg > 0 ? static_cast<size_t>(raw_pg) : 4096;
        void* mem = mmap(nullptr, pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mem == MAP_FAILED) {
            PLOGE("ZN hook: mmap stub slab failed");
            return false;
        }

        const uintptr_t code_base = reinterpret_cast<uintptr_t>(mem);
        const uintptr_t data_base = code_base + pg;
        const size_t cap_code = pg / kSlotSize;
        const size_t cap_data = pg / sizeof(void*);
        const size_t capacity = cap_code < cap_data ? cap_code : cap_data;

        for (size_t i = 0; i < capacity; ++i) {
            const uintptr_t caddr = code_base + i * kSlotSize;
            const uintptr_t daddr = data_base + i * sizeof(void*);
            if (!emitTailJump(reinterpret_cast<uint8_t*>(caddr), caddr, daddr)) {
                munmap(mem, pg * 2);
                LOGE("ZN hook: failed to emit tail-jump stub");
                return false;
            }
        }

        __builtin___clear_cache(reinterpret_cast<char*>(code_base),
                                reinterpret_cast<char*>(code_base + pg));

        if (mprotect(reinterpret_cast<void*>(code_base), pg, PROT_READ | PROT_EXEC) != 0) {
            // Restricted domains such as system_server deny anonymous execmem; fall back to
            // a file-backed RX mapping from a closed memfd ("data-code-cache"; not ART's
            // "jit-cache", which tools check as a singleton per process) while preserving
            // the adjacent anonymous RW slot page at code_base + pg.
            if (!mapCodeViaMemfd(code_base, pg)) {
                munmap(mem, pg * 2);
                return false;
            }
        } else {
            // Anonymous execmem was allowed (the common app case), so the RX stub page stays an
            // anonymous mapping. Left nameless it is "r-xp, no file, no name" - the one two-field
            // test a maps scanner needs, since ART names every executable region it owns
            // (linker/vma_name.hpp). Give it the name ART gives its JIT code, as the custom linker
            // does for the images it maps; the adjacent RW slot page at code_base + pg takes the
            // data-region name. The memfd fallback above is file-backed and needs no prctl.
            linker_vma::SetName(reinterpret_cast<void*>(code_base), pg, linker_vma::kCodeName);
            linker_vma::SetName(reinterpret_cast<void*>(data_base), pg, linker_vma::kDataName);
        }

        register_cfi_unchecked(code_base, pg);

        slabs_.push_back(Slab{code_base, data_base, capacity, 0});
        LOGV("ZN hook: allocated RX/RW stub slab at %p (capacity=%zu)", mem, capacity);
        return true;
    }

    static inline std::mutex mutex_;
    static inline std::vector<Slab> slabs_;
};

// ---------------------------------------------------------------------------
// Caller DSO identification (for out-of-order inlineUnhook)
// ---------------------------------------------------------------------------

struct DsoIdentity {
    enum class Kind { kNone, kCustomImage, kDlBase, kMapInode, kMapRange };
    Kind kind = Kind::kNone;
    uintptr_t a = 0;
    uintptr_t b = 0;

    bool valid() const { return kind != Kind::kNone; }
    bool operator==(const DsoIdentity& o) const { return kind == o.kind && a == o.a && b == o.b; }
};

DsoIdentity identifyDso(const void* ptr, const std::vector<znn::MapEntry>* cached_maps) {
    if (!ptr) return {};
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
#if defined(__arm__)
    addr &= ~uintptr_t{1};
#endif

    if (auto img = linker::FindImageByAddress(reinterpret_cast<const void*>(addr))) {
        return {DsoIdentity::Kind::kCustomImage, img->map_start(), img->size()};
    }

    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(addr), &info) != 0 && info.dli_fbase != nullptr) {
        return {DsoIdentity::Kind::kDlBase, reinterpret_cast<uintptr_t>(info.dli_fbase), 0};
    }

    std::vector<znn::MapEntry> local_maps;
    const auto& maps = cached_maps ? *cached_maps : (local_maps = znn::parseMaps("self"));
    for (const auto& m : maps) {
        if (addr >= m.start && addr < m.end) {
            if (m.inode != 0) {
                return {DsoIdentity::Kind::kMapInode, static_cast<uintptr_t>(m.dev),
                        static_cast<uintptr_t>(m.inode)};
            }
            return {DsoIdentity::Kind::kMapRange, m.start, m.end};
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Inline Hook Chain Manager
// ---------------------------------------------------------------------------

struct InlineNode {
    void* handler = nullptr;
    StubSlot next_slot;
};

struct InlineChain {
    void* raw_target = nullptr;
    void* real_orig = nullptr;
    StubSlot head_slot;
    // Front = most recently installed hook (invoked first by head_slot). A chain is a few
    // nodes deep and nothing keeps a pointer into it, so a vector does what a deque did.
    std::vector<InlineNode> nodes;
};

std::mutex g_inline_mutex;
ChainMap<uintptr_t, InlineChain> g_inline_chains;

uintptr_t normalizeTargetKey(void* target) {
    uintptr_t key = reinterpret_cast<uintptr_t>(target);
#if defined(__arm__)
    key &= ~uintptr_t{1};
#endif
    return key;
}

// ---------------------------------------------------------------------------
// PLT image identity
//
// (dev, inode) alone does not identify an image: libraries stored uncompressed in
// one APK share it (each is mapped at its own file offset), and a library reloaded
// after dlclose keeps it. A PltImage is one loaded instance: the address and file
// offset of its ELF header, and the extent its PT_LOAD segments cover. Everything
// is derived from one /proc/self/maps snapshot per pltHook call.
// ---------------------------------------------------------------------------

struct PltImage {
    dev_t dev = 0;
    ino_t inode = 0;
    uintptr_t header = 0;         // address of this load's ELF header
    uintptr_t header_offset = 0;  // file offset of that header (non-zero inside an APK)
    uintptr_t end = 0;            // end of the address range its PT_LOAD segments cover
    std::string path;
    bool lsplt_ok = false;                   // header mapping is one LSPlt can match
    std::vector<lsplt::MapInfo> lsplt_maps;  // this load's mappings only
};

enum class ImageStatus { kOk, kNotMapped, kAnonymous, kCustomImage, kNoElfHeader };

const char* imageStatusText(ImageStatus s) {
    switch (s) {
    case ImageStatus::kOk:
        return "ok";
    case ImageStatus::kNotMapped:
        return "address is not mapped";
    case ImageStatus::kAnonymous:
        return "image is not file-backed (anonymous mapping); PLT hooks need a file image";
    case ImageStatus::kCustomImage:
        return "image was loaded by the custom linker; PLT hooks on such images are unsupported";
    case ImageStatus::kNoElfHeader:
        return "no ELF header found for this load";
    }
    return "unknown";
}

bool hasElfMagic(const znn::MapEntry& m) {
    return (m.perms & PROT_READ) != 0 && m.end - m.start >= SELFMAG &&
           memcmp(reinterpret_cast<const void*>(m.start), ELFMAG, SELFMAG) == 0;
}

// PT_LOAD layout of the ELF whose header is mapped at the start of `hdr`, relative to
// that header (which is the start of the first, offset-0 segment).
struct LoadSegment {
    uintptr_t rel_lo, rel_hi;  // page-rounded, relative to the header address
    uintptr_t file_lo;         // page-floored p_offset
};

bool readLayout(const znn::MapEntry& hdr, std::vector<LoadSegment>& segs, uintptr_t* span) {
    const auto* eh = reinterpret_cast<const ElfW(Ehdr)*>(hdr.start);
    const size_t avail = hdr.end - hdr.start;
    if (avail < sizeof(ElfW(Ehdr)) ||
        eh->e_ident[EI_CLASS] != (sizeof(void*) == 8 ? ELFCLASS64 : ELFCLASS32) ||
        eh->e_phentsize != sizeof(ElfW(Phdr)) || eh->e_phnum == 0 || eh->e_phoff > avail ||
        eh->e_phnum * sizeof(ElfW(Phdr)) > avail - eh->e_phoff) {
        return false;
    }
    const auto* ph = reinterpret_cast<const ElfW(Phdr)*>(hdr.start + eh->e_phoff);
    const long raw_pg = sysconf(_SC_PAGESIZE);
    const uintptr_t pg = raw_pg > 0 ? static_cast<uintptr_t>(raw_pg) : 4096;
    bool have = false;
    uintptr_t min_va = 0, max_va = 0;
    for (size_t i = 0; i < eh->e_phnum; ++i) {
        if (ph[i].p_type != PT_LOAD) continue;
        const uintptr_t lo = ph[i].p_vaddr & ~(pg - 1);
        const uintptr_t hi = (ph[i].p_vaddr + ph[i].p_memsz + pg - 1) & ~(pg - 1);
        if (!have || lo < min_va) min_va = lo;
        if (!have || hi > max_va) max_va = hi;
        have = true;
    }
    if (!have || max_va <= min_va) return false;
    segs.clear();
    for (size_t i = 0; i < eh->e_phnum; ++i) {
        if (ph[i].p_type != PT_LOAD) continue;
        const uintptr_t lo = ph[i].p_vaddr & ~(pg - 1);
        const uintptr_t file_hi = (ph[i].p_vaddr + ph[i].p_filesz + pg - 1) & ~(pg - 1);
        segs.push_back(LoadSegment{lo - min_va, file_hi - min_va, ph[i].p_offset & ~(pg - 1)});
    }
    *span = max_va - min_va;
    return true;
}

// Whether every mapping of this file inside [hdr.start, hdr.start + span) sits where
// the header's PT_LOAD layout puts it (anonymous mappings - gaps, .bss, a GOT page
// LSPlt replaced with a private copy - are ignored).
bool layoutMatches(const std::vector<znn::MapEntry>& maps, const znn::MapEntry& hdr,
                   const std::vector<LoadSegment>& segs, uintptr_t span) {
    const uintptr_t end = hdr.start + span;
    for (const auto& m : maps) {
        if (m.end <= hdr.start || m.start >= end) continue;
        if (m.inode == 0) continue;
        if (m.dev != hdr.dev || m.inode != hdr.inode || m.start < hdr.start) return false;
        const uintptr_t rel = m.start - hdr.start;
        bool ok = false;
        for (const auto& sg : segs) {
            if (rel >= sg.rel_lo && rel < sg.rel_hi) {
                ok = m.offset == hdr.offset + sg.file_lo + (rel - sg.rel_lo);
                if (ok) break;
            }
        }
        if (!ok) return false;
    }
    return true;
}

ImageStatus resolvePltImage(const std::vector<znn::MapEntry>& maps, uintptr_t base, PltImage& out) {
    size_t hit = SIZE_MAX;
    for (size_t i = 0; i < maps.size(); ++i) {
        if (base >= maps[i].start && base < maps[i].end) {
            hit = i;
            break;
        }
    }
    if (hit == SIZE_MAX) {
        // Callers may pass a load bias instead of an address inside the image.
        for (size_t i = 0; i < maps.size(); ++i) {
            const auto& m = maps[i];
            if (m.inode != 0 && m.start >= m.offset && base == m.start - m.offset) {
                hit = i;
                break;
            }
        }
    }
    const bool custom = linker::FindImageByAddress(reinterpret_cast<const void*>(base)) != nullptr;
    if (hit == SIZE_MAX) return custom ? ImageStatus::kCustomImage : ImageStatus::kNotMapped;
    if (maps[hit].inode == 0) return custom ? ImageStatus::kCustomImage : ImageStatus::kAnonymous;

    // The header of this load: a mapping of the same file at or below the hit that
    // starts with an ELF header whose PT_LOAD layout covers the hit and agrees with
    // every mapping of the file in that range. The layout check rejects look-alikes:
    // another library in the same APK, or a pristine GOT page LSPlt moved elsewhere
    // while hooked. Tiny libraries can map file page 0 in several segments, so the
    // system linker's own answer (dladdr) is tried first, then the nearest candidate.
    const znn::MapEntry& h0 = maps[hit];
    std::vector<LoadSegment> segs;
    size_t hdr = SIZE_MAX;
    uintptr_t span = 0;
    auto accept = [&](size_t j) {
        const auto& m = maps[j];
        if (m.dev != h0.dev || m.inode != h0.inode || m.offset > h0.offset || m.start > h0.start ||
            !hasElfMagic(m)) {
            return false;
        }
        uintptr_t sp = 0;
        if (!readLayout(m, segs, &sp) || h0.start >= m.start + sp) return false;
        if (!layoutMatches(maps, m, segs, sp)) return false;
        hdr = j;
        span = sp;
        return true;
    };
    Dl_info dl{};
    if (dladdr(reinterpret_cast<const void*>(h0.start), &dl) != 0 && dl.dli_fbase != nullptr) {
        const auto fbase = reinterpret_cast<uintptr_t>(dl.dli_fbase);
        for (size_t j = 0; j <= hit; ++j) {
            if (maps[j].start == fbase) {
                accept(j);
                break;
            }
        }
    }
    for (size_t j = hit + 1; hdr == SIZE_MAX && j-- > 0;) accept(j);
    if (hdr == SIZE_MAX) return ImageStatus::kNoElfHeader;

    const auto& h = maps[hdr];
    out.dev = h.dev;
    out.inode = h.inode;
    out.header = h.start;
    out.header_offset = h.offset;
    out.end = h.start + span;
    out.path = h.path;
    out.lsplt_ok = h.is_private && !h.path.empty() && h.path[0] != '[';
    out.lsplt_maps.clear();
    for (const auto& m : maps) {
        if (m.end <= out.header || m.start >= out.end) continue;
        if (m.inode != 0 && (m.dev != h.dev || m.inode != h.inode)) continue;
        out.lsplt_maps.push_back(
            lsplt::MapInfo{m.start, m.end, m.perms, m.is_private, m.offset, m.dev, m.inode, m.path});
    }
    return ImageStatus::kOk;
}

bool readableIn(const PltImage& img, uintptr_t addr) {
    for (const auto& m : img.lsplt_maps) {
        if (addr >= m.start && addr + sizeof(void*) <= m.end) return (m.perms & PROT_READ) != 0;
    }
    return false;
}

// Slots LSPlt would patch for `symbol` in this load (JUMP_SLOT, GLOB_DAT/ABS in
// DT_REL(A) and packed DT_ANDROID_REL(A)), restricted to readable words of the load.
std::vector<uintptr_t> findSlots(const PltImage& img, const char* symbol) {
    std::vector<uintptr_t> out;
    Elf elf(img.header);
    if (!elf.Valid()) return out;
    for (uintptr_t a : elf.FindPltAddr(symbol)) {
        if (a % alignof(void*) == 0 && a >= img.header && a < img.end && readableIn(img, a)) {
            out.push_back(a);
        }
    }
    return out;
}

// The function the slots currently route to, if they all agree.
void* currentTarget(const std::vector<uintptr_t>& slots) {
    void* value = nullptr;
    for (uintptr_t a : slots) {
        void* cur = __atomic_load_n(reinterpret_cast<void* const*>(a), __ATOMIC_ACQUIRE);
        if (value == nullptr) {
            value = cur;
        } else if (cur != value) {
            return nullptr;
        }
    }
    return value;
}

// ---------------------------------------------------------------------------
// PLT Hook Chain Manager
// ---------------------------------------------------------------------------

struct PltKey {
    dev_t dev = 0;
    ino_t inode = 0;
    uintptr_t header_offset = 0;
    uintptr_t header = 0;
    std::string symbol;

    bool operator<(const PltKey& o) const {
        return std::tie(dev, inode, header_offset, header, symbol) <
               std::tie(o.dev, o.inode, o.header_offset, o.header, o.symbol);
    }
};

// What the module got as *original, and passes back to unhook: its own stub (next_slot),
// or, for a hook written straight into the GOT, the value the slot held (direct_prev).
// In a stub chain only the oldest node can be of the second kind: the hook that was
// alone on the slot before a second module arrived.
struct PltNode {
    void* handler = nullptr;
    StubSlot next_slot;
    void* direct_prev = nullptr;

    void* token() const { return next_slot ? next_slot.code : direct_prev; }
    void* next() const {
        return next_slot ? __atomic_load_n(next_slot.data, __ATOMIC_ACQUIRE) : direct_prev;
    }
};

struct PltChain {
    PltEngine backend = PltEngine::kLsplt;
    bool uses_stub = false;
    void* real_orig = nullptr;
    StubSlot head_slot;
    // Slots the backend wrote (LSPlt: the whole FindPltAddr set; YukiPLT: the slots its
    // hook report named). Used to check the chain is still installed.
    std::vector<uintptr_t> lsplt_slots;
    std::vector<uintptr_t> yuki_slots;
    uintptr_t image_end = 0;  // end of the load this chain was installed in
    // LSPlt bookkeeping for this slot: whether LSPlt currently holds a patch on it, and
    // the value LSPlt recorded as the slot's original when it took it (real_orig, or a
    // handler when a direct chain was handed over from YukiPLT). Writing that value back
    // is what makes LSPlt drop its private GOT copy and return the original pages.
    bool lsplt_active = false;
    void* lsplt_base = nullptr;
    // A direct chain YukiPLT could not move, so LSPlt patches over it. yuki_handle stays: it
    // knows the real function and writes it back once LSPlt's patch is undone.
    bool yuki_handoff = false;
    // The chain began with a hook in the GOT itself, whose unhook token is the real function.
    bool lazy = false;
#ifndef __riscv
    bytehook_stub_t bh_stub = nullptr;
    yukiplt_c_handle yuki_handle{0};
#endif
    // Front = most recently installed hook (invoked first).
    std::vector<PltNode> nodes;
};

std::mutex g_plt_mutex;
ChainMap<PltKey, PltChain> g_plt_chains;

// Load addresses where an LSPlt-installed chain went stale (its image was unloaded or
// reloaded without an unhook). LSPlt keeps that load's backup state keyed by address
// and would apply it to whatever is mapped there next, so LSPlt must not be used on
// these ranges again in this process.
std::vector<std::pair<uintptr_t, uintptr_t>> g_lsplt_poisoned;

bool lspltPoisoned(const PltImage& img) {
    for (const auto& [lo, hi] : g_lsplt_poisoned) {
        if (img.header < hi && lo < img.end) return true;
    }
    return false;
}

// Patch every slot of `symbol` in this load to `replacement` through LSPlt.
//
// The request is committed against this load's own mappings and always carries its
// header's file offset, so LSPlt matches (and dequeues) it inside this call: it
// never keeps the address of `backup`, and can never later apply it to another load
// of the same file. `prev` is the value the caller saw in the slots beforehand
// (nullptr if unknown); on failure every slot that now holds `replacement` is put
// back to it, so a partial multi-slot patch does not survive.
bool lspltPatch(const PltImage& img, const char* symbol, void* replacement, void* prev,
                const std::vector<uintptr_t>& slots, void** backup_out) {
    if (!img.lsplt_ok) {
        LOGE("ZN pltHook %s: LSPlt cannot address %s (no private file mapping for its header)",
             symbol, img.path.c_str());
        return false;
    }
    if (lspltPoisoned(img)) {
        LOGE("ZN pltHook %s: LSPlt state for %s is stale (unloaded without unhook); refusing",
             symbol, img.path.c_str());
        return false;
    }
    if (slots.empty()) {
        LOGE("ZN pltHook %s: symbol not found in PLT/GOT of %s", symbol, img.path.c_str());
        return false;
    }
    const size_t span = std::numeric_limits<uintptr_t>::max() - img.header_offset;
    void* backup = nullptr;
    if (!lsplt::RegisterHook(img.dev, img.inode, img.header_offset, span, symbol, replacement,
                             &backup)) {
        LOGE("ZN pltHook %s: RegisterHook failed", symbol);
        return false;
    }
    std::vector<lsplt::MapInfo> maps = img.lsplt_maps;
    if (!lsplt::CommitHook(maps)) {
        LOGE("ZN pltHook %s: CommitHook failed for %s", symbol, img.path.c_str());
        bool partial = false;
        for (uintptr_t a : slots) {
            if (__atomic_load_n(reinterpret_cast<void* const*>(a), __ATOMIC_ACQUIRE) == replacement) {
                partial = true;
                break;
            }
        }
        if (partial && prev != nullptr &&
            lsplt::RegisterHook(img.dev, img.inode, img.header_offset, span, symbol, prev, nullptr)) {
            std::vector<lsplt::MapInfo> again = img.lsplt_maps;
            const bool restored = lsplt::CommitHook(again);
            LOGW("ZN pltHook %s: rolled back a partial LSPlt patch (restored=%d)", symbol,
                 restored ? 1 : 0);
        }
        return false;
    }
    if (backup_out != nullptr) {
        if (backup == nullptr) {
            LOGE("ZN pltHook %s: LSPlt reported no previous value for %s", symbol, img.path.c_str());
            return false;
        }
        __atomic_store_n(backup_out, backup, __ATOMIC_RELEASE);
    }
    return true;
}

// lspltPatch() for a slot owned by `chain`, keeping its LSPlt bookkeeping current.
bool chainLspltPatch(PltChain& chain, const PltImage& img, const char* symbol, void* value,
                     void* prev, const std::vector<uintptr_t>& slots, void** backup_out) {
    void* base = chain.lsplt_active ? chain.lsplt_base : currentTarget(slots);
    if (!lspltPatch(img, symbol, value, prev, slots, backup_out)) return false;
    chain.lsplt_slots = slots;
    chain.lsplt_base = base;
    chain.lsplt_active = value != base;
    return true;
}

#ifndef __riscv
constexpr size_t kYukiReports = 8;

bool yukipltInstall(const PltImage& img, const char* symbol, void* got_target, void** orig_out,
                    PltChain& chain) {
    // Mark YukiPLT touched before the first C API entry point because even
    // yukiplt_c_image_containing latches the owning PID inside OperationGuard.
    g_yukiplt_used.store(true, std::memory_order_release);

    yukiplt_c_image image{};
    yukiplt_c_error err =
        yukiplt_c_image_containing(reinterpret_cast<const void*>(img.header), &image);
    if (err.code != YUKIPLT_C_SUCCESS) {
        LOGW("ZN pltHook %s: YukiPLT could not resolve image %s (%s), falling back to LSPlt",
             symbol, img.path.c_str(), yukiplt_c_error_name(err.code));
        return false;
    }

    // Every slot of the symbol at once (JUMP_SLOT, GLOB_DAT, absolute), like LSPlt: a library
    // that calls through its PLT and also keeps the pointer in its data is hooked in both.
    yukiplt_c_handle handle{0};
    yukiplt_c_slot_report reports[kYukiReports]{};
    size_t slot_count = 0;
    yukiplt_c_symbol_hook_options options{};
    options.struct_size = sizeof(options);
    err = yukiplt_c_hook_symbol(&image, symbol, got_target, orig_out, &options, &handle, reports,
                                kYukiReports, &slot_count, nullptr);
    if (err.code != YUKIPLT_C_SUCCESS && handle.token == 0) {
        // Slots it finds ambiguous: the strict calls, which take one slot.
        const yukiplt_c_selector sel = YUKIPLT_C_SELECTOR(symbol);
        err = yukiplt_c_hook(&image, &sel, got_target, orig_out, &handle, reports);
        if (err.code == YUKIPLT_C_SYMBOL_NOT_FOUND) {
            // GLOB_DAT + APS2 packed relocations (e.g. -fno-plt targets).
            handle.token = 0;
            reports[0] = {};
            const yukiplt_c_function_selector fsel = YUKIPLT_C_FUNCTION_SELECTOR(symbol);
            err = yukiplt_c_hook_function(&image, &fsel, got_target, orig_out, &handle, reports);
        }
        slot_count = 1;
    }
    auto releaseHandle = [](yukiplt_c_handle& h) {
        if (h.token == 0) return;
        yukiplt_c_unhook(&h, nullptr, 0);
        if (h.token != 0) {
            yukiplt_c_abandon(&h);
            h.token = 0;
        }
    };

    if (err.code != YUKIPLT_C_SUCCESS) {
        releaseHandle(handle);
        LOGW("ZN pltHook %s: YukiPLT hook failed for %s (%s, errno=%d), falling back to LSPlt",
             symbol, img.path.c_str(), yukiplt_c_error_name(err.code), err.sys_errno);
        return false;
    }

    void* orig = orig_out != nullptr ? yukiplt_c_load_original(orig_out) : nullptr;
    if (orig == nullptr) {
        LOGW("ZN pltHook %s: YukiPLT returned null original for %s, falling back to LSPlt", symbol,
             img.path.c_str());
        releaseHandle(handle);
        return false;
    }

    chain.backend = PltEngine::kYukiPlt;
    chain.yuki_handle = handle;
    chain.real_orig = orig;
    chain.yuki_slots.clear();
    for (size_t i = 0; i < std::min(slot_count, kYukiReports); ++i) {
        if (reports[i].address != 0) chain.yuki_slots.push_back(reports[i].address);
    }
    return true;
}

// Moves the chain's slots from the value it put there (a handler or the head stub) to `value`,
// all or none, each in one compare-and-swap: no slot passes through the real function or another
// module's handler. YukiPLT keeps the real function for its unhook. On failure the slots hold
// what they held and the handle stays valid.
bool yukiRetarget(const char* symbol, void* value, PltChain& chain) {
    const yukiplt_c_error err =
        yukiplt_c_rebind(&chain.yuki_handle, value, nullptr, nullptr, 0, nullptr);
    if (err.code == YUKIPLT_C_SUCCESS) return true;
    LOGW("ZN pltHook %s: YukiPLT could not move the slot (%s, errno=%d)", symbol,
         yukiplt_c_error_name(err.code), err.sys_errno);
    return false;
}

// Puts the real function back and forgets the slots.
bool yukiRestore(const char* symbol, PltChain& chain) {
    const yukiplt_c_error err = yukiplt_c_unhook(&chain.yuki_handle, nullptr, 0);
    if (err.code != YUKIPLT_C_SUCCESS && err.code != YUKIPLT_C_IMAGE_INVALIDATED) {
        LOGE("ZN pltHook %s: yukiplt_c_unhook failed: %s (errno=%d)", symbol,
             yukiplt_c_error_name(err.code), err.sys_errno);
        return false;
    }
    chain.yuki_handle.token = 0;
    return true;
}

const char* pltEngineName(PltEngine e) {
    switch (e) {
    case PltEngine::kYukiPlt:
        return "YukiPLT";
    case PltEngine::kByteHook:
        return "ByteHook";
    case PltEngine::kLsplt:
        return "LSPlt";
    }
    return "YukiPLT";
}
#else
const char* pltEngineName(PltEngine e) {
    return e == PltEngine::kLsplt ? "LSPlt" : "LSPlt (riscv64 fallback)";
}
#endif

// Install `got_target` into the slots of `symbol`. `*orig_out` must already hold
// `prev` (the value the slots route to now, or nullptr if unknown): every backend
// below only ever replaces it with the original it observed itself.
bool installPltBackend(const PltImage& img, const char* symbol, void* got_target, void** orig_out,
                       void* prev, const std::vector<uintptr_t>& slots, PltChain& chain) {
#ifndef __riscv
    const PltEngine engine = getPltEngine();
    if (engine == PltEngine::kYukiPlt) {
        if (yukipltInstall(img, symbol, got_target, orig_out, chain)) {
            return true;
        }
        __atomic_store_n(orig_out, prev, __ATOMIC_RELEASE);
    } else if (engine == PltEngine::kByteHook && bytehookInit()) {
        const bytehook_stub_t stub =
            bytehook_hook_single(img.path.c_str(), nullptr, symbol, got_target,
                                 bytehookHookedCallback, orig_out);
        if (stub != nullptr) {
            void* orig = __atomic_load_n(orig_out, __ATOMIC_ACQUIRE);
            if (orig != nullptr) {
                chain.backend = PltEngine::kByteHook;
                chain.bh_stub = stub;
                chain.real_orig = orig;
                return true;
            }
            LOGW("ZN pltHook %s: ByteHook found no matching relocation in %s, falling back to LSPlt",
                 symbol, img.path.c_str());
            bytehook_unhook(stub);
        } else {
            LOGW("ZN pltHook %s: bytehook_hook_single failed for %s, falling back to LSPlt",
                 symbol, img.path.c_str());
        }
        __atomic_store_n(orig_out, prev, __ATOMIC_RELEASE);
    }
#endif

    if (lspltPatch(img, symbol, got_target, prev, slots, orig_out)) {
        chain.backend = PltEngine::kLsplt;
        chain.real_orig = __atomic_load_n(orig_out, __ATOMIC_ACQUIRE);
        chain.lsplt_slots = slots;
        chain.lsplt_active = true;
        chain.lsplt_base = chain.real_orig;
        return true;
    }
    return false;
}

bool uninstallPltBackend(const PltKey& key, const PltImage& img, PltChain& chain) {
    const char* sym = key.symbol.c_str();
#ifndef __riscv
    if (chain.backend == PltEngine::kYukiPlt && chain.yuki_handle.token != 0) {
        return yukiRestore(sym, chain);
    }
    if (chain.backend == PltEngine::kByteHook && chain.bh_stub != nullptr) {
        if (bytehook_unhook(chain.bh_stub) != 0) {
            LOGE("ZN pltHook %s: bytehook_unhook failed", sym);
            return false;
        }
        chain.bh_stub = nullptr;
        return true;
    }
    if (chain.yuki_handoff) {
        // LSPlt patched over a slot of YukiPLT that held a handler (lsplt_base), and treats
        // that as the original. Writing real_orig through LSPlt would leave its private GOT
        // copy and the moved page mapped for the process lifetime. So undo LSPlt's patch (its
        // pages go back), then let YukiPLT write the real function.
        const std::vector<uintptr_t> slots = findSlots(img, sym);
        if ((!chain.lsplt_active ||
             chainLspltPatch(chain, img, sym, chain.lsplt_base, nullptr, slots, nullptr)) &&
            yukiRestore(sym, chain)) {
            return true;
        }
        yukiplt_c_abandon(&chain.yuki_handle);
        chain.yuki_handle.token = 0;
    }
#endif
    const std::vector<uintptr_t> slots = findSlots(img, sym);
    return lspltPatch(img, sym, chain.real_orig, nullptr, slots, nullptr);
}

// Whether the chain still owns its slots: the image may have been unloaded and
// reloaded at the same address (same key), or the slot rewritten by someone else.
// Reads the recorded slots directly (they must be readable in this snapshot of the
// image), so the check costs no extra /proc/self/maps read.
bool chainInstalled(const PltChain& chain, const PltImage& img) {
    void* want = chain.uses_stub ? chain.head_slot.code
                                 : (chain.nodes.empty() ? nullptr : chain.nodes.front().handler);
    const std::vector<uintptr_t>* slots = &chain.lsplt_slots;
#ifndef __riscv
    if (chain.backend == PltEngine::kByteHook) return true;  // not observable from here
    if (chain.backend == PltEngine::kYukiPlt) {
        if (chain.yuki_slots.empty()) return true;  // no report: keep the old behaviour
        slots = &chain.yuki_slots;
    }
#endif
    for (uintptr_t a : *slots) {
        if (!readableIn(img, a)) return false;
        if (__atomic_load_n(reinterpret_cast<void* const*>(a), __ATOMIC_ACQUIRE) != want) return false;
    }
    return true;
}

// Forget a chain whose slots are no longer ours, without writing to them.
void dropStaleChain(const PltKey& key, PltChain& chain) {
#ifndef __riscv
    if (chain.yuki_handle.token != 0) yukiplt_c_abandon(&chain.yuki_handle);
    chain.yuki_handle.token = 0;
    if (chain.backend == PltEngine::kYukiPlt) return;
    if (chain.backend == PltEngine::kByteHook) {
        chain.bh_stub = nullptr;
        return;
    }
#endif
    g_lsplt_poisoned.emplace_back(key.header, chain.image_end > key.header ? chain.image_end
                                                                           : key.header + 1);
}

// Chains whose load is no longer mapped (dlclose without unhook) keep the process
// resident through hasActiveHooks(); drop them without touching memory.
void reapUnmappedChains(const std::vector<znn::MapEntry>& maps) {
    for (auto* it = g_plt_chains.first(); it != nullptr;) {
        const PltKey& k = it->first;
        bool mapped = false;
        for (const auto& m : maps) {
            if (m.start == k.header) {
                mapped = m.dev == k.dev && m.inode == k.inode && m.offset == k.header_offset;
                break;
            }
        }
        if (mapped) {
            it = it->next;
            continue;
        }
        LOGW("ZN pltHook %s: image of an active chain was unloaded without unhook; dropping it",
             k.symbol.c_str());
        dropStaleChain(k, it->second);
        it = g_plt_chains.erase(it);
    }
}

void trimYukiIfIdle(bool was_yuki) {
#ifndef __riscv
    if (!was_yuki) return;
    for (const auto* e = g_plt_chains.first(); e != nullptr; e = e->next) {
        if (e->second.backend == PltEngine::kYukiPlt) return;
    }
    yukiplt_c_trim_idle_storage();
#else
    (void) was_yuki;
#endif
}

}  // namespace

void setPltEngine(PltEngine e) {
    g_plt_engine.store(e, std::memory_order_release);
    g_plt_engine_initialized.store(true, std::memory_order_release);
}

void initPltEngineFromConfig() {
    g_plt_engine_initialized.store(true, std::memory_order_release);
#ifndef __riscv
    // The first plt_engine line of config.prop that names an engine decides.
    static const char* const kEngines[] = {"plt_engine=lsplt", "plt_engine=bytehook",
                                           "plt_engine=yukiplt"};
    const unsigned found = config_prop::scan(kEngines, 3, true);
    const PltEngine selected = (found & 1u) != 0   ? PltEngine::kLsplt
                               : (found & 2u) != 0 ? PltEngine::kByteHook
                                                   : PltEngine::kYukiPlt;
#else
    // Only LSPlt is built for riscv64 (installPltBackend), whatever config.prop names.
    const PltEngine selected = PltEngine::kLsplt;
#endif
    g_plt_engine.store(selected, std::memory_order_release);
    LOGD("ZN hook: selected PLT engine: %s", pltEngineName(selected));
}

PltEngine getPltEngine() {
    if (!g_plt_engine_initialized.load(std::memory_order_acquire)) {
        initPltEngineFromConfig();
    }
    return g_plt_engine.load(std::memory_order_acquire);
}

size_t stubSlabCount() { return StubPool::slabCount(); }

bool prepareFork() {
#ifndef __riscv
    if (!g_yukiplt_used.load(std::memory_order_acquire)) return false;
    const yukiplt_c_error err = yukiplt_c_prepare_fork();
    if (err.code != YUKIPLT_C_SUCCESS) {
        LOGW("ZN hook: yukiplt_c_prepare_fork failed: %s (errno=%d)",
             yukiplt_c_error_name(err.code), err.sys_errno);
        return false;
    }
    return true;
#else
    return false;
#endif
}

void afterForkParent() {
#ifndef __riscv
    yukiplt_c_after_fork_parent();
#endif
}

void afterForkChild() {
#ifndef __riscv
    yukiplt_c_after_fork_child();
#endif
}

bool hasActiveHooks() {
#ifndef __riscv
    if (g_bytehook_init_result == 0) return true;
#endif
    {
        std::lock_guard<std::mutex> lk(g_inline_mutex);
        if (!g_inline_chains.empty()) return true;
    }
    {
        std::lock_guard<std::mutex> lk(g_plt_mutex);
        if (!g_plt_chains.empty()) return true;
    }
    return false;
}

bool filePltPatch(dev_t dev, ino_t inode, const char* symbol, void* replacement, void** previous) {
    void* backup = nullptr;
    if (!lsplt::RegisterHook(dev, inode, symbol, replacement, previous != nullptr ? &backup : nullptr) ||
        !lsplt::CommitHook()) {
        return false;
    }
    if (previous == nullptr) return true;
    if (backup == nullptr) return false;
    *previous = backup;
    return true;
}

bool inlineHook(void* target, void* addr, void** original) {
    if (!target || !addr) return false;

    const uintptr_t key = normalizeTargetKey(target);
    std::lock_guard<std::mutex> lk(g_inline_mutex);

    auto* it = g_inline_chains.find(key);
    if (it != nullptr) {
        InlineChain& chain = it->second;
        if (addr == chain.head_slot.code || addr == chain.raw_target) {
            LOGW("ZN inlineHook %p: rejecting recursive handler %p", target, addr);
            return false;
        }
        for (const auto& node : chain.nodes) {
            if (node.handler == addr) {
                LOGW("ZN inlineHook %p: handler %p is already in hook chain", target, addr);
                return false;
            }
        }

        void* prev_head = __atomic_load_n(chain.head_slot.data, __ATOMIC_ACQUIRE);
        StubSlot next_slot = StubPool::alloc(prev_head);
        if (!next_slot) {
            LOGE("ZN inlineHook %p: failed to allocate chain slot", target);
            return false;
        }

        // Publish *original before switching the head so a concurrent thread entering
        // `addr` immediately observes a valid trampoline to the previous hook.
        if (original != nullptr) {
            *original = next_slot.code;
        }
        pushFront(chain.nodes, InlineNode{addr, next_slot});
        __atomic_store_n(chain.head_slot.data, addr, __ATOMIC_RELEASE);

        LOGD("ZN inlineHook %p: chained handler %p (depth=%zu)", target, addr, chain.nodes.size());
        return true;
    }

    // First hook on this target address: install a single Dobby/rv64hook detour to head_slot.
    StubSlot head_slot = StubPool::alloc(addr);
    StubSlot next_slot = StubPool::alloc(nullptr);
    if (!head_slot || !next_slot) {
        LOGW("ZN inlineHook %p: stub pool unavailable, falling back to direct hook", target);
        if (dobby_hook_quiesced(target, reinterpret_cast<dobby_dummy_func_t>(addr),
                                reinterpret_cast<dobby_dummy_func_t*>(original))) {
            return true;
        }
        if (original != nullptr) *original = nullptr;
        return false;
    }

    // Pre-publish *original and let Dobby write the relocated trampoline directly into
    // *next_slot.data BEFORE routing->Commit() patches `target`.
    if (original != nullptr) {
        *original = next_slot.code;
    }
    if (!dobby_hook_quiesced(target, reinterpret_cast<dobby_dummy_func_t>(head_slot.code),
                             reinterpret_cast<dobby_dummy_func_t*>(next_slot.data))) {
        if (original != nullptr) *original = nullptr;
        LOGE("ZN inlineHook %p: underlying inline hook failed", target);
        return false;
    }

    void* real_orig = __atomic_load_n(next_slot.data, __ATOMIC_ACQUIRE);
    InlineChain chain;
    chain.raw_target = target;
    chain.real_orig = real_orig;
    chain.head_slot = head_slot;
    pushFront(chain.nodes, InlineNode{addr, next_slot});
    g_inline_chains.emplace(key, std::move(chain));

    LOGD("ZN inlineHook %p: installed chain head %p (real_orig=%p)", target, addr, real_orig);
    return true;
}

bool inlineUnhook(void* target, void* caller_addr) {
    if (!target) return false;

    const uintptr_t key = normalizeTargetKey(target);
    std::lock_guard<std::mutex> lk(g_inline_mutex);

    auto* it = g_inline_chains.find(key);
    if (it == nullptr) {
        return dobby_destroy_quiesced(target);
    }

    InlineChain& chain = it->second;
    if (chain.nodes.empty()) {
        void* raw_target = chain.raw_target;
        g_inline_chains.erase(it);
        return dobby_destroy_quiesced(raw_target);
    }

    size_t remove_idx = 0;
    if (caller_addr != nullptr) {
        const auto maps = znn::parseMaps("self");
        const DsoIdentity caller_dso = identifyDso(caller_addr, &maps);
        if (caller_dso.valid()) {
            remove_idx = chain.nodes.size();
            for (size_t i = 0; i < chain.nodes.size(); ++i) {
                if (identifyDso(chain.nodes[i].handler, &maps) == caller_dso) {
                    remove_idx = i;
                    break;
                }
            }
            // ZNNext bf59686: a caller that owns none of the handlers must not take another
            // module's hook off. An unidentified caller keeps the old first-node behaviour.
            if (remove_idx == chain.nodes.size()) {
                LOGW("ZN inlineUnhook %p: caller %p owns no hook on this target", target, caller_addr);
                return false;
            }
        }
    }

    void* next_target = __atomic_load_n(chain.nodes[remove_idx].next_slot.data, __ATOMIC_ACQUIRE);
    if (chain.nodes.size() == 1) {
        // The head goes to the relocated original first, while the target still branches to
        // it; then the target gets its own first instructions back.
        __atomic_store_n(chain.head_slot.data, chain.real_orig, __ATOMIC_RELEASE);
        void* raw_target = chain.raw_target;
        const StubSlot head_slot = chain.head_slot;
        const StubSlot last_slot = chain.nodes[0].next_slot;
        g_inline_chains.erase(it);
        const bool ok = dobby_destroy_quiesced(raw_target);
        if (ok) {
            // A caller still holding one of the two stubs now reaches the function itself,
            // not Dobby's trampoline. When the restore was refused the target keeps its
            // branch to the head stub, which stays on the relocated original.
            __atomic_store_n(head_slot.data, raw_target, __ATOMIC_RELEASE);
            __atomic_store_n(last_slot.data, raw_target, __ATOMIC_RELEASE);
        }
        LOGD("ZN inlineUnhook %p: removed last hook (destroy=%d)", target, ok ? 1 : 0);
        return ok;
    }

    if (remove_idx == 0) {
        __atomic_store_n(chain.head_slot.data, next_target, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(chain.nodes[remove_idx - 1].next_slot.data, next_target, __ATOMIC_RELEASE);
    }
    void* removed_handler = chain.nodes[remove_idx].handler;
    chain.nodes.erase(chain.nodes.begin() + static_cast<std::ptrdiff_t>(remove_idx));
    LOGD("ZN inlineUnhook %p: unlinked handler %p (remaining=%zu)", target, removed_handler,
         chain.nodes.size());
    return true;
}

bool pltHook(void* base, const char* symbol, void* hook, void** original) {
    if (!base || !symbol || !hook) return false;
    // ZNNext 79b66cd: the original is stored atomically (stlr on arm64), which faults on a
    // misaligned slot - inside zygote, under g_plt_mutex. Refuse it instead.
    if (reinterpret_cast<uintptr_t>(original) % alignof(void*) != 0) {
        LOGE("ZN pltHook %s: misaligned original slot %p", symbol, original);
        return false;
    }

    const auto maps = znn::parseMaps("self");
    PltImage img;
    const ImageStatus status = resolvePltImage(maps, reinterpret_cast<uintptr_t>(base), img);
    if (status != ImageStatus::kOk) {
        LOGE("ZN pltHook %s: base %p: %s", symbol, base, imageStatusText(status));
        return false;
    }

    const PltKey key{img.dev, img.inode, img.header_offset, img.header, std::string(symbol)};
    LOGD("ZN pltHook base=%p symbol=%s (path=%s, header=%p, offset=%#zx)", base, symbol,
         img.path.c_str(), reinterpret_cast<void*>(img.header),
         static_cast<size_t>(img.header_offset));

    std::lock_guard<std::mutex> lk(g_plt_mutex);
    reapUnmappedChains(maps);

    auto* it = g_plt_chains.find(key);
    if (it != nullptr && !chainInstalled(it->second, img)) {
        // Same file at the same address, but the slot no longer routes to this chain:
        // the library was reloaded (dlclose + dlopen) or someone else rewrote the slot.
        // Nothing of ours is reachable any more; forget the chain without writing.
        PltChain stale = std::move(it->second);
        g_plt_chains.erase(it);
        it = nullptr;
        bool unhook_request = false;
        for (const auto& node : stale.nodes) {
            if (node.token() == hook) unhook_request = true;
        }
        if (stale.nodes.size() == 1 && hook == stale.real_orig) unhook_request = true;
        LOGW("ZN pltHook %s: chain on %s no longer owns its slot (reloaded or rewritten); dropped",
             symbol, img.path.c_str());
        dropStaleChain(key, stale);
        trimYukiIfIdle(stale.backend == PltEngine::kYukiPlt);
        if (unhook_request) {
            if (original != nullptr) *original = stale.real_orig;
            return true;
        }
    }

    if (it != nullptr) {
        PltChain& chain = it->second;

        // 1. Check whether this call is an unhook request (hook == previously returned *original).
        for (size_t i = 0; i < chain.nodes.size(); ++i) {
            // A lone hook also leaves by the real function, whatever its token. Not in a
            // chain that began in the GOT: there the real function is the first module's
            // token, and using it twice must not take another module's hook out.
            const bool matched_single_orig =
                chain.nodes.size() == 1 && hook == chain.real_orig && !chain.lazy;
            if (chain.nodes[i].token() != hook && !matched_single_orig) continue;

            if (chain.nodes.size() == 1) {
                if (chain.uses_stub) {
                    __atomic_store_n(chain.head_slot.data, chain.real_orig, __ATOMIC_RELEASE);
                }
                const bool was_yuki = (chain.backend == PltEngine::kYukiPlt);
                bool ok = uninstallPltBackend(key, img, chain);
                void* orig = chain.real_orig;
                g_plt_chains.erase(it);
                trimYukiIfIdle(was_yuki);
                if (ok && original != nullptr) *original = orig;
                return ok;
            }

            if (chain.uses_stub) {
                void* next_target = chain.nodes[i].next();
                if (i == 0) {
                    __atomic_store_n(chain.head_slot.data, next_target, __ATOMIC_RELEASE);
                } else {
                    __atomic_store_n(chain.nodes[i - 1].next_slot.data, next_target,
                                     __ATOMIC_RELEASE);
                }
                chain.nodes.erase(chain.nodes.begin() + static_cast<std::ptrdiff_t>(i));
                if (original != nullptr) *original = chain.real_orig;
                LOGD("ZN pltHook %s: unlinked handler from chain (remaining=%zu)", symbol,
                     chain.nodes.size());
                return true;
            } else {
                // Direct GOT mode (no execmem): only safe to pop head without rewriting
                // other modules' saved direct function pointers.
                if (i == 0) {
                    void* restore_to = chain.nodes[0].direct_prev;
#ifndef __riscv
                    if (chain.backend == PltEngine::kYukiPlt) {
                        if (!yukiRetarget(symbol, restore_to, chain)) return false;
                    } else
#endif
                    if (!chainLspltPatch(chain, img, symbol, restore_to, chain.nodes[0].handler,
                                         findSlots(img, symbol), nullptr)) {
                        return false;
                    }
                    chain.nodes.erase(chain.nodes.begin());
                    if (original != nullptr) *original = restore_to;
                    return true;
                }
                LOGW("ZN pltHook %s: cannot out-of-order unhook in no-execmem mode", symbol);
                return false;
            }
        }

        // 2. New module hooking the same image and symbol. The real function is not a
        // handler: it is the unhook token of a hook written straight into the GOT, here
        // one that has left the chain already (a second unhook).
        if ((chain.uses_stub && hook == chain.head_slot.code) || hook == chain.real_orig) {
            LOGW("ZN pltHook %s: rejecting recursive handler %p", symbol, hook);
            return false;
        }
        for (const auto& node : chain.nodes) {
            if (node.handler == hook) {
                LOGW("ZN pltHook %s: handler %p is already in hook chain", symbol, hook);
                return false;
            }
        }

        if (chain.uses_stub) {
            void* prev_head = __atomic_load_n(chain.head_slot.data, __ATOMIC_ACQUIRE);
            StubSlot next_slot = StubPool::alloc(prev_head);
            if (!next_slot) {
                LOGE("ZN pltHook %s: failed to allocate chain slot", symbol);
                return false;
            }
            if (original != nullptr) *original = next_slot.code;
            pushFront(chain.nodes, PltNode{hook, next_slot, nullptr});
            __atomic_store_n(chain.head_slot.data, hook, __ATOMIC_RELEASE);
            LOGD("ZN pltHook %s: chained handler %p (depth=%zu)", symbol, hook, chain.nodes.size());
            return true;
        }

        void* prev_head = chain.nodes.front().handler;
        const auto slots = findSlots(img, symbol);

        // A second module on a slot whose first hook sits in the GOT itself: the chain gets
        // its stubs now. The slot moves from the first handler to the head stub inside the
        // engine that owns it; the first module keeps the real function as its original,
        // and every later hook or unhook, in any order, is a store to a stub's data word.
        // Without stubs (no execmem) the chain stays in the GOT: the slot moves to the new
        // handler, whose original is the current head, and only the head can leave.
        StubSlot head_slot, next_slot;
        if (chain.nodes.size() == 1) {
            head_slot = StubPool::alloc(hook);
            if (head_slot) next_slot = StubPool::alloc(prev_head);
        }
        const bool stubs = static_cast<bool>(next_slot);
        // Published before the slot moves: the new handler may be entered at once.
        if (original != nullptr) {
            __atomic_store_n(original, stubs ? next_slot.code : prev_head, __ATOMIC_RELEASE);
        }
        bool on_stubs = false;
#ifndef __riscv
        if (chain.backend == PltEngine::kYukiPlt) {
            // YukiPLT keeps a slot it owns, with stubs or without.
            const bool moved = yukiRetarget(symbol, stubs ? head_slot.code : hook, chain);
            if (moved && !stubs) {
                pushFront(chain.nodes, PltNode{hook, {}, prev_head});
                LOGD("ZN pltHook %s: direct-chained handler %p (depth=%zu)", symbol, hook,
                     chain.nodes.size());
                return true;
            }
            on_stubs = moved;
            if (!moved) {
                // The slot still holds the head handler; LSPlt takes it below and the chain stays in the GOT, since
                // LSPlt's way back from a handler passes through that handler.
                chain.backend = PltEngine::kLsplt;
                chain.yuki_handoff = true;
            }
        } else
#endif
        if (stubs && chain.backend == PltEngine::kLsplt && chain.lsplt_active &&
            chain.lsplt_base == chain.real_orig) {
            on_stubs = chainLspltPatch(chain, img, symbol, head_slot.code, prev_head, slots, nullptr);
        }
        if (on_stubs) {
            chain.lazy = true;
            chain.uses_stub = true;
            chain.head_slot = head_slot;
            pushFront(chain.nodes, PltNode{hook, next_slot, nullptr});
            LOGD("ZN pltHook %s: chain moved to stubs for %p", symbol, hook);
            return true;
        }

        // Directly in the GOT via LSPlt.
        if (original != nullptr) __atomic_store_n(original, prev_head, __ATOMIC_RELEASE);
#ifndef __riscv
        if (chain.backend == PltEngine::kByteHook && chain.bh_stub != nullptr) {
            // ByteHook forbids a second hook on a slot it owns; LSPlt takes the slot over
            // without the GOT going back to real_orig in between.
            if (!chainLspltPatch(chain, img, symbol, hook, prev_head, slots, nullptr)) {
                if (original != nullptr) *original = nullptr;
                return false;
            }
            // Do not call bytehook_unhook here because it would overwrite GOT back
            // to real_orig; detach ownership and let LSPlt own final restoration.
            chain.bh_stub = nullptr;
            chain.backend = PltEngine::kLsplt;
            pushFront(chain.nodes, PltNode{hook, {}, prev_head});
            LOGD("ZN pltHook %s: direct-chained handler %p (depth=%zu)", symbol, hook,
                 chain.nodes.size());
            return true;
        }
#endif
        void* prev_got = nullptr;
        if (!chainLspltPatch(chain, img, symbol, hook, prev_head, slots, &prev_got)) {
            if (original != nullptr) *original = nullptr;
            return false;
        }
        if (original != nullptr && prev_got != prev_head) {
            __atomic_store_n(original, prev_got, __ATOMIC_RELEASE);
        }
        pushFront(chain.nodes, PltNode{hook, {}, prev_got});
        LOGD("ZN pltHook %s: direct-chained handler %p via LSPlt (depth=%zu)", symbol, hook,
             chain.nodes.size());
        return true;
    }

    // First hook for this image and symbol. Read what the slots route to now so the
    // trampoline handed out as *original is valid from the moment it is published:
    // a thread still running a handler from an earlier chain may call it at once.
    const std::vector<uintptr_t> slots = findSlots(img, symbol);
    void* prev = currentTarget(slots);
    PltChain chain;
    chain.image_end = img.end;
#ifndef __riscv
    // ByteHook cannot move a slot it owns to a head stub later without unhooking it first,
    // so its chains get their stub pair with the first hook, as before.
    if (getPltEngine() == PltEngine::kByteHook) {
        StubSlot head_slot = StubPool::alloc(hook);
        StubSlot next_slot = StubPool::alloc(prev);
        if (head_slot && next_slot) {
            chain.uses_stub = true;
            chain.head_slot = head_slot;
            if (original != nullptr) *original = next_slot.code;
            if (!installPltBackend(img, symbol, head_slot.code, next_slot.data, prev, slots, chain)) {
                if (original != nullptr) *original = nullptr;
                return false;
            }
            pushFront(chain.nodes, PltNode{hook, next_slot, nullptr});
            void* real_orig = chain.real_orig;
            g_plt_chains.emplace(key, std::move(chain));
            LOGD("ZN pltHook %s: installed stub chain head %p (real_orig=%p)", symbol, hook,
                 real_orig);
            return true;
        }
    }
#endif

    // The hook goes straight into the GOT and the module gets the real function as its
    // original: no stub pair, no slab, for as long as it is alone on the slot.
    void* direct_orig = nullptr;
    void** orig_slot = (original != nullptr) ? original : &direct_orig;
    __atomic_store_n(orig_slot, prev, __ATOMIC_RELEASE);
    if (!installPltBackend(img, symbol, hook, orig_slot, prev, slots, chain)) {
        *orig_slot = nullptr;
        return false;
    }
    chain.uses_stub = false;
    pushFront(chain.nodes, PltNode{hook, {}, chain.real_orig});
    g_plt_chains.emplace(key, std::move(chain));
    LOGD("ZN pltHook %s: installed direct hook %p", symbol, hook);
    return true;
}

}  // namespace zn::hook
