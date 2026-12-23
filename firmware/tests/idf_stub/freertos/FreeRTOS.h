#pragma once
#include <cstdint>
using BaseType_t = int;
using TickType_t = std::uint32_t;
inline constexpr BaseType_t pdTRUE = 1, pdFALSE = 0, pdPASS = 1, pdFAIL = 0;
inline constexpr TickType_t portMAX_DELAY = UINT32_MAX;

inline constexpr TickType_t pdMS_TO_TICKS(unsigned n) {
    return n;
}
