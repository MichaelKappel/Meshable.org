#pragma once
// API-shape double of deep sleep: notes what would wake the chip, and returns.
#include "driver/gpio.h"
enum esp_sleep_wakeup_cause_t {
    ESP_SLEEP_WAKEUP_UNDEFINED,
    ESP_SLEEP_WAKEUP_EXT0,
    ESP_SLEEP_WAKEUP_TIMER
};
namespace sdk_sleep_stub {
inline esp_sleep_wakeup_cause_t cause{};
inline int wake_pin{-1}, wake_level{-1};
inline std::uint64_t timer_us{};
inline unsigned sleeps{};
inline void reset() {
    cause = ESP_SLEEP_WAKEUP_UNDEFINED;
    wake_pin = wake_level = -1;
    timer_us = 0;
    sleeps = 0;
}
}  // namespace sdk_sleep_stub
inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() {
    return sdk_sleep_stub::cause;
}
inline esp_err_t esp_sleep_enable_ext0_wakeup(gpio_num_t pin, int level) {
    sdk_sleep_stub::wake_pin = pin;
    sdk_sleep_stub::wake_level = level;
    return ESP_OK;
}
inline esp_err_t esp_sleep_enable_timer_wakeup(std::uint64_t us) {
    sdk_sleep_stub::timer_us = us;
    return ESP_OK;
}
inline void esp_deep_sleep_start() {
    ++sdk_sleep_stub::sleeps;
}
