// Host shim for the custom linker: tests register fake custom-linker images.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
namespace linker {
class Image {
public:
    Image(uintptr_t start, size_t size) : start_(start), size_(size) {}
    uintptr_t map_start() const { return start_; }
    size_t size() const { return size_; }
private:
    uintptr_t start_;
    size_t size_;
};
std::shared_ptr<Image> FindImageByAddress(const void* addr);
}  // namespace linker
namespace zn_host {
void register_custom_image(uintptr_t start, size_t size);
void clear_custom_images();
// The Dobby stand-in (shim_impl.cpp): bytes it writes over a hooked target, and how many
// hooks it currently has on record.
constexpr size_t kDetourBytes = 16;
constexpr uint8_t kDetourFill = 0xE9;
size_t dobby_hook_count();
}
