#pragma once
// API-shape fixture for NVS initialization; see nvs.h for the record model.
#include "nvs.h"
namespace sdk_nvs_stub {
inline esp_err_t init_result = ESP_OK;
inline unsigned erases{};
}  // namespace sdk_nvs_stub
inline esp_err_t nvs_flash_init() {
    const auto r = sdk_nvs_stub::init_result;
    if (r == ESP_OK) sdk_nvs_stub::contacts.initialized = true;
    return r;
}
inline esp_err_t nvs_flash_erase() {
    ++sdk_nvs_stub::erases;
    sdk_nvs_stub::contacts = sdk_nvs_stub::Default{};
    sdk_nvs_stub::meshkey = sdk_nvs_stub::Default{};
    sdk_nvs_stub::meshpeers = sdk_nvs_stub::Default{};
    sdk_nvs_stub::init_result = ESP_OK;
    return ESP_OK;
}
