#pragma once
// Which argv[0] names a running Zygote has. A Zygote rewrites its argv[0] after start
// ("zygote64", "zygote"; "zygote32" and "zygote_secondary" on some 64/32 setups), so this is
// what /proc/<pid>/cmdline shows for it. Only these exact names count: a prefix match would
// also take helpers such as "zygote_next". Ported from NyaZygisk 38cb3b7 (GPL-3.0).
#include <string_view>

constexpr bool is_zygote_name(std::string_view base) {
    return base == "zygote" || base == "zygote64" || base == "zygote32" || base == "zygote_secondary";
}
