// Shaped like a module built for API < 29 whose C++ thread_local has a destructor: no PT_TLS, the
// destructor goes to libc with the library's own handle.
extern int __cxa_thread_atexit_impl(void (*)(void *), void *, void *) __attribute__((weak));
static char handle_in_image;
static void dtor(void *p) { ++*(int *) p; }
__attribute__((visibility("default"))) int use_thread_local(int *count) {
    return __cxa_thread_atexit_impl ? __cxa_thread_atexit_impl(dtor, count, &handle_in_image) : -1;
}
__attribute__((visibility("default"))) int answer(void) { return 42; }
