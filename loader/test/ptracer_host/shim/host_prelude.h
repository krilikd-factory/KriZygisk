// Included first in every monitor source built for the host (run.sh -include): what bionic
// headers bring in transitively and glibc's do not.
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <signal.h>
#include <string.h>
#include <sys/user.h>
#include <time.h>
#ifdef __cplusplus
extern "C" {
#endif
extern const char *const sys_signame[];
#ifdef __cplusplus
}
#endif
