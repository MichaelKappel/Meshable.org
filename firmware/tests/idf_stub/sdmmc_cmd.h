#pragma once
#include "driver/spi_master.h"
// Test double, not real SDK evidence.
struct sdmmc_card_t {
    struct {
        int slot{17};
    } host;
    struct {
        int mfg_id{1}, oem_id{0x0203};
        char name[8]{'A', 'B', 'C', 'D', 'E'};
        int revision{4}, serial{0x05060708}, date{0x123};
    } cid;
    struct {
        int capacity{100};
        int sector_size{512};
    } csd;
    bool is_mem{true}, is_sdio{}, is_mmc{};
    unsigned reads{};
    esp_err_t result{ESP_OK};
    void (*during_read)(){};
    void (*fill_sector)(std::size_t, void*){};
};
namespace sdk_raw_sd_stub {
inline unsigned calls{};
}
inline esp_err_t sdmmc_read_sectors(sdmmc_card_t* card, void* dst, std::size_t lba,
                                    std::size_t count) {
    ++sdk_raw_sd_stub::calls;
    ++card->reads;
    if (card->during_read) card->during_read();
    if (count != 1 || card->csd.capacity <= 0 ||
        lba >= static_cast<std::size_t>(card->csd.capacity))
        return ESP_ERR_INVALID_STATE;
    if (card->fill_sector)
        card->fill_sector(lba, dst);
    else
        for (unsigned i = 0; i < 512; ++i)
            static_cast<std::uint8_t*>(dst)[i] = static_cast<std::uint8_t>(lba);
    return card->result;
}
namespace sdk_raw_sd_stub {
inline unsigned writes{}, statuses{};
inline esp_err_t write_result = ESP_OK, status_result = ESP_OK;
inline void (*during_write)(){};
inline void (*during_status)(){};
inline std::size_t last_write{};
}  // namespace sdk_raw_sd_stub
inline esp_err_t sdmmc_write_sectors(sdmmc_card_t* card, const void*, std::size_t lba,
                                     std::size_t count) {
    using namespace sdk_raw_sd_stub;
    ++writes;
    last_write = lba;
    if (during_write) during_write();
    if (count != 1 || card->csd.capacity <= 0 ||
        lba >= static_cast<std::size_t>(card->csd.capacity))
        return ESP_ERR_INVALID_STATE;
    return write_result;
}
inline esp_err_t sdmmc_get_status(sdmmc_card_t*) {
    ++sdk_raw_sd_stub::statuses;
    if (sdk_raw_sd_stub::during_status) sdk_raw_sd_stub::during_status();
    return sdk_raw_sd_stub::status_result;
}
