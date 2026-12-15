// A stand-in for the bits of bionic's linker64 that ProtectedDataGuard uses. WITH_DTOR: an
// Android 17 QPR2-style linker exporting the destructor; without: 17 QPR3 / 18, where only the
// constructor, protect_data and ref_count_ are left. NO_REF: neither destructor nor counter.
#include <stddef.h>

#ifdef NO_REF  // ElfImage reads .symtab too: a static symbol would still be found, so rename it
size_t ref_count __asm__("fake_ref_count") = 0;
#else
size_t ref_count __asm__("__dl__ZN18ProtectedDataGuard10ref_count_E") = 0;
#endif
int last_prot __asm__("fake_last_prot") = -1;
int prot_calls __asm__("fake_prot_calls") = 0;

void protect_data(void *self, int prot) __asm__("__dl__ZN18ProtectedDataGuard12protect_dataEi");
void protect_data(void *self, int prot) {
    (void) self;
    last_prot = prot;
    prot_calls++;
}

void ctor(void *self) __asm__("__dl__ZN18ProtectedDataGuardC2Ev");
void ctor(void *self) {
    if (ref_count++ == 0) protect_data(self, 3);
}

#ifdef WITH_DTOR
void dtor(void *self) __asm__("__dl__ZN18ProtectedDataGuardD2Ev");
void dtor(void *self) {
    if (--ref_count == 0) protect_data(self, 1);
}
#endif
