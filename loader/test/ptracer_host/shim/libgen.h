// Host shim: bionic's basename()/dirname() take const char * and never modify the argument;
// glibc's <libgen.h> declares the POSIX versions with char *. The monitor relies on bionic's.
#pragma once
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif
char *kzt_dirname(const char *path);
#ifdef __cplusplus
}
#endif
#define dirname(p) kzt_dirname(p)
