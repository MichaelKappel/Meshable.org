// Transmit time spent in the last hour, for regional duty-cycle limits
// (v0.1.244, one place for both networks). Kept per minute, so any number of
// packets fits: MeshCore kept its last 64 packets instead and forgot the
// older ones, which allowed more than the hourly limit once acknowledgements
// and adverts added up. A minute counts until the whole of it is an hour old,
// so the sum is never less than what was really sent.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::mesh {

class AirtimeHour {
public:
    void add(std::uint64_t now_ms, std::uint64_t us) noexcept {
        const auto minute = now_ms / 60000;
        auto& s = slots_[minute % slots_.size()];
        if (s.minute != minute) s = Slot{minute, 0};
        s.us += us;
    }
    std::uint64_t used(std::uint64_t now_ms) const noexcept {
        const auto minute = now_ms / 60000;
        std::uint64_t sum = 0;
        for (const auto& s : slots_)
            if (minute - s.minute < slots_.size()) sum += s.us;
        return sum;
    }
    // True when `us` more stays within `permille` of an hour.
    bool allows(std::uint64_t now_ms, std::uint64_t us, std::uint32_t permille) const noexcept {
        return permille >= 1000 || used(now_ms) + us <= std::uint64_t{permille} * 3600000u;
    }

private:
    struct Slot {
        std::uint64_t minute{}, us{};
    };
    std::array<Slot, 61> slots_{};
};

}  // namespace meshable::mesh
