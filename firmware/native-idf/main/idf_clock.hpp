#pragma once
#include "esp_timer.h"
#include "../../boards/lilygo/tlora-pager-lr1121/bus/spi_gate.hpp"
#include <cstdint>
#include <optional>
namespace meshable::native_time {
// Single-owner, boot-relative local runtime clock. Do not infer RF authorization,
// RTC accuracy, retained time across reboot, or sleep/wake scheduling from this.
class IdfClock final : public pager_bus::SpiClock {
public:
    IdfClock() = default;
    IdfClock(const IdfClock&) = delete;
    IdfClock& operator=(const IdfClock&) = delete;
    std::optional<std::uint64_t> micros() noexcept override {
        if (fault_) return {};
        const std::int64_t now = esp_timer_get_time();
        // Check at native precision, before truncating to milliseconds.
        if (now < 0 || (last_ && now < *last_)) {
            fault_ = true;
            return {};
        }
        last_ = now;
        return static_cast<std::uint64_t>(now);
    }
    std::optional<std::uint64_t> sample() noexcept {
        const auto now = micros();
        return now ? std::optional<std::uint64_t>{*now / 1000} : std::nullopt;
    }
    bool fault() const noexcept { return fault_; }

private:
    std::optional<std::int64_t> last_;
    bool fault_{};
};
}  // namespace meshable::native_time
