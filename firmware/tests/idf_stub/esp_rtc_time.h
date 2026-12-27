#pragma once
// The counter that runs on over a restart; tests set it.
#include <cstdint>
namespace rtc_stub {
inline std::uint64_t us{};
}
inline std::uint64_t esp_rtc_get_time_us() {
    return rtc_stub::us;
}
