#pragma once

// The one reader of config.prop in libzygisk.so (the feature toggles in clean.cpp and the
// PLT engine choice in zn_hook.cpp).

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace config_prop {

#define KZ_CONFIG_PROP_STR_(x) #x
#define KZ_CONFIG_PROP_STR(x) KZ_CONFIG_PROP_STR_(x)
#ifdef WORK_DIRECTORY
inline constexpr const char *kPath = KZ_CONFIG_PROP_STR(WORK_DIRECTORY) "/config.prop";
#else
inline constexpr const char *kPath = "/data/system_de/nyazygisk/config.prop";
#endif
#undef KZ_CONFIG_PROP_STR
#undef KZ_CONFIG_PROP_STR_

// One pass over config.prop. Bit i of the result is set when a line is exactly needles[i],
// a whole "key=value" (trailing spaces, tabs, CR and LF do not count). With `first_only` the
// pass ends at the first line that is one of the needles, so the earliest such line decides
// and at most one bit is set. 0 when the file cannot be opened. At most 32 needles.
__attribute__((noinline)) inline unsigned scan(const char *const *needles, size_t n,
                                               bool first_only) {
    unsigned found = 0;
    FILE *fp = fopen(kPath, "re");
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

}  // namespace config_prop
