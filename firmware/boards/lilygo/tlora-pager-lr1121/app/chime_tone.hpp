#pragma once
// The alert queue's tones, played by the device's one sound player (v0.1.246).
// The player looks after the speaker itself, also when that fails, so an alert
// here either ended or failed; nothing is left uncertain.
#include "alert_queue.hpp"
#include "meshable/sound/player.hpp"

namespace meshable::pager_app {

class ChimeTone final : public TonePort {
public:
    explicit ChimeTone(sound::Player& player) noexcept : player_(player) {}
    bool start(dualmesh::Network network) noexcept override {
        return dualmesh::valid_network(network) && begin(sound::Chime::message);
    }
    bool start_timer() noexcept override { return begin(sound::Chime::timer); }
    ToneState poll() noexcept override {
        if (player_.busy()) return ToneState::playing;
        return player_.failures() == failures_ ? ToneState::finished : ToneState::failed;
    }
    bool cancel() noexcept override {
        player_.stop();
        return true;
    }

private:
    bool begin(sound::Chime chime) noexcept {
        failures_ = player_.failures();
        return player_.play(chime);
    }
    sound::Player& player_;
    std::uint32_t failures_{};
};

}  // namespace meshable::pager_app
