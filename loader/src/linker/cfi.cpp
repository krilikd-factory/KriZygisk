#include "cfi.hpp"

namespace linker {

int CfiMarkUncheckedRange(uintptr_t shadow_start, uintptr_t shadow_end, uintptr_t base,
                          size_t size, uint64_t *changed_mask) {
    if (size == 0) return 0;

    uintptr_t end = base + size - 1;
    uintptr_t dst = shadow_start + CfiShadowByteOffset(base);
    uintptr_t dst_end = shadow_start + CfiShadowByteOffset(end) + sizeof(uint16_t);
    if (dst < shadow_start || dst_end > shadow_end || dst_end <= dst) return 0;

    int changed = 0;
    for (uintptr_t p = dst; p < dst_end; p += sizeof(uint16_t)) {
        auto *slot = reinterpret_cast<uint16_t *>(p);
        if (*slot == kCfiInvalidShadow) {
            *slot = kCfiUncheckedShadow;
            ++changed;
            const uintptr_t i = (p - dst) / sizeof(uint16_t);
            if (changed_mask && i < 64) *changed_mask |= uint64_t{1} << i;
        }
    }
    return changed;
}

int CfiUnmarkRange(uintptr_t shadow_start, uintptr_t shadow_end, uintptr_t base, uint64_t changed) {
    int restored = 0;
    for (uintptr_t i = 0; changed; ++i, changed >>= 1) {
        uintptr_t p = shadow_start + CfiShadowByteOffset(base) + i * sizeof(uint16_t);
        if (!(changed & 1) || p + sizeof(uint16_t) > shadow_end) continue;
        auto *slot = reinterpret_cast<uint16_t *>(p);
        if (*slot == kCfiUncheckedShadow) {
            *slot = kCfiInvalidShadow;
            ++restored;
        }
    }
    return restored;
}

int CfiClearUnchecked(uintptr_t shadow_start, uintptr_t from, uintptr_t to,
                      bool (*shared)(uintptr_t lo, uintptr_t hi, void *ctx), void *ctx) {
    int cleared = 0;
    for (uintptr_t p = from; p + sizeof(uint16_t) <= to; p += sizeof(uint16_t)) {
        auto *slot = reinterpret_cast<uint16_t *>(p);
        if (*slot != kCfiUncheckedShadow) continue;
        const uintptr_t lo = ((p - shadow_start) >> 1) << kCfiShadowGranularity;
        if (!shared(lo, lo + (uintptr_t{1} << kCfiShadowGranularity), ctx)) {
            *slot = kCfiInvalidShadow;
            ++cleared;
        }
    }
    return cleared;
}

}  // namespace linker
