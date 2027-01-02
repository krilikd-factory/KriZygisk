#pragma once

#include <jni.h>
#include <sys/types.h>

#include <cstdint>
#include <string>
#include <vector>

struct mount_info {
    unsigned int id;
    unsigned int parent;
    dev_t device;
    std::string root;
    std::string target;
    std::string vfs_options;
    std::string type;
    std::string source;
    std::string fs_options;
    std::string raw_info;
};

bool hook_entry(void *start_addr, size_t block_size);
// debug_bisect N: inject, clean up and unmap at Zygote's first VM thread, with no hook.

void hookJniNativeMethods(JNIEnv *env, const char *clz, JNINativeMethod *methods, int numMethods);

void clean_libc_trace();

bool clean_linker_trace(const char *path, size_t loaded_modules, size_t unloaded_modules,
                        bool unload_soinfo, uintptr_t *out_base = nullptr,
                        size_t *out_size = nullptr);

bool is_anonymous_memory_enabled();
bool is_custom_linker_enabled();
bool is_lsplt_engine_configured();

// Reads anonymous_memory and custom_linker once for the process about to start: with
// `for_child` the fork child uses the copy, otherwise the calling process itself.
void take_config_snapshot(bool for_child);
// The snapshot's value where it applies to this process, else a fresh read of config.prop.
bool config_anonymous_memory();
bool config_custom_linker();
// Back a covered mapping with a memfd named like ART's JIT cache instead of anonymous memory:
// on unless config.prop carries "memfd_cover=0". Only read on the anonymous_memory path, and
// falls back to it wherever policy refuses an executable memfd mapping.
bool is_memfd_cover_enabled();
bool config_memfd_cover();
// The last snapshot's anonymous_memory, whoever took it (Zygote's own view right before a fork).
bool config_snapshot_anonymous_memory();
// Makes the given switches this process's snapshot (ZN_OTHER: sent by the injector).
void set_config_snapshot(bool anonymous_memory, bool custom_linker, bool memfd_cover);
// Installs the config switches the root ptracer parsed from config.prop (bitmask per
// fwd_config.hpp). Once installed, every is_*_enabled() and take_config_snapshot() in this
// process answers from the forwarded copy instead of opening config.prop.
void install_forwarded_config(unsigned bits);
// True when config.prop's debug_bisect names this fwd_config::kBisect* step (forwarded only).
bool debug_bisect(unsigned bit);

struct SavedCfiShadow {
    uintptr_t dst_addr = 0;
    std::vector<uint8_t> shadow_data;
};

SavedCfiShadow backup_cfi_shadow(uintptr_t base, size_t size);
bool restore_cfi_shadow(const SavedCfiShadow &saved);

// Mark [base, base+size) as kUncheckedShadow in the CFI shadow, so cross-DSO CFI
// checks that land in a module we mapped ourselves (which bionic never
// registered) are allowed instead of aborting. No-op when no CFI shadow exists.
uint64_t register_cfi_unchecked(uintptr_t base, size_t size);
// Once in the Zygote before its first fork: finds the shadow, so a child's first
// register_cfi_unchecked does not read /proc/self/maps. No-op after the first call.
void prime_cfi_shadow();
// Returns the slots it changed; unregister_cfi_unchecked takes them back for the same range
// when the module is unmapped again.
void unregister_cfi_unchecked(uintptr_t base, size_t size, uint64_t slots);
// Right before libzygisk.so unmaps itself: its granules go back from unchecked to invalid, as
// bionic leaves those of a library it unloads, except where another executable mapping shares
// the granule. Otherwise the app's "[anon:cfi shadow]" keeps unchecked slots over address space
// where nothing is mapped any more (NyaZygisk cfaa6a0 clears them the same way).
void clear_cfi_shadow_for_unmap(uintptr_t base, size_t size);

// `scrub_phdrs` additionally erases the program headers from the anonymized copy. Only
// for an image the linker no longer knows about, such as libzygisk.so after
// clean_linker_trace; a module's headers stay readable because its soinfo may still be
// live and dl_iterate_phdr would hand a walker the zeroed table.
int spoof_virtual_maps(const char *path_substr, bool private_only = true,
                       bool clear_write_permission = false, bool scrub_phdrs = false);
int spoof_fd_maps(int fd, bool private_only = true);
int spoof_loaded_object_maps(uintptr_t address, bool private_only = true);

// Identity of one memfd (or unlinked fallback file) a module was loaded from, captured while
// its descriptor was still open. The /proc/<pid>/maps line of such a mapping keeps this
// dev:inode after the descriptor is closed and the name is "(deleted)", so the scrub matches
// on identity instead of a compiled-in "/memfd:<name>" needle. That is what lets the daemon
// give the memfds a per-boot name (zygiskd.c) without a public, fork-specific string for a
// detector to key on, and it matches the same mapping whatever the daemon called it, so a hot
// install that leaves an older Zygote's injector resident still scrubs the newer daemon's memfds.
struct MapIdentity {
    dev_t dev;
    ino_t ino;
};

// Anonymize this process's own mappings of the given module memfds/fallback files, matched by
// the dev:inode captured at load. Replaces the former "/memfd:<name>" / "/.<name>." name scan;
// the identities are collected in HookContext::module_map_identity as each module is loaded.
void spoof_module_maps(const MapIdentity *ids, size_t count, bool clear_write_permission);

// Close the cover memfd descriptor once this process is done covering (after the final
// self-spoof), so /proc/<pid>/fd no longer lists an open "/memfd:jit-cache" that a clean app
// does not hold. The published views and the writable alias stay mapped and usable; a late
// cover pass, if any, falls back to the anonymous path. Idempotent and safe when unused.
void seal_cover();

void spoof_zygote_fossil(char *search_from, char *search_to, const char *anchor);

void send_seccomp_event_if_needed();

void trigger_zygote_hooks();

// `proc_target` names the /proc entry whose mountinfo is read ("self", "self/task/<tid>").
std::vector<mount_info> check_zygote_traces(uint32_t info_flags, size_t round,
                                            const char *proc_target = "self");
