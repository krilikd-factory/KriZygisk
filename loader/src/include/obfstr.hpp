#pragma once

// Compile-time string obfuscation. A string literal wrapped in OBF() is XOR-folded at
// compile time, so the plaintext never lands in the binary's .rodata where a memory or
// file scan of libzygisk.so would find it (e.g. "libzygisk.so", work-dir paths). It is
// decoded into a short-lived stack buffer only at the point of use, and that buffer is
// wiped when the enclosing full-expression ends.
//
//     clean_linker_trace(OBF("libzygisk.so").c_str(), 1, 0, true);
//
// The decoded buffer lives as a temporary for the duration of the call, then zeroes
// itself. Do not stash the pointer past the full-expression.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace obf {

// Position-dependent keystream: no byte maps to itself the same way twice, so repeated
// characters do not reveal the plaintext shape.
constexpr uint8_t key_at(size_t i) { return static_cast<uint8_t>(0xA5u ^ (i * 0x1Bu + 0x3Du)); }

template <size_t N>
struct Obfuscated {
    char data[N];

    consteval Obfuscated(const char (&s)[N]) : data{} {
        for (size_t i = 0; i < N; ++i) data[i] = static_cast<char>(s[i] ^ key_at(i));
    }
};

template <size_t N>
class Decoded {
public:
    explicit Decoded(const Obfuscated<N> &o) {
        for (size_t i = 0; i < N; ++i) buf_[i] = static_cast<char>(o.data[i] ^ key_at(i));
    }
    ~Decoded() {
        // Defeat dead-store elimination: the buffer is about to leave scope but must be
        // cleared so the plaintext does not linger on the stack.
        memset(buf_, 0, N);
        __asm__ __volatile__("" : : "r"(buf_) : "memory");
    }
    Decoded(const Decoded &) = delete;
    Decoded &operator=(const Decoded &) = delete;

    const char *c_str() const { return buf_; }
    size_t size() const { return N - 1; }

private:
    char buf_[N];
};

}  // namespace obf

// The Obfuscated object is a function-local static holding only the XOR-folded bytes, so
// the literal is never emitted in plaintext; each use decodes into a fresh Decoded temporary.
#define OBF(s)                                        \
    ([]() {                                           \
        static constexpr obf::Obfuscated _o{s};       \
        return obf::Decoded<sizeof(s)>(_o);           \
    }())
