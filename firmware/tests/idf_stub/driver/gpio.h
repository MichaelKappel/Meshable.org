#pragma once
#include "i2c_master.h"
struct gpio_config_t {
    std::uint64_t pin_bit_mask{};
    int mode{}, pull_up_en{}, intr_type{};
};
inline constexpr int GPIO_MODE_OUTPUT = 1, GPIO_MODE_INPUT = 2, GPIO_PULLUP_ENABLE = 1,
                     GPIO_INTR_NEGEDGE = 2;
using gpio_isr_t = void (*)(void*);
namespace sdk_gpio_stub {
inline std::array<int, 49> levels{};
inline unsigned calls{}, fail_at{};
inline bool step() {
    return ++calls != fail_at;
}
// Edge interrupts: handlers by pin; pulse() plays falling edges into them.
inline std::array<gpio_isr_t, 49> handlers{};
inline std::array<void*, 49> handler_args{};
inline bool isr_service{};
inline void pulse(int pin, unsigned n = 1) {
    for (unsigned i = 0; i < n; ++i)
        if (handlers[pin]) handlers[pin](handler_args[pin]);
}
}  // namespace sdk_gpio_stub
inline esp_err_t gpio_install_isr_service(int) {
    if (sdk_gpio_stub::isr_service) return ESP_ERR_INVALID_STATE;
    sdk_gpio_stub::isr_service = true;
    return ESP_OK;
}
inline esp_err_t gpio_isr_handler_add(gpio_num_t pin, gpio_isr_t handler, void* arg) {
    if (!sdk_gpio_stub::isr_service || !handler) return ESP_ERR_INVALID_STATE;
    sdk_gpio_stub::handlers[pin] = handler;
    sdk_gpio_stub::handler_args[pin] = arg;
    return ESP_OK;
}
inline esp_err_t gpio_set_level(gpio_num_t pin, int value) {
    if (!sdk_gpio_stub::step()) return ESP_ERR_TIMEOUT;
    sdk_gpio_stub::levels[pin] = value;
    return ESP_OK;
}
// A pad that is held keeps its level, as the chip does in deep sleep.
inline constexpr gpio_num_t GPIO_NUM_0 = 0;
namespace sdk_gpio_stub {
inline std::array<bool, 49> held{};
inline bool held_in_sleep{};
inline void (*on_read)(int) = nullptr;  // before each look at a pin
}  // namespace sdk_gpio_stub
inline esp_err_t gpio_hold_en(gpio_num_t pin) {
    sdk_gpio_stub::held[pin] = true;
    return ESP_OK;
}
inline esp_err_t gpio_hold_dis(gpio_num_t pin) {
    sdk_gpio_stub::held[pin] = false;
    return ESP_OK;
}
inline void gpio_deep_sleep_hold_en() {
    sdk_gpio_stub::held_in_sleep = true;
}
inline void gpio_deep_sleep_hold_dis() {
    sdk_gpio_stub::held_in_sleep = false;
}
inline int gpio_get_level(gpio_num_t pin) {
    if (sdk_gpio_stub::on_read) sdk_gpio_stub::on_read(pin);
    return sdk_gpio_stub::levels[pin];
}
inline esp_err_t gpio_config(const gpio_config_t*) {
    return sdk_gpio_stub::step() ? ESP_OK : ESP_ERR_TIMEOUT;
}
