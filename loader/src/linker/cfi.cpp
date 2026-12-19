#include "cfi.hpp"

namespace linker {

int CfiMarkUncheckedRange(uintptr_t shadow_start, uintptr_t shadow_end, uintptr_t base,
                          size_t size, std::vector<uintptr_t> *changed_offsets) {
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
            if (changed_offsets) changed_offsets->push_back(p - shadow_start);
        }
    }
    return changed;
}

int CfiUnmarkSlots(uintptr_t shadow_start, uintptr_t shadow_end,
                   const std::vector<uintptr_t> &offsets) {
    int restored = 0;
    for (uintptr_t off : offsets) {
        uintptr_t p = shadow_start + off;
        if (p < shadow_start || p + sizeof(uint16_t) > shadow_end) continue;
        auto *slot = reinterpret_cast<uint16_t *>(p);
        if (*slot == kCfiUncheckedShadow) {
            *slot = kCfiInvalidShadow;
            ++restored;
        }
    }
    return restored;
}

bool CfiPageAllInvalid(uintptr_t page, size_t page_size) {
    const auto *s = reinterpret_cast<const uint16_t *>(page);
    for (size_t i = 0; i < page_size / sizeof(uint16_t); ++i) {
        if (s[i] != kCfiInvalidShadow) return false;
    }
    return true;
}

}  // namespace linker
