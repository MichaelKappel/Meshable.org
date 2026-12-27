#pragma once
// The device check behind the screen (v0.1.254): what the app knows about each
// part goes into the report twice a second, what only the device knows is
// added by its main loop, and the lines for the boot log come out one by one.
#include "app.hpp"
#include "../check/reporter.hpp"

namespace meshable::contacts {

// What this app can say about the device by itself.
inline void look_over(const App& app, checks::Report& r) noexcept {
    using checks::Part;
    using checks::Result;
    using Lora = App::Lora;
    const auto traffic = app.radio_traffic();
    const auto troubles = app.radio_troubles();
    switch (app.lora_state()) {
        case Lora::absent:
            r.measured(Part::radio, Result::none, "%s", "");
            break;
        case Lora::off:
            r.measured(Part::radio, Result::off, "LoRa is turned off");
            break;
        case Lora::no_region:
            r.measured(Part::radio, Result::off, "no region chosen yet");
            break;
        case Lora::failed:
            r.measured(Part::radio, Result::fails, "did not start, %u tries", troubles);
            break;
        case Lora::starting:
            r.measured(Part::radio, Result::untried, "starting");
            break;
        case Lora::paused:
            r.measured(Part::radio, Result::look, "paused after restarts");
            break;
        case Lora::on:
            if (troubles)
                r.measured(Part::radio, Result::look, "%lu sent, %lu heard, %u faults",
                           static_cast<unsigned long>(traffic.sent),
                           static_cast<unsigned long>(traffic.heard), troubles);
            else
                r.measured(Part::radio, traffic.heard ? Result::works : Result::untried,
                           "%lu sent, %lu heard", static_cast<unsigned long>(traffic.sent),
                           static_cast<unsigned long>(traffic.heard));
    }

    const auto people = static_cast<unsigned>(app.state().book.size());
    switch (app.power()) {
        case App::Power::off:
            r.measured(Part::bluetooth, Result::off, "turned off, %u in the list", people);
            break;
        case App::Power::failed:
            r.measured(Part::bluetooth, Result::fails, "did not start");
            break;
        case App::Power::starting:
            r.measured(Part::bluetooth, Result::untried, "starting");
            break;
        case App::Power::on:
            r.measured(Part::bluetooth, Result::works, "on, %u in the list", people);
    }

    switch (app.sound_state()) {
        case App::Sound::absent:
            r.measured(Part::sound, Result::none, "%s", "");
            break;
        case App::Sound::failed:
            r.measured(Part::sound, Result::fails, "the speaker does not answer");
            break;
        case App::Sound::ready:
            r.measured(Part::sound, Result::untried, "volume %u%%", app.volume());
    }
    const auto toggle = [&r](Part part, App::Toggle t) noexcept {
        r.measured(part, t == App::Toggle::absent ? Result::none : Result::untried, "%s",
                   t == App::Toggle::off ? "turned off in the list" : "");
    };
    toggle(Part::vibration, app.vibration_state());
    toggle(Part::light, app.key_light_state());
    r.measured(Part::keys, Result::untried, "%s", "");
    r.measured(Part::roller, Result::untried, "%s", "");
    r.measured(Part::tags, app.reads_tags() ? Result::untried : Result::none, "%s", "");

    switch (app.identity()) {
        case Identity::device:
            r.measured(Part::card, Result::off, "no card in");
            break;
        case Identity::card:
            r.measured(Part::card, Result::works, "identity and messages are on it");
            break;
        case Identity::card_unreadable:
            r.measured(Part::card, Result::look, "a card is in and cannot be read");
    }
    if (app.saving())
        r.measured(Part::storage, Result::works, "%u in the list", people);
    else
        r.measured(Part::storage, Result::fails, "nothing is being saved");
    if (const auto b = app.battery())
        r.measured(Part::battery, app.battery_low() ? Result::look : Result::works, "%u%%%s",
                   b->percent, b->external ? ", on external power" : "");
    if (const auto* c = app.clock())
        r.measured(Part::clock, c->known() ? Result::works : Result::untried, "%s",
                   c->known() ? clocks::source_words(c->source()) : "");
}

class CheckService {
public:
    static constexpr std::uint64_t look_ms = 500;
    static constexpr std::size_t line_size = 128;

    // "T-LoRa Pager"; both must outlive this object.
    CheckService(App& app, const char* device, const char* version) noexcept
        : app_(app), reporter_(device, version) {
        app.attach_checks(&report_);
    }
    CheckService(const CheckService&) = delete;
    CheckService& operator=(const CheckService&) = delete;

    // The computer on USB wants the report.
    void ask() noexcept { reporter_.ask(); }
    // Every loop. `add(report)` puts in what only the device knows, `say(line)`
    // writes to the boot log.
    template <class Add, class Say>
    void step(std::uint64_t now, Add add, Say say) noexcept {
        if (app_.take_check_done()) reporter_.ask();
        if (now >= next_) {
            next_ = now + look_ms;
            look_over(app_, report_);
            add(report_);
        }
        char line[line_size];
        if (reporter_.step(now, report_, line, sizeof line)) say(line);
    }
    const checks::Report& report() const noexcept { return report_; }

private:
    App& app_;
    checks::Report report_{};
    checks::Reporter reporter_;
    std::uint64_t next_{};
};

}  // namespace meshable::contacts
