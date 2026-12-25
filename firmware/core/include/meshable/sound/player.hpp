#pragma once
// Plays chimes through a board's speaker (v0.1.246), a little on each pass of
// the main loop. Nothing here waits: the screen, keys and radios go on.
//
// A speaker is switched on for a chime and off again after it. One that fails
// costs a chime, never the device. After three failures in a row, or when it
// cannot be switched off, it is left alone for five minutes or until the user
// changes the volume.
#include "chime.hpp"
#include <optional>

namespace meshable::sound {

// Implemented by the board. Every call returns at once.
class Speaker {
public:
    enum class Step : std::uint8_t { done, busy, failed };
    // Repeated until done.
    virtual Step open() noexcept = 0;
    // How many of these samples were taken (0: full, ask again), or nothing
    // when the output failed.
    virtual std::optional<std::size_t> write(const std::int16_t* pcm, std::size_t n) noexcept = 0;
    // Repeated until done. Also called after a failure, at any stage, and must
    // then still switch off everything it can.
    virtual Step close() noexcept = 0;
    // Samples on their way between write() and the ear.
    virtual std::size_t buffered() const noexcept = 0;

protected:
    ~Speaker() = default;
};

class Player final {
public:
    enum class State : std::uint8_t { idle, opening, playing, silence, closing, broken };
    // Enough in one step to fill a buffer that ran empty while the loop was away.
    static constexpr std::size_t chunk = 128, chunks_per_step = 16;
    static constexpr std::uint64_t patience_ms = 1000, channel_gap_ms = 30000, rest_ms = 300000;
    static constexpr unsigned tries = 3;

    Player() = default;
    explicit Player(Speaker& speaker) noexcept : speaker_(&speaker) {}
    // Before the first play(); a device without a speaker stays silent.
    void attach(Speaker* speaker) noexcept { speaker_ = speaker; }
    bool present() const noexcept { return speaker_; }

    // 0 is off, and ends the chime being played. A change also gives a speaker
    // that was given up another chance.
    void volume(unsigned percent) noexcept {
        if (percent == volume_) return;
        volume_ = percent;
        if (!percent) stop();
        if (state_ == State::broken) {
            state_ = State::idle;
            in_a_row_ = 0;
        }
    }
    unsigned volume() const noexcept { return volume_; }

    // False when nothing can be heard: no speaker, volume 0, or given up. The
    // same chime asked for twice before it starts is played once.
    bool play(Chime c) noexcept {
        if (!speaker_ || !volume_ || state_ == State::broken) return false;
        pending_ |= bit(c);
        return true;
    }
    // Ends everything soon: the speaker is switched off first, so that the
    // cut is not heard as a click.
    void stop() noexcept {
        pending_ = 0;
        if (state_ == State::opening || state_ == State::playing || state_ == State::silence)
            state_ = State::closing;
    }

    // For a device that is about to stop: ends everything now.
    void shut(std::uint64_t now) noexcept {
        stop();
        for (unsigned i = 0; i < 8 && busy(); ++i)
            step(now);
    }

    State state() const noexcept { return state_; }
    bool busy() const noexcept {
        return pending_ || (state_ != State::idle && state_ != State::broken);
    }
    bool broken() const noexcept { return state_ == State::broken; }
    // The last attempt to play something failed.
    bool failing() const noexcept { return broken() || in_a_row_; }
    std::uint32_t played() const noexcept { return played_; }
    std::uint32_t failures() const noexcept { return failures_; }

    void step(std::uint64_t now) noexcept {
        if (!speaker_) return;
        if (state_ != seen_) {
            seen_ = state_;
            since_ = now;
        }
        switch (state_) {
            case State::idle:
                if (!next(now)) break;
                state_ = seen_ = State::opening;
                since_ = now;
                [[fallthrough]];
            case State::opening:
                switch (speaker_->open()) {
                    case Speaker::Step::done:
                        have_ = at_ = 0;
                        state_ = State::playing;
                        break;
                    case Speaker::Step::busy:
                        if (late(now)) fail();
                        break;
                    default:
                        fail();
                }
                break;
            case State::playing:
            case State::silence:
                feed(now);
                break;
            case State::closing:
                switch (speaker_->close()) {
                    case Speaker::Step::done:
                        state_ = in_a_row_ >= tries ? State::broken : State::idle;
                        break;
                    case Speaker::Step::busy:
                        if (late(now)) give_up();
                        break;
                    default:
                        give_up();
                }
                break;
            case State::broken:
                if (now - since_ < rest_ms) break;
                state_ = State::idle;
                in_a_row_ = tries - 1;  // one more chance
                break;
        }
    }

private:
    static constexpr std::uint8_t bit(Chime c) noexcept {
        return static_cast<std::uint8_t>(1u << static_cast<unsigned>(c));
    }
    bool late(std::uint64_t now) const noexcept { return now - since_ >= patience_ms; }

    // The most important chime asked for, ready to be played. A busy channel
    // is announced twice a minute at most.
    bool next(std::uint64_t now) noexcept {
        for (std::size_t i = 0; i < chime_count; ++i) {
            const auto c = static_cast<Chime>(i);
            if (!(pending_ & bit(c))) continue;
            pending_ = static_cast<std::uint8_t>(pending_ & ~bit(c));
            if (c == Chime::channel) {
                if (channel_heard_ && now - channel_at_ < channel_gap_ms) continue;
                channel_heard_ = true;
                channel_at_ = now;
            }
            bell_.start(c, volume_);
            return true;
        }
        return false;
    }
    // Fills the speaker's buffer. After a chime comes as much silence as the
    // buffer holds: once that is taken, the last note has been heard.
    void feed(std::uint64_t now) noexcept {
        for (std::size_t i = 0; i < chunks_per_step; ++i) {
            if (at_ == have_ && !refill(now)) return;
            const auto taken = speaker_->write(chunk_.data() + at_, have_ - at_);
            if (!taken || *taken > have_ - at_) {
                fail();
                return;
            }
            if (*taken) since_ = now;
            at_ += *taken;
            if (at_ < have_) {
                if (late(now)) fail();
                return;
            }
        }
    }
    bool refill(std::uint64_t now) noexcept {
        if (state_ == State::playing && bell_.done()) {
            state_ = seen_ = State::silence;
            quiet_ = speaker_->buffered();
            if (played_ != UINT32_MAX) ++played_;
            in_a_row_ = 0;
        }
        at_ = 0;
        if (state_ == State::silence && !quiet_) {
            have_ = 0;
            if (!next(now)) {
                state_ = State::closing;
                return false;
            }
            state_ = seen_ = State::playing;
        }
        if (state_ == State::playing) {
            have_ = bell_.fill(chunk_.data(), chunk);
            return have_ != 0;
        }
        have_ = quiet_ < chunk ? quiet_ : chunk;
        quiet_ -= have_;
        chunk_.fill(0);
        return true;
    }
    void count_failure() noexcept {
        if (failures_ != UINT32_MAX) ++failures_;
        pending_ = 0;  // old news by the time the speaker is back
    }
    void fail() noexcept {
        count_failure();
        ++in_a_row_;
        state_ = State::closing;
    }
    void give_up() noexcept {
        count_failure();
        state_ = State::broken;
    }

    Speaker* speaker_{};
    Bell bell_{};
    std::array<std::int16_t, chunk> chunk_{};
    std::size_t have_{}, at_{}, quiet_{};
    std::uint64_t since_{}, channel_at_{};
    std::uint32_t played_{}, failures_{};
    unsigned volume_{60}, in_a_row_{};
    State state_{State::idle}, seen_{State::idle};
    std::uint8_t pending_{};
    bool channel_heard_{};
};

}  // namespace meshable::sound
