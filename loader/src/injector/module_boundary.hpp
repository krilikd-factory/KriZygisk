// The one place libzygisk catches C++ exceptions: around a call into a module.
//
// libzygisk is built without exceptions and, in release, without unwind tables, so an exception
// that escapes a module callback used to end in std::terminate and abort Zygote or the app. A
// module's unwinder finds this frame through the interposed dl_iterate_phdr (linker/interpose.cpp),
// since libzygisk.so itself is no longer in the linker's list by then. Idea from YukiZygisk 8e8ad33.
#pragma once

// Calls fn(a, b). False if a C++ exception escaped it; the exception is then destroyed here.
bool kz_call_module(void (*fn)(void *, void *), void *a, void *b) noexcept;
