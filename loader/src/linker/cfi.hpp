#pragma once

#include <cstddef>
#include <cstdint>

// Android cross-DSO CFI keeps a global "[anon:cfi shadow]" that bionic's linker
// fills for every library it loads: each 256 KiB granule of address space maps
// to a uint16_t pointing at the covering library's __cfi_check (or to a special
// value). A module we map ourselves is never registered there, so its granules
// stay kInvalidShadow (0) and any cross-DSO CFI-checked indirect call that lands
// in our module — e.g. a hook a module installs into a CFI-instrumented library,
// redirecting that library's own indirect call to the module's handler — aborts.
//
// We mark our module's granules kUncheckedShadow (1, "every address here is a
// valid target"), which is exactly how bionic marks a non-CFI library, so such
// calls are allowed. The pure slot-writing logic lives here so it can be unit
// tested without a live CFI runtime; the find-shadow/mprotect I/O wrapper is in
// injector/clean.cpp.
namespace linker {

// bionic CFIShadow constants (libc/private/CFIShadow.h).
constexpr uintptr_t kCfiShadowGranularity = 18;  // 256 KiB per shadow element
constexpr uint16_t kCfiInvalidShadow = 0;
constexpr uint16_t kCfiUncheckedShadow = 1;

inline uintptr_t CfiShadowByteOffset(uintptr_t addr) {
    return (addr >> kCfiShadowGranularity) << 1;  // MemToShadowOffset
}

// Set every shadow slot covering [base, base+size) to kUncheckedShadow, but only
// where it is still kInvalidShadow — a slot already claimed by a real library
// (>= 2, encoding a __cfi_check) or already unchecked is left alone, so a 256 KiB
// granule shared with another library keeps that library's CFI intact. The
// shadow at [shadow_start, shadow_end) must already be writable. Returns the
// number of slots changed. No-op (returns 0) if the range falls outside the
// shadow.
// `changed`, when given, gets bit i set for each slot changed, i counted from the slot of
// `base` (slots past the 64th are changed but not recorded).
int CfiMarkUncheckedRange(uintptr_t shadow_start, uintptr_t shadow_end, uintptr_t base,
                          size_t size, uint64_t *changed = nullptr);

// The undo, for a module we unmap again: each slot recorded in `changed` that still reads
// kUncheckedShadow goes back to kInvalidShadow, as bionic leaves the granules of a library
// it unloads. A slot something else has claimed since (>= 2) is left alone. Without this
// the shadow keeps "unchecked" granules over address space where nothing is mapped, which
// a process can read in its own "[anon:cfi shadow]" (NyaZygisk leaves the same marks).
// The shadow must be writable. Returns the number of slots restored.
int CfiUnmarkRange(uintptr_t shadow_start, uintptr_t shadow_end, uintptr_t base, uint64_t changed);

// The same undo for libzygisk.so itself, right before it unmaps itself from an app: bionic
// marked its granules unchecked when it was loaded, and they stay so after the linker forgot
// it (clean_linker_trace keeps them, the hooks still run there). Each slot in the shadow bytes
// [from, to) that reads kUncheckedShadow goes back to kInvalidShadow, unless `shared` says its
// granule [lo, hi) also holds another executable mapping (a library next to us that bionic
// marked the same way). The shadow must be writable there. Returns the number of slots cleared.
int CfiClearUnchecked(uintptr_t shadow_start, uintptr_t from, uintptr_t to,
                      bool (*shared)(uintptr_t lo, uintptr_t hi, void *ctx), void *ctx);

}  // namespace linker
