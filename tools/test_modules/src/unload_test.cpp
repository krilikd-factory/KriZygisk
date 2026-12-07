// KriZygisk test module (Zygisk API): DLCLOSE_MODULE_LIBRARY really unloads the library.
// Not shipped; see zygisk_test.cpp. In the target process (<module dir>/target, default
// com.android.settings) it asks to be unloaded and its destructor logs "unload ok <pid>"
// (tag KZTest) when the loader dlcloses it. Every other process unloads it silently.
#include <android/log.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "api.hpp"

namespace {

bool g_target = false;

__attribute__((destructor)) void on_unload() {
    if (g_target) __android_log_print(ANDROID_LOG_INFO, "KZTest", "unload ok %d", getpid());
}

class UnloadModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api *api, JNIEnv *env) override {
        api_ = api;
        env_ = env;
    }
    void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
        char want[128] = "com.android.settings";
        int dir = api_->getModuleDir();
        if (dir >= 0) {
            int t = openat(dir, "target", O_RDONLY | O_CLOEXEC);
            if (t >= 0) {
                ssize_t n = read(t, want, sizeof(want) - 1);
                if (n > 0) want[n] = '\0', want[strcspn(want, "\r\n")] = '\0';
                close(t);
            }
            close(dir);
        }
        if (args->nice_name) {
            const char *s = env_->GetStringUTFChars(args->nice_name, nullptr);
            g_target = s && strcmp(s, want) == 0;
            if (s) env_->ReleaseStringUTFChars(args->nice_name, s);
        }
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }
    void preServerSpecialize(zygisk::ServerSpecializeArgs *) override {
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }

private:
    zygisk::Api *api_ = nullptr;
    JNIEnv *env_ = nullptr;
};

}  // namespace

REGISTER_ZYGISK_MODULE(UnloadModule)
