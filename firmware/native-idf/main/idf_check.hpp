#pragma once
// The device check on real hardware (v0.1.254): the report goes to the boot
// log, where the installer page reads it, with what only the chip and the board
// know. contacts/check_service.hpp has the rest.
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "idf_time.hpp"
#include "meshable/contacts/check_service.hpp"
#include "meshable/restart.hpp"
#include "meshable/version.hpp"

namespace meshable::native_check {

class IdfCheck {
public:
    // What both devices should keep free at all times (.uai/progress.uai).
    static constexpr unsigned stack_least = 4000, memory_least = 20000;

    IdfCheck(contacts::App& app, const char* device) noexcept
        : service_(app, device, version_text) {}
    IdfCheck(const IdfCheck&) = delete;
    IdfCheck& operator=(const IdfCheck&) = delete;

    // Every loop. `add(report)`: what only this board knows.
    template <class Add>
    void step(const RestartTrail::Report& start, native_clock::IdfTime& time, Add add) noexcept {
        if (time.take_check()) service_.ask();
        service_.step(
            static_cast<std::uint64_t>(esp_timer_get_time()) / 1000,
            [&](checks::Report& r) noexcept {
                using checks::Part;
                using checks::Result;
                r.measured(Part::start, start.unexpected() ? Result::look : Result::works, "%s",
                           RestartTrail::words(start.cause));
                const auto stack = static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
                const auto memory =
                    static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
                r.measured(
                    Part::memory,
                    stack < stack_least || memory < memory_least ? Result::look : Result::works,
                    "at least %u and %u bytes free", memory, stack);
                satellites(r, time.gps());
                add(r);
            },
            [](const char* line) noexcept { ESP_LOGI("meshable", "%s", line); });
    }

private:
    static void satellites(checks::Report& r, clocks::Keeper::Gps gps) noexcept {
        using Gps = clocks::Keeper::Gps;
        using checks::Part;
        using checks::Result;
        switch (gps) {
            case Gps::absent:
                r.measured(Part::gps, Result::none, "%s", "");
                break;
            case Gps::idle:
                r.measured(Part::gps, Result::untried, "off until you open Places");
                break;
            case Gps::looking:
                r.measured(Part::gps, Result::untried, "no word from it yet");
                break;
            case Gps::found:
                r.measured(Part::gps, Result::works, "the receiver answers");
                break;
            case Gps::silent:
                r.measured(Part::gps, Result::fails, "no answer at any speed");
        }
    }

    contacts::CheckService service_;
};

}  // namespace meshable::native_check
