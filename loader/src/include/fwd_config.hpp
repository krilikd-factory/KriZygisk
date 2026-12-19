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

inline constexpr bool valid(uint32_t v) { return (v & kSentinelMask) == kSentinel; }

inline constexpr uint32_t engine_of(uint32_t v) {
    return (v & kEngineMask) >> kEngineShift;
}

}  // namespace fwd_config
