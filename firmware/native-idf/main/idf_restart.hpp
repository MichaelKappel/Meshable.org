#pragma once
// Restart cause and early light control on the ESP32-S3 (v0.1.245). The trail
// itself is portable: meshable/restart.hpp.
#include "esp_attr.h"
#include "esp_system.h"
#include "meshable/restart.hpp"

namespace meshable::native_restart {

inline RestartCause cause() noexcept {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:
        case ESP_RST_EXT:
        case ESP_RST_DEEPSLEEP:  // turned off by its user, and on again (v0.1.267)
            return RestartCause::power_on;
        case ESP_RST_BROWNOUT:
        case ESP_RST_PWR_GLITCH:
            return RestartCause::power_dip;
        case ESP_RST_PANIC:
        case ESP_RST_CPU_LOCKUP:
            return RestartCause::crash;
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
            return RestartCause::stuck;
        case ESP_RST_USB:
        case ESP_RST_JTAG:
            return RestartCause::usb;
        case ESP_RST_SW:
            return RestartCause::software;
        default:  // ESP_RST_WDT too: the installer restarts the chip that way
            return RestartCause::other;
    }
}

}  // namespace meshable::native_restart

// After any reset the display still holds its last picture, and its light can
// float on until the program takes the pin: a stale or half drawn screen. The
// light pins are driven low as early as the program can.
#if __has_include("esp_private/startup_internal.h")
#include "driver/gpio.h"
#include "esp_private/startup_internal.h"
#include "esp_rom_gpio.h"
#define MESHABLE_LIGHTS_OFF_EARLY(...)                                     \
    ESP_SYSTEM_INIT_FN(meshable_lights_off, CORE, BIT(0), 900) {           \
        for (const int pin : {__VA_ARGS__}) {                              \
            const auto n = static_cast<gpio_num_t>(pin);                   \
            esp_rom_gpio_pad_select_gpio(static_cast<std::uint32_t>(pin)); \
            if (gpio_set_level(n, 0) != ESP_OK ||                          \
                gpio_set_direction(n, GPIO_MODE_OUTPUT) != ESP_OK)         \
                return ESP_OK; /* never stop a start for this */           \
        }                                                                  \
        return ESP_OK;                                                     \
    }
#else
#define MESHABLE_LIGHTS_OFF_EARLY(...) static_assert(true)
#endif
