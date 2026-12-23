#pragma once
// API-shape only; bytes are deterministic and are NOT entropy.
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace sdk_random_stub {
inline unsigned calls{};
inline std::uint8_t byte{1};
inline void (*during_read)(){};
}  // namespace sdk_random_stub
inline void esp_fill_random(void* out, std::size_t n) {
    ++sdk_random_stub::calls;
    std::memset(out, sdk_random_stub::byte, n);
    if (sdk_random_stub::during_read) sdk_random_stub::during_read();
}
