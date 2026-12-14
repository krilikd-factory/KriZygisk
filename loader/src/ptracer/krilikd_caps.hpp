#pragma once

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <string_view>

// /sys/kernel/krilikd/caps, the KRILIKD kernel's capability file (KRILIKD-kernel
// docs/krilikd-caps.md, contract 1): key=value lines. Readers accept contract 1, ignore unknown
// keys and tokens, and distrust a file whose stack_id is neither "k-" + 12 hex digits nor
// "unknown". A missing file is not an error (stock or older kernel). Pure parser, tested on the
// host against the kernel's shared samples (loader/test/krilikd_caps_host).
namespace krilikd_caps {

inline constexpr char kPath[] = "/sys/kernel/krilikd/caps";

struct Caps {
    bool valid = false;  // a trusted contract 1 file; everything below is empty otherwise
    int contract = 0;
    bool execgate = false;  // token EXECGATE: built with the exec gate (not: active right now)
    std::string stack_id;
};

inline bool stack_id_ok(std::string_view v) {
    if (v == "unknown") return true;
    if (v.size() != 14 || v.substr(0, 2) != "k-") return false;
    for (char c : v.substr(2)) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

inline Caps parse(std::string_view text) {
    Caps c;
    bool id_ok = true;
    while (!text.empty()) {
        size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        std::string_view key = line.substr(0, eq), v = line.substr(eq + 1);
        if (key == "contract") {
            c.contract = -1;  // not a number ("2;reboot"): untrusted
            if (!v.empty() && v.size() <= 4 && v.find_first_not_of("0123456789") == std::string_view::npos) {
                c.contract = 0;
                for (char ch : v) c.contract = c.contract * 10 + (ch - '0');
            }
        } else if (key == "tokens") {
            while (!v.empty()) {
                size_t sp = v.find(' ');
                if (v.substr(0, sp) == "EXECGATE") c.execgate = true;
                v = sp == std::string_view::npos ? std::string_view() : v.substr(sp + 1);
            }
        } else if (key == "stack_id") {
            id_ok = stack_id_ok(v);
            c.stack_id = v;
        }
    }
    if (c.contract != 1 || !id_ok) return {};
    c.valid = true;
    return c;
}

// One read of the small sysfs file; {} when it is missing or unreadable.
inline Caps load(const char *path = kPath) {
    char buf[4096];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    ssize_t n;
    do {
        n = ::read(fd, buf, sizeof(buf));
    } while (n < 0 && errno == EINTR);
    close(fd);
    return n > 0 ? parse(std::string_view(buf, static_cast<size_t>(n))) : Caps{};
}

}  // namespace krilikd_caps
