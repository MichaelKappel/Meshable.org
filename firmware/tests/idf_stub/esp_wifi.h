#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include "esp_event.h"
inline esp_err_t esp_wifi_init(const wifi_init_config_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_deinit() {
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_storage(wifi_storage_t) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_set_mode(wifi_mode_t) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_set_mac(wifi_interface_t, const std::uint8_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_set_config(wifi_interface_t, wifi_config_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_start() {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_stop() {
    return ESP_OK;
}
enum wifi_bandwidth_t { WIFI_BW_HT20 = 1, WIFI_BW_HT40 };
inline esp_err_t esp_wifi_set_bandwidth(wifi_interface_t, wifi_bandwidth_t) {
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_max_tx_power(std::int8_t) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_connect() {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_disconnect() {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*, bool) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t*) {
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_clear_ap_list() {
    return ESP_OK;
}
