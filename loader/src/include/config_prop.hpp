#pragma once

// The one reader of config.prop in libzygisk.so (the feature toggles in clean.cpp and the
// PLT engine choice in zn_hook.cpp).

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "obfstr.hpp"

namespace config_prop {

// The config.prop path is kept obfuscated so the work-dir string is not left in libzygisk.so's
// .rodata (copied into app anonymous memory when anonymous-memory mode is on).
#define KZ_CONFIG_PROP_STR_(x) #x
#define KZ_CONFIG_PROP_STR(x) KZ_CONFIG_PROP_STR_(x)
#ifdef WORK_DIRECTORY
#define KZ_CONFIG_PROP_PATH KZ_CONFIG_PROP_STR(WORK_DIRECTORY) "/config.prop"
#else
#define KZ_CONFIG_PROP_PATH "/data/system_de/kzd/config.prop"
#endif

// Plaintext path, for host tests and tools only. Not odr-used by libzygisk.so (scan() below
// decodes an obfuscated copy), so it is not emitted into the injected library's .rodata.
inline constexpr const char *kPath = KZ_CONFIG_PROP_PATH;

// One pass over config.prop. Bit i of the result is set when a line is exactly needles[i],
// a whole "key=value" (trailing spaces, tabs, CR and LF do not count). With `first_only` the
// pass ends at the first line that is one of the needles, so the earliest such line decides
// and at most one bit is set. 0 when the file cannot be opened. At most 32 needles.
__attribute__((noinline)) inline unsigned scan(const char *const *needles, size_t n,
                                               bool first_only) {
    unsigned found = 0;
    FILE *fp = fopen(OBF(KZ_CONFIG_PROP_PATH).c_str(), "re");
    if (fp == nullptr) return 0;
    char line[128];
    while (fgets(line, sizeof(line), fp) != nullptr) {
        char *end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' ||
                              end[-1] == '\t')) {
            *--end = '\0';
        }
        for (size_t i = 0; i < n; i++) {
            if (strcmp(line, needles[i]) == 0) found |= 1u << i;
        }
        if (first_only && found != 0) break;
    }
    fclose(fp);
    return found;
}

#undef KZ_CONFIG_PROP_STR
#undef KZ_CONFIG_PROP_STR_
#undef KZ_CONFIG_PROP_PATH

}  // namespace config_prop
