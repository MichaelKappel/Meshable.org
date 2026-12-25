#pragma once
#include "runtime.hpp"
#include "meshable/sound/player.hpp"
#include "../display/raster.hpp"
namespace meshable::pager_app {
// Runtime always runs before the optional display step. Display failures do not
// inhibit RX, timers, TX, alerts or power observation. Not a physical task scheduler.
struct LoopResult {
    TickResult runtime;
    bool panel_ok;
    bool peripheral_ok{true};
};
// Refresh presentation time after mandatory services, never feed a stale
// pre-I/O timestamp back into the monotonic power monitor. On clock loss the
// UI remains usable with unknown battery data; mandatory services still run.
inline bool render_checked_frame(Frame& frame, Shell& shell, Controller& controls,
                                 std::optional<pager_monitor::Millis> now,
                                 std::uint32_t alert_failures = 0, std::uint32_t tone_failures = 0,
                                 std::uint32_t suppressed = 0,
                                 const ReceiveHealth* health = nullptr,
                                 std::optional<AlertLifecycle> alerts = {}) noexcept {
    if (now && !controls.energy_clock_fault() && shell.observe_time(*now)) {
        render_frame(frame, shell, controls, std::optional<pager_monitor::Millis>{*now},
                     alert_failures, tone_failures, suppressed, health, alerts);
        return true;
    }
    controls.invalidate_clock();
    shell.invalidate_clock();
    render_frame(frame, shell, controls, std::nullopt, alert_failures, tone_failures, suppressed,
                 health, alerts);
    return false;
}
class PresentationLoop final {
public:
    PresentationLoop(Runtime& runtime, Shell& shell, Controller& controls,
                     pager_display::Presenter& panel, sound::Player& sounds, Frame& frame) noexcept
        : runtime_(runtime),
          shell_(shell),
          controls_(controls),
          panel_(panel),
          sounds_(sounds),
          frame_(frame) {}
    LoopResult tick(pager_monitor::Millis now, std::uint32_t tone_failures = 0) noexcept {
        return tick_checked(
            now, [now]() noexcept { return std::optional<pager_monitor::Millis>{now}; },
            tone_failures);
    }
    template <class Sample>
    LoopResult tick_checked(std::optional<pager_monitor::Millis> now, Sample&& sample,
                            std::uint32_t tone_failures = 0) noexcept {
        return tick_with_service(now, sample, []() noexcept { return true; }, tone_failures);
    }
    // One bounded, serialized native service step between mandatory logical
    // work and optional display. It must own its own time/authorization checks;
    // call even on local clock fault so known accepted I/O can drain. Never
    // interpret service success as RF or physical acceptance.
    template <class Sample, class Service>
    LoopResult tick_with_service(std::optional<pager_monitor::Millis> now, Sample&& sample,
                                 Service&& service, std::uint32_t tone_failures = 0) noexcept {
        sounds_.volume(controls_.settings().value().sound());
        auto result = runtime_.tick_checked(now, sample);
        if (now) sound_ms_ = *now;  // a chime ends without a clock too
        sounds_.step(sound_ms_);
        const bool peripheral_ok = service();
        const auto presented =
            result.local_clock_valid ? sample() : std::optional<pager_monitor::Millis>{};
        if (!render_checked_frame(frame_, shell_, controls_, presented, runtime_.alert_failures(),
                                  tone_failures, runtime_.suppressed_alerts(),
                                  &runtime_.receive_health(), runtime_.alert_lifecycle())) {
            result.local_clock_valid = false;
            result.power = pager_monitor::Poll::clock_error;
        }
        return {result, panel_.service(frame_), peripheral_ok};
    }

private:
    Runtime& runtime_;
    Shell& shell_;
    Controller& controls_;
    pager_display::Presenter& panel_;
    sound::Player& sounds_;
    pager_monitor::Millis sound_ms_{};
    Frame& frame_;  // caller-owned scratch, exclusively used by the presentation owner during tick
};
}  // namespace meshable::pager_app
