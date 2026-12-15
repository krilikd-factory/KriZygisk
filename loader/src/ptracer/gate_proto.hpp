#pragma once

#include <cerrno>
#include <sys/types.h>

// Version handshake with the KRILIKD exec gate (KRILIKD-kernel docs/krilikd-exec-gate.md).
// The monitor writes kHello first. A gate that speaks protocol 1 accepts it; a gate built
// before the "version" command answers EINVAL and speaks protocol 1 as well. Any other answer
// (EPROTONOSUPPORT from a gate with another protocol, or an error nobody documented) means
// the monitor must not use the gate: it traces init and writes monitor_gate_fallback=protocol
// into its status. Pure decision, tested on the host (loader/test/gate_idle_host).
namespace gate_proto {

inline constexpr char kHello[] = "version 1";

// written/err: the result of write(fd, kHello, 9) and errno right after it.
constexpr bool accepts(ssize_t written, int err) {
    return written == static_cast<ssize_t>(sizeof(kHello) - 1) || (written < 0 && err == EINVAL);
}

}  // namespace gate_proto
