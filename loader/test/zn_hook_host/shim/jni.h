// Host shim for <jni.h>: only the names zygisk.hpp mentions.
#pragma once
#include <stdint.h>
typedef int32_t jint;
struct _JNIEnv;
typedef struct _JNIEnv JNIEnv;
typedef struct { const char* name; const char* signature; void* fnPtr; } JNINativeMethod;
