#pragma once

#include <android/log.h>
#include <errno.h>

#ifndef LOG_TAG
#if defined(__LP64__)
#define LOG_TAG "zygisk-core64"
#else
#define LOG_TAG "zygisk-core32"
#endif
#endif

#include "../external/lsplt/lsplt/src/main/jni/logging.hpp"

// Log hygiene (2026-12). Once an app process is specialized, what libzygisk writes to logcat
// carries the app's own uid, so the app can read it back - a detector found
// "zygisk-core64: modules unloaded" that way. libzygisk sets kz_log_quiet there in release
// builds and from then on writes nothing; zygote, system_server, the monitor and debug builds
// log as before. Weak: binaries without libzygisk (the monitor) have no such symbol.
#ifndef LOG_DISABLED
#ifdef __cplusplus
extern "C" {
#endif
extern int kz_log_quiet __attribute__((weak));
#ifdef __cplusplus
}
#endif
#define KZ_LOG_OPEN() (&kz_log_quiet == 0 || kz_log_quiet == 0)
#undef LOGI
#undef LOGW
#undef LOGE
#undef LOGF
#define LOGI(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__) : 0)
#define LOGW(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__) : 0)
#define LOGE(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__) : 0)
#define LOGF(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_FATAL, LOG_TAG, __VA_ARGS__) : 0)
#endif
