#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include "driver/spi_master.h"  // esp_err_t
#ifndef ESP_FAIL
#define ESP_FAIL (-1)
#endif
#ifndef ESP_ERR_INVALID_STATE
#define ESP_ERR_INVALID_STATE 0x103
#endif
#ifndef ESP_ERR_NO_MEM
#define ESP_ERR_NO_MEM 0x101
#endif
#include "../wifi_stub/wifi_types.hpp"
inline const char* esp_err_to_name(esp_err_t) {
    return "error";
}
inline esp_err_t esp_event_loop_create_default() {
    return ESP_FAIL;
}
inline esp_err_t esp_event_handler_instance_register(esp_event_base_t, std::int32_t,
                                                     esp_event_handler_t, void*,
                                                     esp_event_handler_instance_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_event_handler_instance_unregister(esp_event_base_t, std::int32_t,
                                                       esp_event_handler_instance_t) {
    return ESP_FAIL;
}
