// The ELF identification bytes of an image this linker mapped.
//
// The cheapest scan an app can run over its own address space is: for every readable region in
// /proc/self/maps that has no file behind it, read four bytes and compare them with "\177ELF". A
// hit is an object that no linker loaded from a file - which is exactly what a Zygisk module mapped
// into the process is. The owner's dump from com.chunqiuzygiskdetector (18.12.2026) shows the
// region our image starts in, and `libchunqiunative.so` imports `__pread_chk`, `sscanf`, `fopen`
// and `dl_iterate_phdr`: reading maps and then the memory behind it is within its means.
//
// Once an image is mapped, relocated and running, nothing needs e_ident any more: the program
// headers are reached through e_phoff/e_phnum (interpose.hpp's UnwindOnlyPhdrs, which an unwinder
// walking into module code needs), symbols through PT_DYNAMIC, and the file header itself was
// validated from the file before a single page was mapped (linker.cpp). So the sixteen ident bytes
// are cleared in the mapping and nothing else is touched.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "elf_compat.hpp"

namespace linker {

// Clear the ident bytes of the ELF header at `image`, if that is what is there. Returns whether
// anything was cleared. The caller must have the page writable - in Load() the segments are still
// read-write at this point, before SetSegmentProtections().
inline bool HideElfIdent(void *image) {
    if (image == nullptr) return false;
    auto *eh = static_cast<ElfW(Ehdr) *>(image);
    static constexpr unsigned char kMagic[4] = {0x7f, 'E', 'L', 'F'};
    if (memcmp(eh->e_ident, kMagic, sizeof(kMagic)) != 0) return false;
    memset(eh->e_ident, 0, sizeof(eh->e_ident));
    return true;
}

}  // namespace linker
