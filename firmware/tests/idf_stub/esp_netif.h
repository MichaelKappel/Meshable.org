#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include "esp_event.h"
inline esp_err_t esp_netif_init() {
    return ESP_FAIL;
}
inline esp_netif_t* esp_netif_create_default_wifi_ap() {
    return nullptr;
}
inline esp_netif_t* esp_netif_create_default_wifi_sta() {
    return nullptr;
}
inline void esp_netif_destroy_default_wifi(void*) {}
