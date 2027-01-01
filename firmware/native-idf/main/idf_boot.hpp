#pragma once
// Start-up of either device (v0.1.245): why it started goes to the boot log
// and, when it matters, to the first screen; the LoRa radio waits for that
// screen; after a minute the log says how much of the main task's stack and of
// the internal memory is left, and at any time that the LoRa chip is in trouble.
// A new version is kept once it has run well (v0.1.257).
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "idf_device_settings.hpp"
#include "idf_restart.hpp"
#include "idf_update.hpp"
#include "meshable/contacts/startup.hpp"

namespace meshable::native_restart {

// Survives a restart, not a power cut; RestartTrail checks what it finds.
RTC_NOINIT_ATTR static RestartTrail trail;

class Boot {
public:
    explicit Boot(contacts::App& app) noexcept : startup_(trail, app), app_(app) {}
    void begin() noexcept {
        report_ = startup_.begin(cause());
        char text[160];
        RestartTrail::describe(report_, text, sizeof text);
        ESP_LOGI("meshable", "Start reason: %s", text);
        update_.begin();
        // Says more than the fault that ended the new version.
        if (update_.trial().note(note_, sizeof note_)) app_.set_start_note(note_);
    }
    const RestartTrail::Report& report() const noexcept { return report_; }
    const Trial& trial() const noexcept { return update_.trial(); }
    void keep_version() noexcept { update_.keep(); }
    void step(bool visible) noexcept {
        const auto now = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
        startup_.step(visible, now);
        update_.step(visible, now);
        if (!stack_logged_ && now >= 60000) {
            stack_logged_ = true;
            ESP_LOGI("meshable", "Main task stack: %u bytes never used",
                     static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
            ESP_LOGI("meshable", "Internal memory: %u bytes free, %u at the least",
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                     static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
        }
        // The LoRa chip stopped answering or did not start (v0.1.250); the app
        // tries again with growing pauses.
        if (const auto n = app_.radio_troubles(); n != radio_logged_) {
            radio_logged_ = n;
            ESP_LOGW("meshable", "LoRa radio trouble: %u since the start", n);
        }
    }

private:
    contacts::Startup startup_;
    contacts::App& app_;
    native_update::IdfUpdate update_;
    RestartTrail::Report report_{};
    char note_[64]{};  // the app keeps the pointer
    bool stack_logged_{};
    unsigned radio_logged_{};
};

}  // namespace meshable::native_restart
