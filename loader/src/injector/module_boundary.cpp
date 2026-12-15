// Built with -fexceptions (src/CMakeLists.txt, all ABIs but riscv64), unlike the rest of
// libzygisk; see the header.
#include "module_boundary.hpp"

namespace __cxxabiv1 {
// The leading fields of the C++ runtime's per-thread exception state (libc++abi and libsupc++).
struct __cxa_eh_globals {
    void *caughtExceptions;
    unsigned int uncaughtExceptions;
};
extern "C" __cxa_eh_globals *__cxa_get_globals_fast() noexcept;
}  // namespace __cxxabiv1

[[gnu::noinline]] bool kz_call_module(void (*fn)(void *, void *), void *a, void *b) noexcept {
#if !defined(__cpp_exceptions)
    // riscv64 (src/CMakeLists.txt): a plain call, an escaping exception still terminates.
    fn(a, b);
    return true;
#else
    try {
        fn(a, b);
        return true;
    } catch (...) {
        // The module's own C++ runtime counted the throw; ours counts the catch, so its count of
        // uncaught exceptions would wrap below zero.
        auto *g = __cxxabiv1::__cxa_get_globals_fast();
        if (g != nullptr && static_cast<int>(g->uncaughtExceptions) < 0) g->uncaughtExceptions = 0;
        return false;
    }
#endif
}
