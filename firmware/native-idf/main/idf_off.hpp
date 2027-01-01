#pragma once
// Turning the device off, and on again (v0.1.267). First everything is saved,
// then the board takes its own supply away if it can (the Pager without its
// cable). What cannot be off sleeps as deeply as the chip can, dark and without
// radios, until its button, GPIO0, is held: BOOT on the Pager, the trackball on
// the T-Deck Plus.
//
// A device that sleeps on its cable looks every half minute whether the cable
// is still there, and is off for good as soon as it is not.
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "meshable/contacts/app.hpp"
#include <initializer_list>

namespace meshable::native_off {

inline constexpr gpio_num_t button = GPIO_NUM_0;
inline constexpr unsigned look_again_s = 30;

// The pads that keep the device dark, low while it sleeps.
inline void keep_low(std::initializer_list<int> pads, bool keep) noexcept {
    for (const int n : pads) {
        const auto pad = static_cast<gpio_num_t>(n);
        if (keep) (void)gpio_set_level(pad, 0);
        (void)(keep ? gpio_hold_en(pad) : gpio_hold_dis(pad));
    }
    keep ? gpio_deep_sleep_hold_en() : gpio_deep_sleep_hold_dis();
}

// Does not come back: the next start is a new one. `watch`: look at the cable.
inline void rest(std::initializer_list<int> pads, bool watch) noexcept {
    // The press that chose "Turn off" on the T-Deck Plus is not one that wakes it.
    for (int i = 0; i < 150 && gpio_get_level(button) == 0; ++i)
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
    keep_low(pads, true);
    (void)rtc_gpio_pullup_en(button);
    (void)rtc_gpio_pulldown_dis(button);
    (void)esp_sleep_enable_ext0_wakeup(button, 0);
    if (watch) (void)esp_sleep_enable_timer_wakeup(std::uint64_t{look_again_s} * 1000000);
    esp_deep_sleep_start();
}

// The end of this run, with the card closed and the screen dark.
inline void end(contacts::Off what, std::initializer_list<int> pads, bool watch) noexcept {
    vTaskDelay(pdMS_TO_TICKS(60));  // what the card's task has begun
    if (what == contacts::Off::restart) esp_restart();
    rest(pads, watch);
}

// The first thing of every start: false when the device is off and stays so.
// Only a button that is held turns it on, not one pressed in a pocket.
inline bool turned_on(std::initializer_list<int> pads) noexcept {
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) return true;
    (void)rtc_gpio_deinit(button);
    gpio_config_t in{};
    in.pin_bit_mask = 1;
    in.mode = GPIO_MODE_INPUT;
    in.pull_up_en = GPIO_PULLUP_ENABLE;
    (void)gpio_config(&in);
    if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_EXT0) return false;
    for (int i = 0; i < 30; ++i) {  // with what the start itself takes, about a second
        if (gpio_get_level(button) != 0) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    keep_low(pads, false);
    return true;
}

// Waits until what the user wants may happen: everything saved, or nothing more
// to hope for after some seconds.
class Leaving {
public:
    static constexpr std::uint64_t patience_ms = 8000;
    template <class Card>
    contacts::Off step(const contacts::App& app, Card& card, std::uint64_t now) noexcept {
        const auto what = app.leaving();
        if (what == contacts::Off::nothing) return what;
        if (!since_) {
            since_ = now ? now : 1;
            card.hurry();
        }
        const bool saved = app.left() && card.settled();
        if (!saved && now - since_ < patience_ms) return contacts::Off::nothing;
        ESP_LOGI("meshable", "%s: %s", what == contacts::Off::off ? "Turned off" : "Starts again",
                 saved ? "everything is saved" : "not everything could be saved");
        return what;
    }

private:
    std::uint64_t since_{};
};

}  // namespace meshable::native_off
