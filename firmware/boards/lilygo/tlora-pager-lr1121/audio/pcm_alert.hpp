#pragma once
#include "../app/alert_queue.hpp"
#include <array>
namespace meshable::pager_audio {
// Signed PCM mono samples at 16 kHz. Physical codec must own I2S/amp and convert
// to verified slot format. No blocking write, retained sample pointer or rail control.
enum class Io { ready, busy, failed };
class PcmPort {
public:
    virtual ~PcmPort() = default;
    virtual bool begin() noexcept = 0;  // false: no session acquired
    virtual Io offer(const std::int16_t* samples, std::size_t count,
                     std::size_t& consumed) noexcept = 0;
    virtual Io drain() noexcept = 0;    // ready: playback complete and lease released
    virtual bool abort() noexcept = 0;  // true: confirmed release
};
class PcmAlert final : public pager_app::TonePort {
public:
    static constexpr std::size_t sample_rate = 16000, sample_count = 3200, chunk = 128;
    explicit PcmAlert(PcmPort& port) noexcept : port_(port) {}
    bool volume(unsigned value) noexcept {
        if (value > 100) return false;
        volume_ = value;
        return true;
    }
    void mute(bool value) noexcept {
        muted_ = value;
        if (value && active_ && !silent_) cancel_pending_ = true;
    }
    bool fault() const noexcept { return fault_; }
    bool start(dualmesh::Network n) noexcept override {
        return dualmesh::valid_network(n) && begin(false, n);
    }
    bool start_timer() noexcept override { return begin(true, {}); }
    bool cancel() noexcept override {
        if (fault_) return false;
        if (!active_) return true;
        active_ = false;
        cancel_pending_ = false;
        if (!silent_ && !port_.abort()) {
            fault_ = true;
            return false;
        }
        return true;
    }
    pager_app::ToneState poll() noexcept override {
        using pager_app::ToneState;
        if (fault_) return ToneState::uncertain;
        if (!active_) return ToneState::failed;
        if (cancel_pending_) return cancel() ? ToneState::finished : ToneState::uncertain;
        if (silent_) {
            active_ = false;
            return ToneState::finished;
        }
        if (position_ == sample_count) {
            const auto result = port_.drain();
            if (result == Io::ready) {
                active_ = false;
                return ToneState::finished;
            }
            return result == Io::busy ? stall() : fail();
        }
        const auto remaining = sample_count - position_;
        const auto count = remaining < chunk ? remaining : chunk;
        for (std::size_t i = 0; i < count; ++i) {
            const auto index = position_ + i;
            const unsigned period = timer_ ? 32 : network_ == dualmesh::Network::meshcore ? 20 : 16;
            const int phase =
                static_cast<int>(index % period);  // triangle, not square, bounded amplitude
            const int triangle = phase < static_cast<int>(period / 2)
                                     ? phase * 4 - static_cast<int>(period)
                                     : static_cast<int>(period) * 3 - phase * 4;
            const auto trailing = sample_count - 1 - index;
            const auto edge = index < trailing ? index : trailing;
            const auto envelope = edge < 160 ? edge : 160;
            buffer_[i] = static_cast<std::int16_t>(
                triangle * static_cast<int>(muted_ ? 0 : volume_) * static_cast<int>(envelope) * 8 /
                static_cast<int>(period * 16));
        }
        std::size_t consumed = 0;
        const auto result = port_.offer(buffer_.data(), count, consumed);
        if ((result != Io::ready && result != Io::busy) || consumed > count ||
            (result == Io::busy && consumed))
            return fail();
        if (!consumed) return stall();
        position_ += consumed;
        stalls_ = 0;
        return ToneState::playing;
    }

private:
    bool begin(bool timer, dualmesh::Network n) noexcept {
        if (active_ || fault_) return false;
        silent_ = muted_;
        if (!silent_ && !port_.begin()) return false;
        position_ = 0;
        stalls_ = 0;
        network_ = n;
        timer_ = timer;
        active_ = true;
        return true;
    }
    pager_app::ToneState stall() noexcept {
        return ++stalls_ >= 256 ? fail() : pager_app::ToneState::playing;
    }
    pager_app::ToneState fail() noexcept {
        active_ = false;
        if (!port_.abort()) {
            fault_ = true;
            return pager_app::ToneState::uncertain;
        }
        return pager_app::ToneState::failed;
    }
    PcmPort& port_;
    std::array<std::int16_t, chunk> buffer_{};
    std::size_t position_{}, stalls_{};
    unsigned volume_{60};
    dualmesh::Network network_{};
    bool active_{}, fault_{}, muted_{}, silent_{}, cancel_pending_{}, timer_{};
};
}  // namespace meshable::pager_audio
