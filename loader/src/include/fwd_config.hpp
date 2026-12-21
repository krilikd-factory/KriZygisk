#pragma once

// Config forwarded from the root ptracer to the injected libzygisk.so.
//
// The root daemon/ptracer is the only reader of config.prop. At injection time the ptracer
// parses the effective switches and hands them to entry() as a small bitmask, so the injected
// zygote / system_server / their forks never open config.prop themselves. This removes the
// characteristic open() of a module-owned file from the injected process (NyaZygisk v2.7-460,
// "config is read only by the root daemon/ptracer").
//
// The value is carried in a single register-width argument. The high bits hold a sentinel so
// entry() can tell a forwarded config from a plain 0 (an older ptracer, the ZN_OTHER path that
// gets its switches over the bootstrap socket, or the init bridge). Without the sentinel the
// injector falls back to reading config.prop, i.e. the previous behaviour.

#include <cstdint>

namespace fwd_config {

inline constexpr uint32_t kSentinelMask = 0xFFFF0000u;
inline constexpr uint32_t kSentinel = 0x4B5A0000u;  // 'K' 'Z'

inline constexpr uint32_t kAnonMem = 1u << 0;    // anonymous_memory=1
inline constexpr uint32_t kCustomLinker = 1u << 1;  // custom_linker=1
inline constexpr uint32_t kMemfdCover = 1u << 2;  // effective cover state: set = cover on

// PLT engine, two bits, matching zn::hook::PltEngine's enumerator order.
inline constexpr unsigned kEngineShift = 3;
inline constexpr uint32_t kEngineMask = 0x3u << kEngineShift;
inline constexpr uint32_t kEngineYukiPlt = 0;   // default
inline constexpr uint32_t kEngineByteHook = 1;
inline constexpr uint32_t kEngineLsplt = 2;

// Debug bisection switches (config.prop "debug_bisect=<letters>"), off unless named. Each one
// takes away a single step of what an app child goes through, so a device test can tell which
// step a detector keys on. Diagnostic only: no WebUI switch, not for daily use.
//   F  list open descriptors through /proc/self/task/<tid>/fd instead of /proc/self/fd
//   J  leave the Zygote natives as they are in a leaf app child (no RegisterNatives there)
//   C  leave the linker's load/unload counters as they are
//   N  null injection: Zygote gets libzygisk, drops it from the linker and unmaps it at the
//      first VM thread, with no Zygote hook, no JNI hook and no module (Zygisk is off)
//   P  ptrace only: the monitor stops Zygote as usual and lets it go with nothing injected, so
//      Zygote and every app run without libzygisk while the daemon, the monitor and the module
//      files stay as they are (read by the root ptracer alone, never by the injected library)
inline constexpr uint32_t kBisectFdTask = 1u << 5;
inline constexpr uint32_t kBisectNoJniRestore = 1u << 6;
inline constexpr uint32_t kBisectNoCounters = 1u << 7;
inline constexpr uint32_t kBisectNullInject = 1u << 8;
inline constexpr uint32_t kBisectPtraceOnly = 1u << 9;
inline constexpr uint32_t kBisectMask = kBisectFdTask | kBisectNoJniRestore | kBisectNoCounters |
                                        kBisectNullInject | kBisectPtraceOnly;

inline constexpr uint32_t bisect_from_letters(const char *s) {
    uint32_t bits = 0;
    for (; s != nullptr && *s; ++s) {
        switch (*s) {
            case 'F': case 'f': bits |= kBisectFdTask; break;
            case 'J': case 'j': bits |= kBisectNoJniRestore; break;
            case 'C': case 'c': bits |= kBisectNoCounters; break;
            case 'N': case 'n': bits |= kBisectNullInject; break;
            case 'P': case 'p': bits |= kBisectPtraceOnly; break;
            default: break;
        }
    }
    return bits;
}

static_assert(bisect_from_letters("FJCNP") == kBisectMask);
static_assert(bisect_from_letters("P") == 0x200u);
static_assert(bisect_from_letters("j") == kBisectNoJniRestore);
static_assert(bisect_from_letters("") == 0 && bisect_from_letters("x0") == 0);
static_assert((kBisectMask & (kSentinelMask | kEngineMask | kAnonMem | kCustomLinker | kMemfdCover)) == 0);

inline constexpr bool valid(uint32_t v) { return (v & kSentinelMask) == kSentinel; }

inline constexpr uint32_t engine_of(uint32_t v) {
    return (v & kEngineMask) >> kEngineShift;
}

}  // namespace fwd_config
