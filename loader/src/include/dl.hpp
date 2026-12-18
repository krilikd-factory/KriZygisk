#pragma once

#include <dlfcn.h>

#include "zkd_misc.h"

inline constexpr const char kZygiskModuleMemfdName[] = ZKD_ZYGISK_MODULE_MEMFD_NAME;
inline constexpr const char kZnModuleMemfdName[] = ZKD_ZN_MODULE_MEMFD_NAME;
inline constexpr const char kZygiskModuleMapsPrefix[] = ZKD_ZYGISK_MODULE_MAPS_PREFIX;
inline constexpr const char kZnModuleMapsPrefix[] = ZKD_ZN_MODULE_MAPS_PREFIX;
inline constexpr const char kZygiskModuleFallbackMapsPrefix[] =
    ZKD_ZYGISK_MODULE_FALLBACK_MAPS_PREFIX;
inline constexpr const char kZnModuleFallbackMapsPrefix[] = ZKD_ZN_MODULE_FALLBACK_MAPS_PREFIX;
inline constexpr const char kCoverMemfdName[] = ZKD_COVER_MEMFD_NAME;

// C++ callers may leave out the display name.
inline void *DlopenMem(int memfd, int flags) { return DlopenMem(memfd, flags, nullptr); }
