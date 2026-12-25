#pragma once
// Keyboard light of the T-LoRa Pager (v0.1.245): white LEDs on GPIO 46, active
// high, dimmed with PWM as LilyGoLib does (1 kHz, 8 bits, level 127; rev
// 7217cf1b, src/input/LilyGoKeyboard.cpp). GPIO 46 is a strapping pin: it is
// only driven once the program runs, and released low.
#include "driver/ledc.h"

namespace meshable::native_input {

class IdfKeyLight {
public:
    static constexpr std::uint32_t level = 127;

    explicit IdfKeyLight(int pin) noexcept : pin_(pin) {}
    // False when the light could not be changed; never worth stopping for.
    bool set(bool on) noexcept {
        if (on == on_) return true;
        if (on && !ready_ && !prepare()) return false;
        if (ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? level : 0) != ESP_OK ||
            ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0) != ESP_OK)
            return false;
        on_ = on;
        return true;
    }
    bool on() const noexcept { return on_; }

private:
    bool prepare() noexcept {
        ledc_timer_config_t timer{};
        timer.speed_mode = LEDC_LOW_SPEED_MODE;
        timer.duty_resolution = LEDC_TIMER_8_BIT;
        timer.timer_num = LEDC_TIMER_0;
        timer.freq_hz = 1000;
        timer.clk_cfg = LEDC_AUTO_CLK;
        ledc_channel_config_t channel{};
        channel.gpio_num = pin_;
        channel.speed_mode = LEDC_LOW_SPEED_MODE;
        channel.channel = LEDC_CHANNEL_0;
        channel.timer_sel = LEDC_TIMER_0;
        channel.duty = 0;
        ready_ = ledc_timer_config(&timer) == ESP_OK && ledc_channel_config(&channel) == ESP_OK;
        return ready_;
    }
    int pin_;
    bool ready_{}, on_{};
};

}  // namespace meshable::native_input
