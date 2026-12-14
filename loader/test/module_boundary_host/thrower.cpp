// A module's callbacks, built with exceptions (as a module may be).
#include <stdexcept>

extern "C" void cb_ok(void *a, void *) { *static_cast<int *>(a) += 1; }
extern "C" void cb_throw_int(void *a, void *) {
    *static_cast<int *>(a) += 1;
    throw 42;
}
extern "C" void cb_throw_error(void *, void *) { throw std::runtime_error("module failure"); }
// One argument, called through the two-argument boundary (HyperOS onAppSpecialized).
extern "C" void cb_one_arg(const void *a) {
    if (a == nullptr) throw 1;
}
