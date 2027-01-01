#pragma once
// Keeps the panel in step with the device (v0.1.263). Twice an owner's Pager
// stood with a half-changed picture while everything behind it went on: the
// panel had stopped taking pictures, right after the radio had started, with a
// nearly empty battery. Whatever does it, the device must not need a restart:
//
// - the panel's settings are sent again now and then, and the picture is drawn
//   again behind what has changed, so that nothing of it is seen;
// - every time the screen goes dark the panel is started from its beginning;
// - a panel that can be asked is asked every second, and started anew at once
//   when it has forgotten its settings.
#include "raster.hpp"

namespace meshable::pager_display {

class PanelCare {
public:
    static constexpr std::uint64_t renew_ms = 5000, ask_ms = 1000, wait_ms = 130;
    // After something that may have disturbed it.
    static constexpr std::array<std::uint64_t, 2> after_ms{300, 1500};
    enum class Do : std::uint8_t {
        paint,
        wait,  // it is being started: nothing is painted
        fault
    };

    // Every loop, before the presenter. `disturbances`: a number that changes
    // when a radio is switched on or off.
    Do step(PanelPort& port, Presenter& presenter, bool blank, std::uint32_t disturbances,
            std::uint64_t now) noexcept {
        if (disturbances != disturbances_) {
            disturbances_ = disturbances;
            disturbed_ = now;
            settled_ = 0;
        }
        if (blank && !dark_) begin();
        dark_ = blank;
        if (stage_ != Stage::runs) return start(port, now);
        if (blank || !presenter.visible()) return Do::paint;
        if (now >= ask_next_) {
            ask_next_ = now + ask_ms;
            const auto a = port.answer();
            if (a == PanelAnswer::right) {
                answers_ = true;
                wrong_ = 0;
            } else if (answers_ && ++wrong_ >= 2) {
                // Never believed for ever: a line that only sometimes answers.
                answers_ = ++restarts_ < restarts_max;
                begin();
                return presenter.hide() ? Do::wait : Do::fault;
            }
        }
        const bool due = settled_ < after_ms.size() && now - disturbed_ >= after_ms[settled_];
        if (due) ++settled_;
        if (due || now >= renew_next_) {
            renew_next_ = now + renew_ms;
            if (port.care(PanelStep::settings) == PixelWrite::fault) return Do::fault;
            presenter.renew();
        }
        return Do::paint;
    }
    // It has answered as it should.
    bool answers() const noexcept { return answers_; }
    unsigned restarts() const noexcept { return restarts_; }

private:
    static constexpr unsigned restarts_max = 20;
    enum class Stage : std::uint8_t { runs, reset, wake, settings };
    void begin() noexcept {
        stage_ = Stage::reset;
        until_ = 0;
        wrong_ = 0;
    }
    // From the beginning, with the light off, a step at a time.
    Do start(PanelPort& port, std::uint64_t now) noexcept {
        if (now < until_) return Do::wait;
        const auto step = stage_ == Stage::reset  ? PanelStep::reset
                          : stage_ == Stage::wake ? PanelStep::wake
                                                  : PanelStep::settings;
        const auto done = port.care(step);
        if (done != PixelWrite::complete)
            return done == PixelWrite::deferred ? Do::wait : Do::fault;
        if (stage_ == Stage::settings) {
            stage_ = Stage::runs;
            renew_next_ = now + renew_ms;
            return Do::paint;
        }
        stage_ = stage_ == Stage::reset ? Stage::wake : Stage::settings;
        until_ = now + wait_ms;
        return Do::wait;
    }

    Stage stage_{Stage::runs};
    bool dark_{}, answers_{};
    unsigned wrong_{}, restarts_{};
    std::size_t settled_{after_ms.size()};
    std::uint32_t disturbances_{};
    std::uint64_t disturbed_{}, renew_next_{}, ask_next_{}, until_{};
};

}  // namespace meshable::pager_display
