#pragma once
// The Pager's sound chip, an Everest ES8311 (v0.1.246): the register steps
// that switch its playback path on and off. Values and order follow
// Espressif's driver as LilyGoLib ships it (esp_codec_dev, es8311.c,
// Apache-2.0; LilyGoLib 7217cf1b) for 16 kHz, 16 bit, standard I2S, the
// ESP32-S3 giving the clocks (master clock 256 times the sample rate).
#include <cstddef>
#include <cstdint>

namespace meshable::sound::es8311 {

inline constexpr std::uint8_t address = 0x18;

// The chip's control bus. A failed transfer ends the attempt.
class Bus {
public:
    virtual bool codec_read(std::uint8_t reg, std::uint8_t& value) noexcept = 0;
    virtual bool codec_write(std::uint8_t reg, std::uint8_t value) noexcept = 0;

protected:
    ~Bus() = default;
};

// reg = (reg & keep) | value; a `keep` of 0 is a plain write.
struct Op {
    std::uint8_t reg, keep, value;
};
inline constexpr Op on[] = {
    {0x44, 0x00, 0x08},  // quieter control bus; twice, as the first write
    {0x44, 0x00, 0x08},  // after power-up can get lost
    {0x01, 0x00, 0x30},
    {0x02, 0x00, 0x00},
    {0x03, 0x00, 0x10},
    {0x16, 0x00, 0x24},
    {0x04, 0x00, 0x10},
    {0x05, 0x00, 0x00},
    {0x0B, 0x00, 0x00},
    {0x0C, 0x00, 0x00},
    {0x10, 0x00, 0x1F},
    {0x11, 0x00, 0x7F},
    {0x00, 0x00, 0x80},
    {0x00, 0xBF, 0x00},
    {0x01, 0x00, 0x3F},
    {0x06, 0xDF, 0x00},
    {0x13, 0x00, 0x10},
    {0x1B, 0x00, 0x0A},
    {0x1C, 0x00, 0x6A},
    {0x44, 0x00, 0x58},
    // 16 bit, standard I2S; clocks for 4.096 MHz and 16 kHz.
    {0x09, 0xF0, 0x0C},
    {0x0A, 0xF0, 0x0C},
    {0x02, 0x07, 0x00},
    {0x05, 0x00, 0x00},
    {0x03, 0x80, 0x10},
    {0x04, 0x80, 0x20},
    {0x07, 0xC0, 0x00},
    {0x08, 0x00, 0xFF},
    {0x06, 0xE0, 0x03},
    // Start: sound in from the I2S bus, the microphone's way out stays off.
    {0x00, 0x00, 0x80},
    {0x01, 0x00, 0x3F},
    {0x09, 0xBF, 0x00},
    {0x0A, 0xBF, 0x40},
    {0x17, 0x00, 0xBF},
    {0x0E, 0x00, 0x02},
    {0x12, 0x00, 0x00},
    {0x14, 0x00, 0x1A},
    {0x0D, 0x00, 0x01},
    {0x15, 0x00, 0x40},
    {0x37, 0x00, 0x08},
    {0x45, 0x00, 0x00},
    // 0 dB, not muted: the player sets the volume in the samples.
    {0x32, 0x00, 0xBF},
    {0x31, 0x9F, 0x00},
};
inline constexpr Op off[] = {
    {0x32, 0x00, 0x00}, {0x17, 0x00, 0x00}, {0x0E, 0x00, 0xFF}, {0x12, 0x00, 0x02},
    {0x14, 0x00, 0x00}, {0x0D, 0x00, 0xFA}, {0x15, 0x00, 0x00}, {0x02, 0x00, 0x10},
    {0x00, 0x00, 0x00}, {0x00, 0x00, 0x1F}, {0x01, 0x00, 0x30}, {0x01, 0x00, 0x00},
    {0x45, 0x00, 0x00}, {0x0D, 0x00, 0xFC}, {0x02, 0x00, 0x00},
};

inline bool apply(Bus& bus, const Op& op) noexcept {
    std::uint8_t old = 0;
    if (op.keep && !bus.codec_read(op.reg, old)) return false;
    return bus.codec_write(op.reg, static_cast<std::uint8_t>((old & op.keep) | op.value));
}

// Works through one of the lists above, a few registers per call, so that the
// 100 kHz bus never holds up the main loop for long (8 take about 3 ms).
class Sequence {
public:
    static constexpr std::size_t per_step = 8;
    enum class Result : std::uint8_t { done, more, failed };
    template <std::size_t N>
    void start(const Op (&list)[N]) noexcept {
        next_ = list;
        left_ = N;
    }
    Result step(Bus& bus) noexcept {
        for (std::size_t i = 0; i < per_step && left_; ++i, ++next_, --left_)
            if (!apply(bus, *next_)) {
                left_ = 0;
                return Result::failed;
            }
        return left_ ? Result::more : Result::done;
    }

private:
    const Op* next_{};
    std::size_t left_{};
};

}  // namespace meshable::sound::es8311
