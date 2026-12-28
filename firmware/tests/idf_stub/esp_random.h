#pragma once
// API-shape only; bytes are deterministic and are NOT entropy.
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace sdk_random_stub {
inline unsigned calls{};
inline std::uint8_t byte{1};
inline bool counting{};  // every byte differs from the one before
inline void (*during_read)(){};
}  // namespace sdk_random_stub
inline void esp_fill_random(void* out, std::size_t n) {
    ++sdk_random_stub::calls;
    std::memset(out, sdk_random_stub::byte, n);
    if (sdk_random_stub::counting)
        for (std::size_t i = 0; i < n; ++i)
            static_cast<std::uint8_t*>(out)[i] = ++sdk_random_stub::byte;
    if (sdk_random_stub::during_read) sdk_random_stub::during_read();
}
inline std::uint32_t esp_random() {
    std::uint32_t v = 0;
    esp_fill_random(&v, sizeof v);
    return v;
}
