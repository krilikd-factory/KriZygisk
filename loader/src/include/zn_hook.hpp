#pragma once

#include <stddef.h>
#include <sys/types.h>

namespace zn::hook {

enum class PltEngine { kYukiPlt, kByteHook, kLsplt };

void setPltEngine(PltEngine e);
void initPltEngineFromConfig();
PltEngine getPltEngine();

// Stub slabs (one RX page and one RW page each) mapped in this process so far. A PLT hook
// that is alone on its slot needs none. For tests; nothing in the module calls it.
size_t stubSlabCount();

// Coordinates YukiPLT's process-owner guard across fork() when YukiPLT was
// initialized in the parent (e.g. a ZN module hooked a symbol in Zygote).
// Returns true if the caller must invoke afterForkParent/afterForkChild.
bool prepareFork();
void afterForkParent();
void afterForkChild();

// True if ByteHook was initialized or any inline/PLT hook chain is active
// (so libzygisk.so and its dispatch stubs must stay mapped).
bool hasActiveHooks();

// Multi-module chain-capable PLT hook. Calling with hook == previously returned
// *original unhooks that module's entry without disrupting other modules in the chain.
bool pltHook(void* base, const char* symbol, void* hook, void** original);

// One import of a whole file (every load of dev:inode) patched through LSPlt, outside the
// chain manager: the HyperOS spawner's own executable. `previous` receives what the slot
// held. Passing that value back as `replacement` takes the hook out again, and LSPlt then
// returns the image's own pages.
bool filePltPatch(dev_t dev, ino_t inode, const char* symbol, void* replacement, void** previous);

// Multi-module chain-capable inline hook. Multiple modules may hook the same target
// address; each receives an *original trampoline that chains to the previous hook
// (and ultimately to the relocated original function).
bool inlineHook(void* target, void* addr, void** original);

// Unhooks a single module's inline hook on `target` (matching `caller_addr`'s DSO
// when multiple hooks are stacked, or popping the latest hook otherwise). Calls the
// underlying unhook engine only once the last hook on `target` is removed.
bool inlineUnhook(void* target, void* caller_addr = nullptr);

}  // namespace zn::hook
