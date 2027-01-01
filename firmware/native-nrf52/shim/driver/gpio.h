#pragma once
// Pins by their number: 0 to 31 are port 0, 32 to 47 port 1.
#include <stdint.h>
#include "esp_err.h"
typedef int gpio_num_t;
typedef enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT } gpio_mode_t;
typedef enum { GPIO_PULL_NONE, GPIO_PULL_UP, GPIO_PULL_DOWN } gpio_pull_t;
typedef struct {
    uint64_t pin_bit_mask;
    gpio_mode_t mode;
    gpio_pull_t pull;
} gpio_config_t;
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t gpio_config(const gpio_config_t* c);
int gpio_get_level(gpio_num_t pin);
esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level);
#ifdef __cplusplus
}
#endif
