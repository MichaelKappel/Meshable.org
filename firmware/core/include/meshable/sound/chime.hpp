#pragma once
// Meshable's sounds (v0.1.246): short bell-like tones, computed as 16 kHz mono
// samples with integers only. No files, no hardware and no clock in here.
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::sound {

inline constexpr std::uint32_t sample_rate = 16000;

// The most important first: what waits for an answer, then what is new.
enum class Chime : std::uint8_t { alarm, pairing, message, timer, paired, channel, astray };
inline constexpr std::size_t chime_count = 7;

struct Note {
    std::uint16_t hz{}, ms{};  // 0 Hz is a rest
};
struct Score {
    std::array<Note, 7> notes{};
    std::uint8_t halvings{};  // softer by 6 dB each
};
// Between 850 and 1800 Hz, where a speaker this small is loud and clear.
constexpr Score score(Chime c) noexcept {
    switch (c) {
        case Chime::alarm:  // up and down like a siren: somebody needs help (v0.1.265)
            return {{{{1319, 130},
                      {1760, 130},
                      {1319, 130},
                      {1760, 130},
                      {1319, 130},
                      {1760, 130},
                      {1319, 200}}},
                    0};
        case Chime::pairing:  // three calls: someone has to compare a code
            return {{{{1319, 90}, {0, 50}, {1319, 90}, {0, 50}, {1319, 200}}}, 0};
        case Chime::message:  // two notes up: a message for you
            return {{{{1175, 100}, {1568, 260}}}, 0};
        case Chime::timer:  // four beeps: the countdown has ended
            return {
                {{{1760, 110}, {0, 70}, {1760, 110}, {0, 250}, {1760, 110}, {0, 70}, {1760, 160}}},
                0};
        case Chime::paired:  // a small chord upwards: done
            return {{{{1047, 80}, {1319, 80}, {1568, 240}}}, 0};
        case Chime::channel:  // one low, soft note: a channel is talking
            return {{{{880, 180}}}, 1};
        case Chime::astray:  // three notes down: you have left your way (v0.1.260)
            return {{{{1568, 140}, {1245, 140}, {932, 320}}}, 0};
    }
    return {};
}
constexpr std::size_t note_samples(const Note& n) noexcept {
    return std::size_t{n.ms} * (sample_rate / 1000);
}
constexpr std::size_t length(Chime c) noexcept {
    std::size_t total = 0;
    const auto s = score(c);
    for (const auto& n : s.notes)
        total += note_samples(n);
    return total;
}

// Loudness as a peak value. Each 20 % is about 5 dB, a step one can hear;
// the loudest stays a little below full scale.
constexpr std::int32_t gain(unsigned percent) noexcept {
    constexpr std::int32_t steps[] = {0, 2800, 5000, 8900, 15800, 28000};
    return steps[percent >= 100 ? 5 : (percent + 19) / 20];
}

// Plays one chime at a time into the caller's buffer.
class Bell {
public:
    void start(Chime c, unsigned percent) noexcept {
        score_ = score(c);
        gain_ = gain(percent) >> score_.halvings;
        note_ = 0;
        at_ = 0;
        strike();
    }
    void stop() noexcept { note_ = score_.notes.size(); }
    bool done() const noexcept { return note_ >= score_.notes.size(); }
    // Writes up to `n` samples; fewer only when the chime ends.
    std::size_t fill(std::int16_t* out, std::size_t n) noexcept {
        std::size_t i = 0;
        for (; i < n && !done(); ++i) {
            out[i] = sample();
            if (++at_ >= note_samples(score_.notes[note_])) next();
        }
        return i;
    }

private:
    // A note is struck in 3 ms, dies away like a bell (half after 90 ms) and
    // is damped over its last 8 ms, so no note begins or ends with a click.
    static constexpr std::size_t attack = 48, damp = 128;
    static constexpr int decay = 11;
    static constexpr std::int32_t full = std::int32_t{1} << 24;

    void strike() noexcept {
        while (!done() && !score_.notes[note_].ms)
            ++note_;
        phase_ = 0;
        level_ = full;
        turn_ = done() ? 0
                       : static_cast<std::uint32_t>((std::uint64_t{score_.notes[note_].hz} << 32) /
                                                    sample_rate);
    }
    void next() noexcept {
        ++note_;
        at_ = 0;
        strike();
    }
    // A sine drawn as two parabolas: close enough to be pure to the ear.
    static std::int32_t wave(std::uint32_t phase) noexcept {
        const auto x = static_cast<std::int32_t>(phase >> 16) - 32768;
        return x * (32768 - (x < 0 ? -x : x)) / 8192;
    }
    std::int16_t sample() noexcept {
        if (!turn_) return 0;
        const auto left = note_samples(score_.notes[note_]) - 1 - at_;
        std::int32_t shape = level_ >> 9;  // 0..32768
        if (at_ < attack) shape = shape * static_cast<std::int32_t>(at_) / std::int32_t{attack};
        if (left < damp) shape = shape * static_cast<std::int32_t>(left) / std::int32_t{damp};
        const auto value = -(wave(phase_) / 2) * (shape / 2) / 8192 * gain_ / 32768;
        phase_ += turn_;
        level_ -= level_ >> decay;
        return static_cast<std::int16_t>(value);
    }
    Score score_{};
    std::int32_t gain_{}, level_{};
    std::uint32_t phase_{}, turn_{};
    std::size_t note_{score_.notes.size()}, at_{};
};

}  // namespace meshable::sound
