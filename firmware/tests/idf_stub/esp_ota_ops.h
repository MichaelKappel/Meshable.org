#pragma once
// API-shape fixture; the state lives in esp_partition.h.
#include "esp_app_desc.h"
#include "esp_partition.h"
#include <cstdio>
inline const esp_partition_t* esp_ota_get_running_partition() {
    return &sdk_ota_stub::state.places[sdk_ota_stub::state.running];
}
inline const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) {
    auto& s = sdk_ota_stub::state;
    return s.two ? &s.places[1 - s.running] : nullptr;
}
inline esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* out) {
    auto& s = sdk_ota_stub::state;
    const char* version = s.versions[p == &s.places[1]];
    if (!version) return ESP_ERR_INVALID_STATE;
    std::snprintf(out->version, sizeof out->version, "%s", version);
    return ESP_OK;
}
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* out) {
    auto& s = sdk_ota_stub::state;
    for (std::size_t row = 0; row < 2; ++row)
        if (s.two && s.good(row) && (s.rows[row].ota_seq - 1) % 2 == (p == &s.places[1])) {
            *out = static_cast<esp_ota_img_states_t>(s.rows[row].ota_state);
            return ESP_OK;
        }
    return ESP_ERR_INVALID_STATE;
}
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
    auto& s = sdk_ota_stub::state;
    ++s.marks;
    if (s.fails) return ESP_ERR_INVALID_STATE;
    std::size_t best = 2;
    for (std::size_t row = 0; row < 2; ++row)
        if (s.good(row) && s.rows[row].ota_state != ESP_OTA_IMG_ABORTED &&
            s.rows[row].ota_state != ESP_OTA_IMG_INVALID &&
            (best == 2 || s.rows[row].ota_seq > s.rows[best].ota_seq))
            best = row;
    if (best == 2) return ESP_ERR_INVALID_STATE;
    s.rows[best].ota_state = ESP_OTA_IMG_VALID;
    return ESP_OK;
}
