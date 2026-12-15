#pragma once
// Which Zygote JNI table entries are registered on this device.
//
// ART's RegisterNatives binds by (name, signature): when two table entries share both, the one
// registered last silently wins. Entries with the same signature are therefore different
// argument MEANINGS on different ROMs, and exactly one of each such group may be enabled.
//
// The only such group today: AOSP 16 QPR2 / 17 nativeForkAndSpecialize ("c": ..., isTopApp,
// useFifoUi, ...) and OneUI 8.5 ("samsung_b": ..., <boolean>, isTopApp, ...). Before this
// choice existed samsung_b won everywhere, so on AOSP-based 16 QPR2 / 17 ROMs (Pixel,
// OxygenOS/ColorOS, ...) modules saw useFifoUi through AppSpecializeArgs::is_top_app.
// OneUI keeps samsung_b, as before.
//
// Checked by loader/test/jni_sigs_host against Zygote.java of AOSP 16, 16 QPR1, 16 QPR2,
// 17, 17 QPR2, main and GrapheneOS 17.
//
// Everything here is evaluated at compile time: the product keeps two bool arrays, not the
// signature table (whose strings would add relocations and dirty pages to every process).
#include <array>
#include <cstddef>
#include <string_view>

constexpr bool zygote_variant_enabled(std::string_view variant, bool oneui) {
#ifdef JNI_VARIANTS_ALL_ENABLED   // host test only: the previous behaviour (everything registered)
    (void) variant; (void) oneui;
    return true;
#else
    if (variant == "samsung_b") return oneui;
    if (variant == "c") return !oneui;
    return true;
#endif
}

// enabled[i] for every entry of a signature table (jni_sigs.hpp), for one kind of device.
template <size_t N, class Sig>
constexpr std::array<bool, N> zygote_variants_enabled(const Sig (&sigs)[N], bool oneui) {
    std::array<bool, N> out{};
    for (size_t i = 0; i < N; i++) out[i] = zygote_variant_enabled(sigs[i].variant, oneui);
    return out;
}
