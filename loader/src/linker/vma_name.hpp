// Anonymous-mapping names for the images this linker maps.
//
// A module mapped by the custom linker is private anonymous memory: the file descriptor never
// reaches the kernel's VMA, which is the point - the image cannot be found by path, and it is in no
// linker solist. What it did leave behind is the *absence* of a name. In the /proc/<pid>/maps of an
// app on a OnePlus 12 (Android 16, KriZygisk 4.7, custom linker on; dump taken by the owner from
// com.chunqiuzygiskdetector on 18.12.2026) every other region of every other mapping carried one -
// [anon:.bss] 206 times, [anon:stack_and_tls:N] 52, [anon:bionic_alloc_small_objects] 38,
// [anon:dalvik-*] for the runtime's own heaps - and exactly one executable region in 3814 lines had
// no name at all: ours, 0x7d67411000-0x7d675b1000, with the rest of the image around it. A scanner
// needs no knowledge of KriZygisk to find that: "r-xp, no file, no name" is a two-field test.
//
// PR_SET_VMA_ANON_NAME (CONFIG_ANON_VMA_NAME, on in every Android kernel since 5.10) gives a VMA
// the same kind of name the runtime gives its own. The names below are ART's own, byte for byte,
// from art/runtime/jit/jit_memory_region.cc: a JIT keeps one executable region and one writable
// data region, which is the shape of a mapped image too. A kernel without the feature, or a
// file-backed segment, simply refuses the prctl and the mapping stays as it was.
#pragma once

#include <sys/mman.h>
#include <sys/prctl.h>

#include <cstddef>

#ifndef PR_SET_VMA
#define PR_SET_VMA 0x53564d41
#endif
#ifndef PR_SET_VMA_ANON_NAME
#define PR_SET_VMA_ANON_NAME 0
#endif

namespace linker_vma {

inline constexpr const char kCodeName[] = "dalvik-jit-code-cache";
inline constexpr const char kDataName[] = "dalvik-jit-data-cache";

// Which of the two a region with these protections passes for.
inline constexpr const char *NameFor(int prot) {
    return (prot & PROT_EXEC) ? kCodeName : kDataName;
}

// Name one mapping. Returns false when the kernel refuses (no CONFIG_ANON_VMA_NAME, a file-backed
// or absent mapping, a misaligned start): never a reason to fail a load, only to stay nameless.
inline bool SetName(void *addr, size_t len, const char *name) {
    if (addr == nullptr || len == 0 || name == nullptr) return false;
    return prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, addr, len, name) == 0;
}

}  // namespace linker_vma
