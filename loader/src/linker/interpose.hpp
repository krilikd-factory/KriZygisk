#pragma once

// A tiny interposition table consulted first when resolving a module's imports
// (see Image::ResolveSymbol). Because a module we map ourselves is invisible to
// the system linker, libc functions that walk the loaded-library list on the
// module's behalf — dl_iterate_phdr (C++ exception unwinding, profilers),
// dladdr, dl_unwind_find_exidx (arm32 unwinding) — would not see it. We redirect
// those to our own implementations, which report our images and then chain to
// the real libc function for everything else.
//
// The redirection is per-module: only the relocated GOT of a module we loaded
// points at these overrides. The system's own dl_iterate_phdr is untouched, so
// our modules stay hidden from everyone else, including detection code.

#include <link.h>
#include <stddef.h>
#include <stdint.h>

namespace linker {

// Return the override for `name`, or nullptr if we do not interpose it.
void *InterposeLookup(const char *name);

// What a module's unwinder needs to find code of the object whose ELF header is `eh`: its PT_LOAD
// segments and unwind tables. No PT_DYNAMIC, so a module walking the list to PLT-hook libraries
// does not take it for one. Writes at most `cap` headers to `out`, returns how many; `*bias` gets
// the load bias. Used for libzygisk.so itself, which has left the system list by then.
inline size_t UnwindOnlyPhdrs(const ElfW(Ehdr) *eh, ElfW(Phdr) *out, size_t cap, uintptr_t *bias) {
    const auto *ph =
        reinterpret_cast<const ElfW(Phdr) *>(reinterpret_cast<uintptr_t>(eh) + eh->e_phoff);
    size_t n = 0;
    *bias = 0;
    for (size_t i = 0; i < eh->e_phnum; i++) {
        const auto type = ph[i].p_type;
        if (type == PT_LOAD && ph[i].p_offset == 0) {
            *bias = reinterpret_cast<uintptr_t>(eh) - ph[i].p_vaddr;
        }
#ifdef PT_ARM_EXIDX
        const bool exidx = type == PT_ARM_EXIDX;
#else
        const bool exidx = false;
#endif
        if ((type == PT_LOAD || type == PT_GNU_EH_FRAME || exidx) && n < cap) out[n++] = ph[i];
    }
    return n;
}

}  // namespace linker
