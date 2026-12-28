#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#define MALLOC_CAP_INTERNAL (1u << 11)
#define MALLOC_CAP_SPIRAM (1u << 10)
#define MALLOC_CAP_8BIT (1u << 2)
namespace sdk_heap_stub {
inline bool refuse{};  // no memory
}
inline void* heap_caps_malloc(std::size_t n, std::uint32_t) {
    return sdk_heap_stub::refuse ? nullptr : std::malloc(n);
}
inline void* heap_caps_aligned_alloc(std::size_t align, std::size_t n, std::uint32_t) {
    return sdk_heap_stub::refuse ? nullptr
                                 : std::aligned_alloc(align, (n + align - 1) / align * align);
}
inline void heap_caps_free(void* p) {
    std::free(p);
}
inline std::size_t heap_caps_get_free_size(std::uint32_t caps) {
    return caps == MALLOC_CAP_INTERNAL ? 81920 : 0;
}
inline std::size_t heap_caps_get_minimum_free_size(std::uint32_t caps) {
    return caps == MALLOC_CAP_INTERNAL ? 61440 : 0;
}
