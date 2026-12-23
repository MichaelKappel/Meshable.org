#pragma once
#include "../sdmmc_cmd.h"
#include <array>
#include <cstring>
// Minimal API-shape double, never evidence of target compilation.
using sdspi_dev_handle_t = int;
using gpio_num_t = int;
inline constexpr int SDSPI_SLOT_NO_CD = -1, SDSPI_SLOT_NO_WP = -1, SDSPI_SLOT_NO_INT = -1;
struct sdspi_device_config_t {
    int host_id{}, gpio_cs{}, gpio_cd{}, gpio_wp{}, gpio_int{};
};
struct sdmmc_host_t {
    int slot{}, max_freq_khz{}, command_timeout_ms{};
    std::size_t unaligned_multi_block_rw_max_chunk_size{};
};
#define SDSPI_DEVICE_CONFIG_DEFAULT() \
    { 2, 13, -1, -1, -1 }
#define SDSPI_HOST_DEFAULT() \
    { 2, 20000, 0, 16 }
struct sdmmc_command_t {
    std::uint32_t opcode{}, arg{}, response[4]{};
    void* data{};
    std::size_t datalen{}, buflen{}, blklen{};
    int flags{};
    esp_err_t error{};
    std::uint32_t timeout_ms{};
};
inline constexpr int SCF_CMD_ADTC = 0x10, SCF_CMD_READ = 0x40;
namespace sdk_sd_stub {
inline unsigned attaches{}, inits{}, removes{};
inline esp_err_t attach_result = ESP_OK, init_result = ESP_OK, remove_result = ESP_OK;
inline sdspi_device_config_t config{};
inline sdmmc_host_t host{};
inline sdmmc_card_t next_card{};
inline void (*during_init)(){};
inline void (*during_cid)(){};
inline std::array<std::uint8_t, 16> wire_cid{1, 2, 3, 'A', 'B', 'C', 'D',  'E',
                                             4, 5, 6, 7,   8,   1,   0x23, 1};
inline unsigned cid_reads{};
inline esp_err_t cid_result = ESP_OK, cid_error = ESP_OK;
inline std::uint32_t cid_r1{};
}  // namespace sdk_sd_stub
inline esp_err_t sdspi_host_init_device(const sdspi_device_config_t* config,
                                        sdspi_dev_handle_t* handle) {
    ++sdk_sd_stub::attaches;
    sdk_sd_stub::config = *config;
    *handle = 17;
    return sdk_sd_stub::attach_result;
}
inline esp_err_t sdmmc_card_init(const sdmmc_host_t* host, sdmmc_card_t* card) {
    ++sdk_sd_stub::inits;
    sdk_sd_stub::host = *host;
    *card = sdk_sd_stub::next_card;
    if (sdk_sd_stub::during_init) sdk_sd_stub::during_init();
    return sdk_sd_stub::init_result;
}
inline esp_err_t sdspi_host_remove_device(sdspi_dev_handle_t handle) {
    ++sdk_sd_stub::removes;
    return handle == 17 ? sdk_sd_stub::remove_result : ESP_ERR_INVALID_STATE;
}

inline esp_err_t sdspi_host_do_transaction(sdspi_dev_handle_t handle, sdmmc_command_t* cmd) {
    using namespace sdk_sd_stub;
    ++cid_reads;
    if (handle != 17 || cmd->opcode != 10 || cmd->arg != 0 ||
        cmd->flags != (SCF_CMD_ADTC | SCF_CMD_READ) || cmd->datalen != 16 || cmd->buflen != 16 ||
        cmd->blklen != 16 || cmd->timeout_ms != 500)
        return ESP_ERR_INVALID_STATE;
    std::memcpy(cmd->data, wire_cid.data(), 16);
    cmd->response[0] = cid_r1;
    cmd->error = cid_error;
    if (during_cid) during_cid();
    return cid_result;
}
namespace sdk_sd_stub {
inline unsigned host_starts{}, host_stops{};
inline esp_err_t host_start_result = ESP_OK, host_stop_result = ESP_OK;
}  // namespace sdk_sd_stub
inline esp_err_t sdspi_host_init() {
    ++sdk_sd_stub::host_starts;
    return sdk_sd_stub::host_start_result;
}
inline esp_err_t sdspi_host_deinit() {
    ++sdk_sd_stub::host_stops;
    return sdk_sd_stub::host_stop_result;
}
