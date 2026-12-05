// Host shim for ByteHook: ByteHook is Android-only and is NOT exercised on host.
// bytehook_init() fails, so zn_hook never selects it here, except in the one test that
// switches on a stand-in for it (test_main.cpp).
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
#define BYTEHOOK_MODE_MANUAL 1
#define BYTEHOOK_STATUS_CODE_OK 0
#define BYTEHOOK_STATUS_CODE_ORIG_ADDR 23
typedef void* bytehook_stub_t;
typedef void (*bytehook_hooked_t)(bytehook_stub_t, int, const char*, const char*, void*, void*, void*);
int bytehook_init(int mode, bool debug);
bytehook_stub_t bytehook_hook_single(const char*, const char*, const char*, void*, bytehook_hooked_t, void*);
int bytehook_unhook(bytehook_stub_t);
int bytehook_add_ignore(const char* caller_path_name);
#ifdef __cplusplus
}
#endif
