#pragma once
// Why the device started, and what it was doing when it last stopped
// (v0.1.245). Kept in memory that survives a restart but not a power cut; the
// device puts a reason to it (native-idf/main/idf_restart.hpp) and logs it.
//
// Before this, a Pager that restarted by itself left nothing to go on: the
// boot log looked the same whether power had dropped, the program had crashed
// or someone had pressed RST.
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace meshable {

enum class RestartCause : std::uint8_t {
    power_on,  // power applied, or the RST button
    power_dip,
    crash,
    stuck,  // a watchdog
    usb,    // reset by the computer over USB
    software,
    other
};

class RestartTrail {
public:
    enum class Stage : std::uint8_t { starting, screen_on, radio_start, running };

    struct Report {
        RestartCause cause{};
        bool known{};   // the trail survived: stage, seconds and count are real
        Stage stage{};  // what was going on when the device stopped
        std::uint32_t seconds{};
        unsigned in_a_row{};  // unexpected restarts, each within a minute of the last
        bool unexpected() const noexcept {
            return cause == RestartCause::power_dip || cause == RestartCause::crash ||
                   cause == RestartCause::stuck;
        }
        // The third in a row that began while the radio was starting or soon
        // after: leave it off, so the device can be used and charged.
        bool pause_radio() const noexcept {
            return known && in_a_row >= 3 && stage >= Stage::radio_start;
        }
    };

    // Call once at start with the reason the chip gives.
    Report begin(RestartCause cause) noexcept {
        Report r{};
        r.cause = cause;
        r.known = cause != RestartCause::power_on && intact();
        if (r.known) {
            r.stage = stage_;
            r.seconds = seconds_;
            r.in_a_row = r.unexpected() ? (seconds_ < settled_s ? count_ : 0u) + 1u : 0u;
        }
        magic_ = magic;
        count_ = static_cast<std::uint8_t>(r.in_a_row > 200 ? 200 : r.in_a_row);
        stage_ = Stage::starting;
        seconds_ = 0;
        seal();
        return r;
    }
    void stage(Stage s) noexcept {
        if (s == stage_) return;
        stage_ = s;
        seal();
    }
    // About once per loop; writes once a second.
    void alive(std::uint64_t now_ms) noexcept {
        const auto s = static_cast<std::uint32_t>(now_ms / 1000);
        if (s == seconds_) return;
        seconds_ = s;
        seal();
    }

    static const char* words(RestartCause c) noexcept {
        switch (c) {
            case RestartCause::power_on:
                return "power on or RST button";
            case RestartCause::power_dip:
                return "the supply voltage dropped too low (brownout)";
            case RestartCause::crash:
                return "a program fault";
            case RestartCause::stuck:
                return "the program stopped responding (watchdog)";
            case RestartCause::usb:
                return "reset by the computer over USB";
            case RestartCause::software:
                return "restarted by software";
            case RestartCause::other:
                break;
        }
        return "another reset";
    }
    static const char* words(Stage s) noexcept {
        switch (s) {
            case Stage::starting:
                return "while starting";
            case Stage::screen_on:
                return "after the screen came on";
            case Stage::radio_start:
                return "while the LoRa radio started";
            case Stage::running:
                break;
        }
        return "while running";
    }
    // One line for the boot log.
    static void describe(const Report& r, char* out, std::size_t size) noexcept {
        if (!r.known || !r.unexpected())
            std::snprintf(out, size, "%s", words(r.cause));
        else
            std::snprintf(out, size, "%s, %s, %lu s after start, %u in a row", words(r.cause),
                          words(r.stage), static_cast<unsigned long>(r.seconds), r.in_a_row);
    }
    // For the first screen; null when there is nothing to tell the user.
    static const char* note(const Report& r) noexcept {
        if (r.pause_radio())
            return r.cause == RestartCause::power_dip
                       ? "LoRa paused: power kept dropping. Charge the battery."
                       : "LoRa paused: the device kept restarting.";
        if (r.cause == RestartCause::power_dip)
            return "Restarted: power dropped. Charge the battery.";
        if (r.cause == RestartCause::crash || r.cause == RestartCause::stuck)
            return "Restarted after a fault. Please report it.";
        return nullptr;
    }

private:
    static constexpr std::uint32_t magic = 0x4d535254, settled_s = 60;
    std::uint32_t sum() const noexcept {
        return (magic_ * 31u + static_cast<std::uint32_t>(stage_)) * 31u + count_ * 7u +
               seconds_ * 0x9e3779b1u + 0x5bd1e995u;
    }
    void seal() noexcept { check_ = sum(); }
    bool intact() const noexcept {
        return magic_ == magic && check_ == sum() && stage_ <= Stage::running;
    }
    // Not initialised: placed in memory the chip leaves alone over a restart.
    std::uint32_t magic_;
    Stage stage_;
    std::uint8_t count_;
    std::uint32_t seconds_, check_;
};

}  // namespace meshable
