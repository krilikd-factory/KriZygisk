// KriZygisk test module (Zygisk API): one check per Zygisk feature, in one app process only.
// Not part of the KriZygisk module or its release ZIP; built by tools/test_modules/build.sh
// for the emulator test (ci.yml, "Emulator e2e") and for manual checks on a phone.
//
// The target process is the one named in <module dir>/target (default com.android.settings;
// e2e.sh writes a stock app with a uid of its own there, so DenyList flags can be seen).
// Every other process gets DLCLOSE_MODULE_LIBRARY at once and is left alone. In the target,
// one logcat line per check, tag KZTest, "<check> ok|FAIL <detail>":
//   flags      getFlags() (PROCESS_ON_DENYLIST shown as "denylist")
//   companion  connectCompanion(): the root companion answers its uid (0)
//   fd         exemptFd(): a descriptor opened in preAppSpecialize is still open afterwards
//   fdsan      the app keeps the fdsan level Zygote had (bionic's fork() switches it off)
//   jni        hookJniNativeMethods(): android.os.Process.getUidForName("kztest_jni") -> 4243
//   plt        pltHookRegister/Commit on libandroid_runtime.so: getgrnam("kztest_plt") as
//              reached through Process.getGidForName -> 4242
// Nothing is changed for any other name; no property, identifier or account is read.
#include <android/log.h>
#include <fcntl.h>
#include <grp.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include "api.hpp"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "KZTest", __VA_ARGS__)

extern "C" __attribute__((weak)) int android_fdsan_get_error_level();

namespace {

constexpr jint kJniUid = 4243;
constexpr gid_t kPltGid = 4242;

jint (*orig_getUidForName)(JNIEnv *, jclass, jstring) = nullptr;
group *(*orig_getgrnam)(const char *) = nullptr;

jint hooked_getUidForName(JNIEnv *env, jclass clazz, jstring name) {
    const char *s = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    bool ours = s && strcmp(s, "kztest_jni") == 0;
    if (s) env->ReleaseStringUTFChars(name, s);
    if (ours) return kJniUid;
    return orig_getUidForName ? orig_getUidForName(env, clazz, name) : -1;
}

group *hooked_getgrnam(const char *name) {
    static char gr_name[] = "kztest_plt";
    static group g{gr_name, nullptr, kPltGid, nullptr};
    if (name && strcmp(name, "kztest_plt") == 0) return &g;
    return orig_getgrnam ? orig_getgrnam(name) : nullptr;
}

bool find_mapping(const char *suffix, dev_t *dev, ino_t *ino) {
    FILE *f = fopen("/proc/self/maps", "re");
    if (!f) return false;
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof(line), f)) {
        unsigned maj, min;
        unsigned long inode;
        char path[256] = "";
        if (sscanf(line, "%*lx-%*lx %*4s %*lx %x:%x %lu %255s", &maj, &min, &inode, path) < 4) continue;
        size_t n = strlen(path), m = strlen(suffix);
        if (inode != 0 && n >= m && strcmp(path + n - m, suffix) == 0) {
            *dev = makedev(maj, min);
            *ino = inode;
            found = true;
        }
    }
    fclose(f);
    return found;
}

class TestModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api *api, JNIEnv *env) override {
        api_ = api;
        env_ = env;
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
        if (!is_target(args->nice_name)) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        target_ = true;
        flags_ = api_->getFlags();

        int c = api_->connectCompanion();
        if (c >= 0) {
            uint32_t uid = 0xffffffff;
            companion_ok_ = read(c, &uid, sizeof(uid)) == sizeof(uid);
            companion_uid_ = uid;
            close(c);
        }

        fd_ = open("/dev/null", O_RDONLY | O_CLOEXEC);
        fd_exempt_ = fd_ >= 0 && api_->exemptFd(fd_);

        JNINativeMethod m[] = {{"getUidForName", "(Ljava/lang/String;)I", (void *) hooked_getUidForName}};
        api_->hookJniNativeMethods(env_, "android/os/Process", m, 1);
        orig_getUidForName = reinterpret_cast<decltype(orig_getUidForName)>(m[0].fnPtr);

        dev_t dev;
        ino_t ino;
        if (find_mapping("/libandroid_runtime.so", &dev, &ino)) {
            api_->pltHookRegister(dev, ino, "getgrnam", (void *) hooked_getgrnam, (void **) &orig_getgrnam);
            plt_commit_ = api_->pltHookCommit();
        }
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs *) override {
        if (!target_) return;
        LOG("flags ok 0x%x%s", flags_, (flags_ & zygisk::PROCESS_ON_DENYLIST) ? " denylist" : "");
        LOG("companion %s uid=%d", companion_ok_ && companion_uid_ == 0 ? "ok" : "FAIL", (int) companion_uid_);
        LOG("fd %s exempt=%d", fd_ >= 0 && fd_exempt_ && fcntl(fd_, F_GETFD) != -1 ? "ok" : "FAIL", fd_exempt_);
        const int fdsan = android_fdsan_get_error_level ? android_fdsan_get_error_level() : -1;
        LOG("fdsan %s level=%d", fdsan != 0 ? "ok" : "FAIL", fdsan);
        jclass p = env_->FindClass("android/os/Process");
        jint uid = -1, gid = -1;
        if (p) {
            jstring a = env_->NewStringUTF("kztest_jni"), b = env_->NewStringUTF("kztest_plt");
            jmethodID u = env_->GetStaticMethodID(p, "getUidForName", "(Ljava/lang/String;)I");
            jmethodID g = env_->GetStaticMethodID(p, "getGidForName", "(Ljava/lang/String;)I");
            if (u) uid = env_->CallStaticIntMethod(p, u, a);
            if (g) gid = env_->CallStaticIntMethod(p, g, b);
            if (env_->ExceptionCheck()) env_->ExceptionClear();
            env_->DeleteLocalRef(a);
            env_->DeleteLocalRef(b);
            env_->DeleteLocalRef(p);
        } else if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
        }
        LOG("jni %s getUidForName=%d", uid == kJniUid ? "ok" : "FAIL", uid);
        LOG("plt %s getGidForName=%d commit=%d", gid == (jint) kPltGid ? "ok" : "FAIL", gid, plt_commit_);
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs *) override {
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }

private:
    bool is_target(jstring nice) {
        char want[128] = "com.android.settings";
        int dir = api_->getModuleDir();
        if (dir >= 0) {
            int t = openat(dir, "target", O_RDONLY | O_CLOEXEC);
            if (t >= 0) {
                ssize_t n = read(t, want, sizeof(want) - 1);
                if (n > 0) {
                    want[n] = '\0';
                    want[strcspn(want, "\r\n")] = '\0';
                }
                close(t);
            }
            close(dir);
        }
        if (!nice) return false;
        const char *s = env_->GetStringUTFChars(nice, nullptr);
        bool yes = s && strcmp(s, want) == 0;
        if (s) env_->ReleaseStringUTFChars(nice, s);
        return yes;
    }

    zygisk::Api *api_ = nullptr;
    JNIEnv *env_ = nullptr;
    bool target_ = false, companion_ok_ = false, fd_exempt_ = false, plt_commit_ = false;
    uint32_t flags_ = 0, companion_uid_ = 0xffffffff;
    int fd_ = -1;
};

void companion(int client) {
    uint32_t uid = getuid();
    (void) !write(client, &uid, sizeof(uid));
}

}  // namespace

REGISTER_ZYGISK_MODULE(TestModule)
REGISTER_ZYGISK_COMPANION(companion)
