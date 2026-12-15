// Dobby stand-in for the zn_hook host harness. It follows Dobby's patching protocol, not its
// code generation: DobbyHook writes a block of trampoline memory first and the first bytes of
// the target last, both through quiesce::patch_code (which is what the wrapped DobbyCodePatch
// is in the module), and reports success whatever those writes returned; DobbyDestroy writes
// the saved bytes back, forgets the hook and reports success as well. Tests compare bytes;
// they never execute a patched target.
#include <dobby.h>
#include <string.h>
#include <sys/mman.h>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>
#include "linker.hpp"
#include "quiesce.hpp"

namespace {
struct FakeHook {
    void* target;
    uint8_t saved[zn_host::kDetourBytes];
};
std::mutex g_dobby_mu;
std::vector<FakeHook> g_dobby_hooks;
}  // namespace
extern "C" int DobbyHook(void* target, dobby_dummy_func_t replace, dobby_dummy_func_t* origin) {
    std::lock_guard<std::mutex> lk(g_dobby_mu);
    for (auto& h : g_dobby_hooks)
        if (h.target == target) return RT_FAILED;
    void* tramp = mmap(nullptr, 4096, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) return RT_FAILED;
    FakeHook h{target, {}};
    memcpy(h.saved, target, sizeof h.saved);
    quiesce::patch_code(tramp, h.saved, sizeof h.saved);  // "relocated original"
    uint8_t detour[zn_host::kDetourBytes];
    memset(detour, zn_host::kDetourFill, sizeof detour);
    memcpy(detour, &replace, sizeof replace);
    quiesce::patch_code(target, detour, sizeof detour);
    if (origin != nullptr) *origin = reinterpret_cast<dobby_dummy_func_t>(tramp);
    g_dobby_hooks.push_back(h);
    return RT_SUCCESS;
}
extern "C" int DobbyDestroy(void* target) {
    std::lock_guard<std::mutex> lk(g_dobby_mu);
    for (size_t i = 0; i < g_dobby_hooks.size(); ++i) {
        if (g_dobby_hooks[i].target != target) continue;
        quiesce::patch_code(target, g_dobby_hooks[i].saved, sizeof g_dobby_hooks[i].saved);
        g_dobby_hooks.erase(g_dobby_hooks.begin() + static_cast<std::ptrdiff_t>(i));
        return RT_SUCCESS;
    }
    return RT_FAILED;
}
namespace zn_host {
size_t dobby_hook_count() {
    std::lock_guard<std::mutex> lk(g_dobby_mu);
    return g_dobby_hooks.size();
}
}  // namespace zn_host
