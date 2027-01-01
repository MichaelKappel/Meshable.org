#pragma once
// The Pager's vibration motor (v0.1.246), driven by a TI DRV2605L on the shared
// I2C bus and powered through the board's port expander. Short patterns beside
// the chimes; with the sound off they are what is left. As with the speaker,
// nothing here waits, and a motor that fails costs a pattern, not the device.
//
// Registers as in LilyGO's SensorLib (93d109d, HapticDriver_DRV2605.cpp): an
// ordinary motor, open loop. Real-time mode, so that how strong and how long
// is decided here and not by the chip's effect library.
#include "chime.hpp"

namespace meshable::sound {

class Motor {
public:
    static constexpr std::uint8_t address = 0x5A;
    virtual bool motor_power(bool on) noexcept = 0;
    virtual bool motor_read(std::uint8_t reg, std::uint8_t& value) noexcept = 0;
    virtual bool motor_write(std::uint8_t reg, std::uint8_t value) noexcept = 0;

protected:
    ~Motor() = default;
};

class Vibration final {
public:
    // On and off in turn, in milliseconds; a busy channel does not shake.
    using Pattern = std::array<std::uint16_t, 5>;
    static constexpr Pattern pattern(Chime c) noexcept {
        switch (c) {
            case Chime::alarm:
                return {600, 100, 600, 100, 600};
            case Chime::pairing:
                return {120, 80, 120, 80, 240};
            case Chime::message:
                return {180, 100, 180};
            case Chime::timer:
                return {300, 150, 300, 150, 300};
            case Chime::paired:
                return {90};
            case Chime::astray:
                return {400, 120, 120, 120, 120};
            case Chime::channel:
                break;
        }
        return {};
    }
    static constexpr std::uint8_t strong = 0x7F;  // full forward drive
    static constexpr std::uint64_t wake_ms = 5, rest_ms = 300000;
    static constexpr unsigned tries = 3;

    // Before the first play(); a device without a motor never vibrates.
    void attach(Motor* motor) noexcept { motor_ = motor; }
    bool present() const noexcept { return motor_; }
    void enable(bool on) noexcept {
        if (on == enabled_) return;
        enabled_ = on;
        failed_ = 0;
        if (!on) stop();
    }
    bool busy() const noexcept { return waiting_ || state_ != State::idle; }
    bool resting() const noexcept { return failed_ >= tries; }
    std::uint32_t failures() const noexcept { return failures_; }

    // One pattern at a time; what is more important replaces what waits.
    void play(Chime c) noexcept {
        if (!motor_ || !enabled_ || !pattern(c)[0]) return;
        if (!waiting_ || c < next_) next_ = c;
        waiting_ = true;
    }
    // Ends it now. The power goes off whatever else fails.
    void stop() noexcept {
        waiting_ = false;
        if (state_ != State::idle) finish();
    }
    void step(std::uint64_t now) noexcept {
        switch (state_) {
            case State::idle:
                if (!waiting_ || !motor_) return;
                if (resting() && now - failed_at_ < rest_ms) {
                    waiting_ = false;
                    return;
                }
                waiting_ = false;
                pattern_ = pattern(next_);
                at_ = 0;
                state_ = State::waking;
                until_ = now + wake_ms;
                if (!motor_->motor_power(true)) fail(now);
                return;
            case State::waking:
                if (now < until_) return;
                if (!prepare() || !drive(true)) return fail(now);
                state_ = State::running;
                until_ = now + pattern_[0];
                return;
            case State::running:
                if (now < until_) return;
                if (++at_ >= pattern_.size() || !pattern_[at_]) {
                    if (!finish()) return fail(now);
                    failed_ = 0;
                    return;
                }
                if (!drive(at_ % 2 == 0)) return fail(now);
                until_ = now + pattern_[at_];
                return;
        }
    }

private:
    enum class State : std::uint8_t { idle, waking, running };

    bool prepare() noexcept {
        std::uint8_t feedback = 0, control = 0;
        return motor_->motor_write(0x01, 0x00) &&  // out of standby
               motor_->motor_write(0x02, 0x00) &&  // no drive yet
               motor_->motor_read(0x1A, feedback) &&
               motor_->motor_write(0x1A, static_cast<std::uint8_t>(feedback & 0x7F)) &&
               motor_->motor_read(0x1D, control) &&
               motor_->motor_write(0x1D, static_cast<std::uint8_t>((control & ~0x08) | 0x20)) &&
               motor_->motor_write(0x01, 0x05);  // real-time mode
    }
    bool drive(bool on) noexcept { return motor_->motor_write(0x02, on ? strong : 0); }
    bool finish() noexcept {
        state_ = State::idle;
        const bool still = drive(false) && motor_->motor_write(0x01, 0x40);  // standby
        // Tried twice: this is what ends the shaking for certain.
        return (motor_->motor_power(false) || motor_->motor_power(false)) && still;
    }
    void fail(std::uint64_t now) noexcept {
        if (state_ != State::idle) (void)finish();
        if (failures_ != UINT32_MAX) ++failures_;
        if (failed_ < tries) ++failed_;
        failed_at_ = now;
        waiting_ = false;
    }

    Motor* motor_{};
    Pattern pattern_{};
    std::size_t at_{};
    std::uint64_t until_{}, failed_at_{};
    std::uint32_t failures_{};
    unsigned failed_{};
    State state_{State::idle};
    Chime next_{};
    bool waiting_{}, enabled_{true};
};

}  // namespace meshable::sound
