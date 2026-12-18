#pragma once

#include <android/log.h>
#include <errno.h>

// The tag the injector and the monitor log under. "zygisk-core" was KriZygisk's own, but it
// still carries the word every logcat scan greps for, and zygote's lines are readable even with
// the app-process quiet gate below; "kzcore" says the same thing without the keyword.
#ifndef LOG_TAG
#if defined(__LP64__)
#define LOG_TAG "kzcore64"
#else
#define LOG_TAG "kzcore32"
#endif
#endif

#include "../external/lsplt/lsplt/src/main/jni/logging.hpp"

// Log hygiene (2026-12). Once an app process is specialized, what libzygisk writes to logcat
// carries the app's own uid, so the app can read it back - a detector found
// "kzcore64: modules unloaded" that way. libzygisk sets kz_log_quiet there in release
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
#ifdef KZ_LOG_ALWAYS
// The monitor (libzygisk_ptrace.so) is never loaded with libzygisk: kz_log_quiet is always
// absent there, so the check is a constant and each log call site loses its test (CMakeLists).
#define KZ_LOG_OPEN() 1
#else
#define KZ_LOG_OPEN() (&kz_log_quiet == 0 || kz_log_quiet == 0)
#endif
#undef LOGI
#undef LOGW
#undef LOGE
#undef LOGF
#define LOGI(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__) : 0)
#define LOGW(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__) : 0)
#define LOGE(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__) : 0)
#define LOGF(...) (KZ_LOG_OPEN() ? __android_log_print(ANDROID_LOG_FATAL, LOG_TAG, __VA_ARGS__) : 0)

// PLOGE writes what lsplt's did ("<message> failed with <errno>: <strerror>", error priority,
// LOG_TAG, same gate), but its suffix, the errno read and strerror live once in kz_ploge
// (common/misc.c) instead of at each of the ~130 call sites in libzygisk and the monitor.
#ifdef __cplusplus
extern "C"
#endif
    void kz_ploge(const char *fmt, ...) __attribute__((format(printf, 1, 2), cold));
#undef PLOGE
#define PLOGE(...) kz_ploge(__VA_ARGS__)
#endif
