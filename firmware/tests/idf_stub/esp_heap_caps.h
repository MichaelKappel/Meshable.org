#pragma once
#include <cstddef>
#include <cstdint>
#define MALLOC_CAP_INTERNAL (1u << 11)
inline std::size_t heap_caps_get_free_size(std::uint32_t caps) {
    return caps == MALLOC_CAP_INTERNAL ? 81920 : 0;
}
inline std::size_t heap_caps_get_minimum_free_size(std::uint32_t caps) {
    return caps == MALLOC_CAP_INTERNAL ? 61440 : 0;
}
