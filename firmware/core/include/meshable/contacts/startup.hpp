#pragma once
// The order of a start (v0.1.245): screen first, then the LoRa radio, noting
// each step in the restart trail so a restart can be traced to it.
//
// Starting the radio and the screen's light together is the device's highest
// load, and the radio start holds up drawing. The owner's Pager stopped at
// that moment with a half drawn screen on a nearly empty battery.
#include "../restart.hpp"
#include "app.hpp"

namespace meshable::contacts {

class Startup {
public:
    static constexpr std::uint64_t settle_ms = 300, radio_ms = 10000;

    Startup(RestartTrail& trail, App& app) noexcept : trail_(trail), app_(app) {}

    // Before the first screen. Returns the report for the boot log.
    RestartTrail::Report begin(RestartCause cause) noexcept {
        const auto r = trail_.begin(cause);
        app_.set_start_note(RestartTrail::note(r));
        if (r.pause_radio())
            app_.pause_radio();
        else
            app_.hold_radio(true);
        return r;
    }
    // Every loop; `visible` once the first screen is lit.
    void step(bool visible, std::uint64_t now) noexcept {
        using Stage = RestartTrail::Stage;
        trail_.alive(now);
        switch (phase_) {
            case Phase::dark:
                if (!visible) return;
                trail_.stage(Stage::screen_on);
                since_ = now;
                phase_ = Phase::lit;
                return;
            case Phase::lit:
                if (now - since_ < settle_ms) return;
                trail_.stage(Stage::radio_start);
                app_.hold_radio(false);
                since_ = now;
                phase_ = Phase::radio;
                return;
            case Phase::radio:
                if (app_.lora_state() == App::Lora::starting && now - since_ < radio_ms) return;
                trail_.stage(Stage::running);
                phase_ = Phase::done;
                return;
            case Phase::done:
                return;
        }
    }

private:
    enum class Phase : std::uint8_t { dark, lit, radio, done };
    RestartTrail& trail_;
    App& app_;
    Phase phase_{Phase::dark};
    std::uint64_t since_{};
};

}  // namespace meshable::contacts
