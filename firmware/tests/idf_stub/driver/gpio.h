#pragma once
#include "i2c_master.h"
struct gpio_config_t {std::uint64_t pin_bit_mask{};int mode{},pull_up_en{};};
inline constexpr int GPIO_MODE_OUTPUT=1,GPIO_MODE_INPUT=2,GPIO_PULLUP_ENABLE=1;
namespace sdk_gpio_stub {
inline std::array<int,49> levels{};
inline unsigned calls{},fail_at{};
inline bool step(){return ++calls!=fail_at;}
}
inline esp_err_t gpio_set_level(gpio_num_t pin,int value){if(!sdk_gpio_stub::step())return ESP_ERR_TIMEOUT;sdk_gpio_stub::levels[pin]=value;return ESP_OK;}
inline int gpio_get_level(gpio_num_t pin){return sdk_gpio_stub::levels[pin];}
inline esp_err_t gpio_config(const gpio_config_t*){return sdk_gpio_stub::step()?ESP_OK:ESP_ERR_TIMEOUT;}
