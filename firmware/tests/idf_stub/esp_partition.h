#pragma once
// API-shape fixture with two program places and ESP-IDF's record of which one
// starts, kept as the rows that are in the flash. Not a model of the
// bootloader: tools/emulator.py runs the real one.
#include "driver/spi_master.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
enum esp_partition_type_t { ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_TYPE_DATA = 1 };
enum esp_partition_subtype_t {
    ESP_PARTITION_SUBTYPE_DATA_OTA = 0,
    ESP_PARTITION_SUBTYPE_APP_OTA_MIN = 0x10,
    ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10,
    ESP_PARTITION_SUBTYPE_APP_OTA_1 = 0x11
};
struct esp_partition_t {
    esp_partition_type_t type;
    esp_partition_subtype_t subtype;
    std::uint32_t address, size, erase_size;
};
#include "esp_flash_partitions.h"
namespace sdk_ota_stub {
struct State {
    std::array<esp_partition_t, 3> places{{
        {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0x10000, 0x300000, 4096},
        {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, 0x310000, 0x300000, 4096},
        {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, 0x610000, 0x2000, 4096},
    }};
    std::array<esp_ota_select_entry_t, 2> rows{};  // use blank()
    std::array<const char*, 2> versions{};         // null: no program that can be read
    std::size_t running{};
    unsigned marks{}, erases{}, writes{};
    bool two{true}, fails{};
    void blank(std::size_t row) { std::memset(&rows[row], 0xff, sizeof rows[row]); }
    void set(std::size_t row, std::uint32_t seq, std::uint32_t state) {
        blank(row);
        rows[row].ota_seq = seq;
        rows[row].ota_state = state;
        rows[row].crc = ~seq;  // stands for the checksum
    }
    bool good(std::size_t row) const {
        return rows[row].ota_seq != UINT32_MAX && rows[row].crc == ~rows[row].ota_seq;
    }
};
inline State state{};
}  // namespace sdk_ota_stub
inline const esp_partition_t* esp_partition_find_first(esp_partition_type_t type,
                                                       esp_partition_subtype_t subtype,
                                                       const char*) {
    auto& s = sdk_ota_stub::state;
    for (const auto& p : s.places)
        if (s.two && p.type == type && p.subtype == subtype) return &p;
    return nullptr;
}
inline esp_err_t esp_partition_read(const esp_partition_t* p, std::size_t at, void* out,
                                    std::size_t n) {
    auto& s = sdk_ota_stub::state;
    if (p != &s.places[2] || at % 4096 || at / 4096 > 1 || n > sizeof s.rows[0] || s.fails)
        return ESP_ERR_INVALID_STATE;
    std::memcpy(out, &s.rows[at / 4096], n);
    return ESP_OK;
}
// As flash does: bits are only cleared.
inline esp_err_t esp_partition_write(const esp_partition_t* p, std::size_t at, const void* in,
                                     std::size_t n) {
    auto& s = sdk_ota_stub::state;
    if (p != &s.places[2] || at % 4096 || at / 4096 > 1 || n > sizeof s.rows[0] || s.fails)
        return ESP_ERR_INVALID_STATE;
    auto* to = reinterpret_cast<unsigned char*>(&s.rows[at / 4096]);
    for (std::size_t i = 0; i < n; ++i)
        to[i] = static_cast<unsigned char>(to[i] & static_cast<const unsigned char*>(in)[i]);
    ++s.writes;
    return ESP_OK;
}
inline esp_err_t esp_partition_erase_range(const esp_partition_t* p, std::size_t at,
                                           std::size_t n) {
    auto& s = sdk_ota_stub::state;
    if (p != &s.places[2] || at % 4096 || n != 4096 || at / 4096 > 1) return ESP_ERR_INVALID_STATE;
    s.blank(at / 4096);
    ++s.erases;
    return ESP_OK;
}
