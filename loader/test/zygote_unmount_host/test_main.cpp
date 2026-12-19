// Host test for zygote_keeps_mount (loader/src/injector/zygote_unmount.hpp): which module traces
// make Zygote keep its mounts instead of detaching them before an app fork.
#include <cstdio>
#include <cstdlib>

#include "zygote_unmount.hpp"

static int failures;

static void expect(const char *target, const char *opts, bool magisk, const char *want) {
    const char *got = zygote_keeps_mount(target, opts);
    bool ok = want == nullptr ? got == nullptr : got != nullptr && std::string(got) == want;
    std::printf("%s %-24s %-28s magisk=%d -> %s\n", ok ? "ok  " : "FAIL", target, opts, magisk,
                got ? got : "detach");
    failures += !ok;
}

int main() {
    // mountinfo's optional fields: a shared mount (its own peer group), a slave of one, both.
    // A slave-and-shared mount (master:N + shared:M) is kept too: its detach can propagate
    // sideways to already-forked siblings (NyaZygisk 463d62b).
    expect("/system/bin/app", "rw,relatime shared:12", false, "shared trace");
    expect("/system/bin/app", "rw,relatime shared:12", true, "shared trace");
    expect("/system/bin/app", "rw,relatime master:12", false, nullptr);
    expect("/system/bin/app", "rw,relatime shared:40 master:12", false, "shared trace");
    expect("/system/bin/app", "rw,relatime", false, nullptr);
    // Font and /product overlays.
    expect("/system/fonts/x.ttf", "ro master:3", false, "font overlay");
    expect("/product", "ro master:3", false, "overlay");
    // /product overlays are kept for every root now, not only Magisk.
    expect("/product/overlay", "ro master:3", false, "overlay");
    expect("/product/overlay", "ro master:3", true, "overlay");
    expect("/product/bin/tool", "ro master:3", true, nullptr);
    // '/' path boundaries: /product/bin itself is detachable, /productfoo is not a /product path.
    expect("/product/bin", "ro master:3", false, nullptr);
    expect("/productfoo", "ro master:3", false, nullptr);
    // Resource overlays on the other partitions (NyaZygisk 463d62b).
    expect("/system/overlay", "ro master:3", false, "overlay");
    expect("/system_ext/overlay/pkg.apk", "ro master:3", false, "overlay");
    expect("/vendor/overlay", "ro master:3", true, "overlay");
    expect("/odm/overlay", "ro master:3", false, "overlay");
    expect("/my_product", "ro master:3", false, "overlay");
    expect("/my_product_extra", "ro master:3", false, nullptr);
    // The "/overlay" match is a whole path component, not a prefix of a longer name.
    expect("/vendor/overlayish", "ro master:3", false, nullptr);
    expect("/data/x/overlay", "ro master:3", false, "overlay");
    // A shared trace is kept whatever else holds for it.
    expect("/product/bin/tool", "ro shared:7", true, "shared trace");

    // Child-zygote fd guard (NyaZygisk 6db1ec7): which open fds pin a Clean trace.
    auto fd = [](const char *path, const char *trace, bool want) {
        bool got = zku_fd_under_trace(path, trace);
        bool ok = got == want;
        std::printf("%s fd %-36s under %-22s -> %d\n", ok ? "ok  " : "FAIL", path, trace, got);
        failures += !ok;
    };
    fd("/data/adb/modules/m/system/lib64/x.so", "/data/adb/modules", true);
    fd("/data/adb/modules", "/data/adb/modules", true);
    fd("/data/adb/modulesX/f", "/data/adb/modules", false);   // '/' boundary
    fd("/system/fonts/a.ttf", "/system/fonts/a.ttf", true);    // file bind mount
    fd("/system/fonts/a.ttf (deleted)", "/system/fonts", false);
    fd("/dev/null", "/dev", false);
    fd("/dev/__properties__/x", "/", false);
    fd("socket:[1234]", "/", false);
    fd("anon_inode:[eventfd]", "/", false);
    fd("", "/system", false);
    fd("/apex/com.android.art/lib64/libart.so", "/system", false);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
