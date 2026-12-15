// Host test for zygote_keeps_mount (loader/src/injector/zygote_unmount.hpp): which module traces
// make Zygote keep its mounts instead of detaching them before an app fork.
#include <cstdio>
#include <cstdlib>

#include "zygote_unmount.hpp"

static int failures;

static void expect(const char *target, const char *opts, bool magisk, const char *want) {
    const char *got = zygote_keeps_mount(target, opts, magisk);
    bool ok = want == nullptr ? got == nullptr : got != nullptr && std::string(got) == want;
    std::printf("%s %-24s %-28s magisk=%d -> %s\n", ok ? "ok  " : "FAIL", target, opts, magisk,
                got ? got : "detach");
    failures += !ok;
}

int main() {
    // mountinfo's optional fields: a shared mount (its own peer group), a slave of one, both.
    expect("/system/bin/app", "rw,relatime shared:12", false, "shared trace without a master");
    expect("/system/bin/app", "rw,relatime shared:12", true, "shared trace without a master");
    expect("/system/bin/app", "rw,relatime master:12", false, nullptr);
    expect("/system/bin/app", "rw,relatime shared:40 master:12", false, nullptr);
    expect("/system/bin/app", "rw,relatime", false, nullptr);
    // The rules that were there before.
    expect("/system/fonts/x.ttf", "ro master:3", false, "font overlay");
    expect("/product", "ro master:3", false, "/product overlay");
    expect("/product/overlay", "ro master:3", false, nullptr);
    expect("/product/overlay", "ro master:3", true, "/product overlay");
    expect("/product/bin/tool", "ro master:3", true, nullptr);
    // A shared trace is kept whatever else holds for it.
    expect("/product/bin/tool", "ro shared:7", true, "shared trace without a master");
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
