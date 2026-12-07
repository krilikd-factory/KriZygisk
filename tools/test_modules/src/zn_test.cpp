// KriZygisk test module (Zygisk Next API): inline and PLT hooks inside Zygote.
// Not shipped; see zygisk_test.cpp. Loaded into Zygote through zn_modules.txt; logs (tag
// KZTest, process zygote64):
//   zn-inline ok|FAIL   inlineHook() on a function of this library: the call reaches the hook
//   zn-plt ok|FAIL      pltHook() on this library's own import of getppid: the call reaches
//                       the hook; Zygote's other libraries keep the real getppid
// Both hooks are undone right after the check, so nothing in Zygote stays changed.
#include <android/log.h>
#include <dlfcn.h>
#include <unistd.h>

#include "zygisk_next_api.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "KZTest", __VA_ARGS__)

// Long enough for any inline hook's entry patch (the engine overwrites the first bytes).
extern "C" __attribute__((noinline, visibility("default"))) int kz_zn_target(int x) {
    volatile int a = x;
    for (int i = 0; i < 5; i++) a = a * 3 + i;
    return a;
}

namespace {

int (*orig_target)(int) = nullptr;
pid_t (*orig_getppid)() = nullptr;

int hooked_target(int x) { return orig_target ? orig_target(x) + 1000 : -1; }
pid_t hooked_getppid() { return 4244; }

void on_loaded(void *, const ZygiskNextAPI *api) {
    int (*volatile call)(int) = kz_zn_target;
    const int plain = call(1);
    int r1 = api->inlineHook((void *) kz_zn_target, (void *) hooked_target, (void **) &orig_target);
    int v = call(1);
    if (r1 == ZN_SUCCESS) api->inlineUnhook((void *) kz_zn_target);
    const int after = call(1);
    LOG("zn-inline %s hooked=%d plain=%d after=%d",
        r1 == ZN_SUCCESS && v == plain + 1000 && after == plain ? "ok" : "FAIL", v, plain, after);

    Dl_info info{};
    int r2 = ZN_FAILED;
    pid_t p = -1;
    if (dladdr((void *) on_loaded, &info) && info.dli_fbase) {
        r2 = api->pltHook(info.dli_fbase, "getppid", (void *) hooked_getppid, (void **) &orig_getppid);
        p = getppid();
        if (r2 == ZN_SUCCESS && orig_getppid) api->pltHook(info.dli_fbase, "getppid", (void *) orig_getppid, nullptr);
    }
    LOG("zn-plt %s getppid=%d", r2 == ZN_SUCCESS && p == 4244 ? "ok" : "FAIL", (int) p);
}

}  // namespace

extern "C" {
__attribute__((visibility("default"))) ZygiskNextModule zn_module = {ZYGISK_NEXT_API_VERSION, on_loaded};
}
