#pragma once
// Sound output of both devices (v0.1.246): 16 kHz mono on the ESP32-S3's I2S
// controller, the same sample on both channels.
//
//   T-Deck Plus    an I2S amplifier alone. It mutes itself without a clock.
//   T-LoRa Pager   an ES8311 sound chip on the shared I2C bus and an amplifier
//                  switched by the board's port expander.
//
// Pins from LilyGO's own sources (T-Deck/examples/SimpleTone; LilyGoLib
// 7217cf1b, variants/lilygo_tlora_pager). Everything is switched on for a
// chime and off after it. No call waits.
#include "meshable/sound/es8311.hpp"
#include "meshable/sound/player.hpp"
#include "driver/i2s_std.h"

namespace meshable::native_sound {

class IdfI2sOut {
public:
    struct Pins {
        int mclk, bclk, ws, out;
    };
    // 128 ms in eight pieces: longer than the main loop is ever away.
    static constexpr std::uint32_t pieces = 8, piece = 256;

    explicit IdfI2sOut(Pins pins) noexcept : pins_(pins) {}
    IdfI2sOut(const IdfI2sOut&) = delete;
    IdfI2sOut& operator=(const IdfI2sOut&) = delete;

    bool start() noexcept {
        if (running_) return true;
        if (!stop()) return false;  // left over from a start that failed
        i2s_chan_config_t channel{};
        channel.id = I2S_NUM_0;
        channel.role = I2S_ROLE_MASTER;
        channel.dma_desc_num = pieces;
        channel.dma_frame_num = piece;
        channel.auto_clear_after_cb = true;  // silence, not a loop, when we are late
        if (i2s_new_channel(&channel, &channel_, nullptr) != ESP_OK) {
            channel_ = nullptr;
            return false;
        }
        i2s_std_config_t config{};
        config.clk_cfg.sample_rate_hz = sound::sample_rate;
        config.clk_cfg.clk_src = I2S_CLK_SRC_DEFAULT;
        config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
        config.slot_cfg.data_bit_width = I2S_DATA_BIT_WIDTH_16BIT;
        config.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO;
        config.slot_cfg.slot_mode = I2S_SLOT_MODE_MONO;
        config.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
        config.slot_cfg.ws_width = 16;
        config.slot_cfg.bit_shift = true;  // standard (Philips) format
        config.slot_cfg.left_align = true;
        config.gpio_cfg.mclk = static_cast<gpio_num_t>(pins_.mclk);
        config.gpio_cfg.bclk = static_cast<gpio_num_t>(pins_.bclk);
        config.gpio_cfg.ws = static_cast<gpio_num_t>(pins_.ws);
        config.gpio_cfg.dout = static_cast<gpio_num_t>(pins_.out);
        config.gpio_cfg.din = I2S_GPIO_UNUSED;
        if (i2s_channel_init_std_mode(channel_, &config) == ESP_OK &&
            i2s_channel_enable(channel_) == ESP_OK) {
            running_ = true;
            return true;
        }
        (void)stop();
        return false;
    }
    std::optional<std::size_t> write(const std::int16_t* pcm, std::size_t n) noexcept {
        if (!running_) return {};
        std::size_t bytes = 0;
        // No wait: a full buffer reports a timeout and what fitted before it.
        const auto e = i2s_channel_write(channel_, pcm, n * sizeof *pcm, &bytes, 0);
        if (e != ESP_OK && e != ESP_ERR_TIMEOUT) return {};
        return bytes / sizeof *pcm;
    }
    bool stop() noexcept {
        if (running_ && i2s_channel_disable(channel_) != ESP_OK) return false;
        running_ = false;
        if (channel_ && i2s_del_channel(channel_) != ESP_OK) return false;
        channel_ = nullptr;
        return true;
    }

private:
    Pins pins_;
    i2s_chan_handle_t channel_{};
    bool running_{};
};

class IdfDeckSpeaker final : public sound::Speaker {
public:
    Step open() noexcept override { return i2s_.start() ? Step::done : Step::failed; }
    std::optional<std::size_t> write(const std::int16_t* pcm, std::size_t n) noexcept override {
        return i2s_.write(pcm, n);
    }
    Step close() noexcept override { return i2s_.stop() ? Step::done : Step::failed; }
    std::size_t buffered() const noexcept override { return IdfI2sOut::pieces * IdfI2sOut::piece; }

private:
    IdfI2sOut i2s_{{I2S_GPIO_UNUSED, 7, 5, 6}};
};

// What the Pager's board owner gives the speaker: its I2C bus and the switch.
class SoundBoard : public sound::es8311::Bus {
public:
    virtual bool sound_ready() noexcept = 0;
    virtual bool amplifier(bool on) noexcept = 0;

protected:
    ~SoundBoard() = default;
};

class IdfPagerSpeaker final : public sound::Speaker {
public:
    IdfPagerSpeaker(SoundBoard& board, IdfI2sOut::Pins pins) noexcept : board_(board), i2s_(pins) {}

    // Clocks first, as the chip needs them; then the chip; the amplifier last.
    Step open() noexcept override {
        using Result = sound::es8311::Sequence::Result;
        switch (stage_) {
            case Stage::off:
                if (!board_.sound_ready() || !i2s_.start()) return Step::failed;
                codec_.start(sound::es8311::on);
                stage_ = Stage::waking;
                return Step::busy;
            case Stage::waking:
                switch (codec_.step(board_)) {
                    case Result::more:
                        return Step::busy;
                    case Result::failed:
                        return Step::failed;
                    case Result::done:
                        break;
                }
                if (!board_.amplifier(true)) return Step::failed;
                stage_ = Stage::on;
                return Step::done;
            case Stage::on:
                return Step::done;
            default:
                return Step::failed;
        }
    }
    std::optional<std::size_t> write(const std::int16_t* pcm, std::size_t n) noexcept override {
        return i2s_.write(pcm, n);
    }
    // The amplifier first, so that nothing of the rest is heard, and once more
    // at the end if that failed. A part that fails never keeps another one on.
    Step close() noexcept override {
        using Result = sound::es8311::Sequence::Result;
        if (stage_ == Stage::off) return Step::done;
        if (stage_ != Stage::resting) {
            quiet_ = board_.amplifier(false);
            codec_.start(sound::es8311::off);
            stage_ = Stage::resting;
            return Step::busy;
        }
        const auto r = codec_.step(board_);
        if (r == Result::more) return Step::busy;
        if (!quiet_) quiet_ = board_.amplifier(false);
        const bool stopped = i2s_.stop();
        stage_ = Stage::off;
        return stopped && quiet_ && r == Result::done ? Step::done : Step::failed;
    }
    std::size_t buffered() const noexcept override { return IdfI2sOut::pieces * IdfI2sOut::piece; }

private:
    enum class Stage : std::uint8_t { off, waking, on, resting };
    SoundBoard& board_;
    IdfI2sOut i2s_;
    sound::es8311::Sequence codec_{};
    Stage stage_{Stage::off};
    bool quiet_{true};
};

}  // namespace meshable::native_sound
