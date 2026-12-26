#pragma once
// Time on the air in a sliding window. AirtimeHour is what was sent in the
// last hour, for regional duty-cycle limits (v0.1.244, one place for both
// networks): kept per minute, so any number of packets fits. MeshCore kept
// its last 64 packets instead and forgot the older ones, which allowed more
// than the hourly limit once acknowledgements and adverts added up.
// ChannelUse is what was heard and sent in the last minute (v0.1.248): how
// busy the channel is. A slot counts until the whole of it has left the
// window, so a sum is never less than the truth.
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::mesh {

template <std::size_t Slots, std::uint64_t SlotMs>
class AirtimeWindow {
public:
    void add(std::uint64_t now_ms, std::uint64_t us) noexcept {
        const auto n = now_ms / SlotMs;
        auto& s = slots_[n % Slots];
        if (s.n != n) s = Slot{n, 0};
        s.us += us;
    }
    std::uint64_t used(std::uint64_t now_ms) const noexcept {
        const auto n = now_ms / SlotMs;
        std::uint64_t sum = 0;
        for (const auto& s : slots_)
            if (n - s.n < Slots) sum += s.us;
        return sum;
    }

private:
    struct Slot {
        std::uint64_t n{}, us{};
    };
    std::array<Slot, Slots> slots_{};
};

class AirtimeHour : public AirtimeWindow<61, 60000> {
public:
    // True when `us` more stays within `permille` of an hour.
    bool allows(std::uint64_t now_ms, std::uint64_t us, std::uint32_t permille) const noexcept {
        return permille >= 1000 || used(now_ms) + us <= std::uint64_t{permille} * 3600000u;
    }
};
using ChannelUse = AirtimeWindow<7, 10000>;

}  // namespace meshable::mesh
