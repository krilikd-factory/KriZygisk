#pragma once

namespace zn {

// Scan /data/adb/modules/*/zn_modules.txt and load matching Zygisk Next modules
// `connect_retry` is the number of daemon connection attempts (1s apart).
void loadAllModules(unsigned char connect_retry = 1);

// Loads ZN modules for a native service (ZN_OTHER) from the plan, switches and descriptors the
// injector pushes over `boot_fd`, without opening the daemon's socket; reports results back on it.
bool loadModulesFromBootstrapFd(int boot_fd);

// Returns true when any ZN module or ByteHook trampoline state requires libzygisk.so
// to remain mapped across app specialization.
bool hasResidentState();

}  // namespace zn
