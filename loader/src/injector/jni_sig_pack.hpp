#pragma once
// The Zygote JNI table (jni_hooks.hpp, gen_jni_hooks.py) keeps each signature with '*' in place
// of "Ljava/lang/String;": 122 times in the table, about 2 KB per ABI. hook.cpp unpacks them on
// the stack only while the table is hooked or restored; jni_sigs.hpp keeps them in full.
#include <cstring>

inline constexpr char kJniSigString[] = "Ljava/lang/String;";

// Writes the unpacked signature (NUL included) to out; returns the byte after its NUL.
inline char *jni_sig_unpack(const char *packed, char *out) {
    do {
        if (*packed == '*') {
            memcpy(out, kJniSigString, sizeof(kJniSigString) - 1);
            out += sizeof(kJniSigString) - 1;
        } else {
            *out++ = *packed;
        }
    } while (*packed++);
    return out;
}
