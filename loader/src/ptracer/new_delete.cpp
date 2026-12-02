// The ptracer (libzygisk_ptrace.so) without a C++ exception runtime.
//
// The ptracer is built with -fno-exceptions and catches nothing. Before, a failed allocation
// still ended in abort(): libc++abi's operator new threw std::bad_alloc, no frame handled it and
// std::terminate() aborted. Two things linked libc++abi's exception runtime and the DWARF
// unwinder (about 45 KB on arm64) into the executable only for that:
// - libc++abi's operator new/delete, whose operator new throws;
// - libc++'s prebuilt std::string (an extern template in libc++_static.a, built with
//   exceptions), whose exception tables keep the C++ personality routine and the unwinder.
// So the allocation functions are defined here and abort directly (the same end as before), and
// the std::string code the ptracer uses is instantiated here, under -fno-exceptions, where a
// length error aborts as an uncaught one did. libzygisk.so is not affected: YukiPLT there
// catches std::bad_alloc on purpose and keeps the C++ runtime.
#include <cstdlib>
#include <new>
#include <string>

template class std::basic_string<char>;
template std::string std::operator+(const char *, const std::string &);

void *operator new(std::size_t size) {
    if (size == 0) size = 1;
    void *p = std::malloc(size);
    if (p == nullptr) std::abort();
    return p;
}
void *operator new[](std::size_t size) { return ::operator new(size); }
void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
    return std::malloc(size == 0 ? 1 : size);
}
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
    return std::malloc(size == 0 ? 1 : size);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }
