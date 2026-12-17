#pragma once

enum TraceMode {
    UNKNOWN = 0,
    SPAWN = 1,
    STANDALONE = 2,
    SYSTEM_SERVER = 3,
    // NyaZygisk: libsys_bridge.so into init (init_agent=1), and ZN modules into a native
    // service named in zn_modules.txt (zn_services=1).
    INIT_AGENT = 4,
    ZN_OTHER = 5,
};
