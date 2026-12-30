#pragma once
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap);
int __android_log_write(int prio, const char *tag, const char *text);
#ifdef __cplusplus
}
#endif
