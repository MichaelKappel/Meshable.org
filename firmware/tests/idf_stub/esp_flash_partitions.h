#pragma once
// API-shape fixture: one row of ESP-IDF's record of which program starts.
#include <cstdint>
struct esp_ota_select_entry_t {
    std::uint32_t ota_seq;
    std::uint8_t seq_label[20];
    std::uint32_t ota_state;
    std::uint32_t crc;
};
enum esp_ota_img_states_t : std::uint32_t {
    ESP_OTA_IMG_NEW = 0,
    ESP_OTA_IMG_PENDING_VERIFY = 1,
    ESP_OTA_IMG_VALID = 2,
    ESP_OTA_IMG_INVALID = 3,
    ESP_OTA_IMG_ABORTED = 4,
    ESP_OTA_IMG_UNDEFINED = 0xffffffff
};
