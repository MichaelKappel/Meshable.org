#pragma once
#include "i2c_master.h"
// LEDC PWM: remembers the pin, its frequency and the duty now applied.
enum ledc_mode_t { LEDC_LOW_SPEED_MODE };
enum ledc_timer_bit_t { LEDC_TIMER_8_BIT = 8 };
enum ledc_timer_t { LEDC_TIMER_0 };
enum ledc_channel_t { LEDC_CHANNEL_0 };
enum ledc_clk_cfg_t { LEDC_AUTO_CLK };
struct ledc_timer_config_t {
    ledc_mode_t speed_mode{};
    ledc_timer_bit_t duty_resolution{};
    ledc_timer_t timer_num{};
    std::uint32_t freq_hz{};
    ledc_clk_cfg_t clk_cfg{};
};
struct ledc_channel_config_t {
    int gpio_num{};
    ledc_mode_t speed_mode{};
    ledc_channel_t channel{};
    ledc_timer_t timer_sel{};
    std::uint32_t duty{};
    int hpoint{};
};
namespace sdk_ledc_stub {
inline int pin{-1};
inline std::uint32_t hz{}, duty{}, staged{};
inline unsigned changes{};
inline bool fail{};
inline void reset() {
    pin = -1;
    hz = duty = staged = 0;
    changes = 0;
    fail = false;
}
}  // namespace sdk_ledc_stub
inline esp_err_t ledc_timer_config(const ledc_timer_config_t* c) {
    if (sdk_ledc_stub::fail) return ESP_ERR_INVALID_STATE;
    sdk_ledc_stub::hz = c->freq_hz;
    return ESP_OK;
}
inline esp_err_t ledc_channel_config(const ledc_channel_config_t* c) {
    if (sdk_ledc_stub::fail || !sdk_ledc_stub::hz) return ESP_ERR_INVALID_STATE;
    sdk_ledc_stub::pin = c->gpio_num;
    sdk_ledc_stub::duty = c->duty;
    return ESP_OK;
}
inline esp_err_t ledc_set_duty(ledc_mode_t, ledc_channel_t, std::uint32_t duty) {
    if (sdk_ledc_stub::fail || sdk_ledc_stub::pin < 0) return ESP_ERR_INVALID_STATE;
    sdk_ledc_stub::staged = duty;
    return ESP_OK;
}
inline esp_err_t ledc_update_duty(ledc_mode_t, ledc_channel_t) {
    if (sdk_ledc_stub::fail || sdk_ledc_stub::pin < 0) return ESP_ERR_INVALID_STATE;
    sdk_ledc_stub::duty = sdk_ledc_stub::staged;
    ++sdk_ledc_stub::changes;
    return ESP_OK;
}
