// Small helpers shared by the injector and the ptracer (C API).
#pragma once

#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Nothing clears task->ptrace_message before Linux 5.3, so the pid a ptrace event stores there
// stays readable through PTRACE_GETEVENTMSG, in that task and in every child forked from it.
// From 5.3 ptrace_report_syscall() zeroes it when the tracee resumes, and 5.19 every stop does.
bool kernel_keeps_ptrace_message(void);

/// Calls `fn(line, len, ctx)` for each line of `fp` until it returns false. With `trim`, trailing
/// "\n", "\r" and " " and leading " " are removed; without it the line keeps its newline.
void zkd_file_readline(bool trim, FILE *fp, bool (*fn)(const char *line, size_t len, void *ctx),
                       void *ctx);

// memfd names zygiskd gives the module libraries it hands out (loader/src/daemon/zygiskd.c keeps
// the same strings). /proc/<pid>/maps shows such a mapping as "/memfd:<name> (deleted)", so the
// names are neutral and the maps scrub matches the full "/memfd:<name>" prefix.
// The set is KriZygisk's own since the fingerprint-divergence pass (UPSTREAM.md): it keeps the
// ART "<x>-code-cache" family style, matches no stock mapping and shares no name with upstream's
// documented set, which fork-specific detector scans key on.
#define ZKD_ZYGISK_MODULE_MEMFD_NAME "app-code-cache"
#define ZKD_ZN_MODULE_MEMFD_NAME "native-code-cache"
#define ZKD_MEMFD_MAPS_PREFIX "/memfd:"
#define ZKD_ZYGISK_MODULE_MAPS_PREFIX ZKD_MEMFD_MAPS_PREFIX ZKD_ZYGISK_MODULE_MEMFD_NAME
#define ZKD_ZN_MODULE_MAPS_PREFIX ZKD_MEMFD_MAPS_PREFIX ZKD_ZN_MODULE_MEMFD_NAME
// Kernels without memfd_create get an unlinked file "<work dir>/.<name>.XXXXXX" instead
// (library_tmpfile in zygiskd.c); maps shows it as ".../.<name>.XXXXXX (deleted)".
// Name of the memfd that backs every covered mapping when memfd_cover is on (clean.cpp). ART's
// JIT creates "jit-cache" (runtime/jit/jit_memory_region.cc) and maps both views of it with
// MemMap::MapFile, so on Android 10 and later the one executable mapping an app legitimately
// has is file-backed and reads as "/memfd:jit-cache (deleted)". A covered image takes the same
// name for that reason: the alternative is anonymous executable memory, which modern ART never
// produces. One memfd serves the whole process, so a scan that counts inodes under this name
// sees one more than a clean process has, whatever is covered; clean.cpp says why, with the
// maps lines it was matched against.
#define ZKD_COVER_MEMFD_NAME "jit-cache"
#define ZKD_COVER_MAPS_PREFIX ZKD_MEMFD_MAPS_PREFIX ZKD_COVER_MEMFD_NAME

#define ZKD_ZYGISK_MODULE_FALLBACK_MAPS_PREFIX "/." ZKD_ZYGISK_MODULE_MEMFD_NAME "."
#define ZKD_ZN_MODULE_FALLBACK_MAPS_PREFIX "/." ZKD_ZN_MODULE_MEMFD_NAME "."

// Basenames of the two programs customize.sh installs into "<module dir>/bin", with the ABI
// width appended ("kzd64", "kzmon32"). Up to v4.6 these were "zygiskd" and "zygisk-ptrace",
// which are Zygisk Next's own names and the ones ReZygisk kept when it forked it; a scan that
// can read the process list therefore found one PID that matched both projects, and reported it
// under both. These names are KriZygisk's own, and the daemon's log tag follows them, because
// it is the basename of argv[0] (loader/src/daemon/main.c).
#define ZKD_DAEMON_BIN_BASE "kzd"
#define ZKD_MONITOR_BIN_BASE "kzmon"
// A hot install over v4.6 or earlier has to find and stop the monitor that is still running
// under the name those versions installed it with ("zygisk-ptrace<abi>"). The marker is this
// substring of it rather than the whole name, because the whole name is one of the strings
// being dropped and would come straight back into the monitor binary as a literal; "ptrace"
// is in every build already, as the libc symbol the monitor imports.
#define ZKD_LEGACY_MONITOR_BIN_MARK "ptrace"

/// dlopen()s a library from a memory-backed descriptor (android_dlopen_ext with
/// ANDROID_DLEXT_USE_LIBRARY_FD). `name` may be NULL or "" for ZKD_ZYGISK_MODULE_MAPS_PREFIX.
void *DlopenMem(int memfd, int flags, const char *name);

#ifdef __cplusplus
}
#endif
