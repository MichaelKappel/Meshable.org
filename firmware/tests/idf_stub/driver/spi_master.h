#pragma once
// Test double only; deliberately not a drop-in ESP-IDF SDK.
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
inline constexpr esp_err_t ESP_OK = 0, ESP_ERR_TIMEOUT = 1, ESP_ERR_INVALID_STATE = 2,
                           ESP_ERR_NOT_FOUND = 3, ESP_ERR_INVALID_RESPONSE = 4;
struct spi_transaction_t {
    std::size_t length{}, rxlength{};
    const void* tx_buffer{};
    void* rx_buffer{};
    std::uint32_t override_freq_hz{};
};
struct FakeSpiDevice {
    spi_transaction_t* pending{};
    bool ready{}, wrong_descriptor{};
    esp_err_t queue_error{ESP_OK}, result_error{ESP_OK};
    unsigned queues{}, polls{};
    const std::uint8_t* response{};
    std::size_t response_size{};
};
using spi_device_handle_t = FakeSpiDevice*;
namespace sdk_spi_stub {
inline unsigned queue_calls{}, result_calls{}, polling_calls{};
inline esp_err_t (*polling_hook)(spi_device_handle_t, spi_transaction_t*){};
}  // namespace sdk_spi_stub
inline esp_err_t spi_device_polling_transmit(spi_device_handle_t d, spi_transaction_t* t) {
    ++sdk_spi_stub::polling_calls;
    return sdk_spi_stub::polling_hook ? sdk_spi_stub::polling_hook(d, t) : ESP_ERR_INVALID_STATE;
}
inline esp_err_t spi_device_queue_trans(spi_device_handle_t d, spi_transaction_t* t,
                                        unsigned wait) {
    ++sdk_spi_stub::queue_calls;
    ++d->queues;
    if (wait || d->pending) return ESP_ERR_INVALID_STATE;
    if (d->queue_error != ESP_OK) return d->queue_error;
    d->pending = t;
    return ESP_OK;
}
inline esp_err_t spi_device_get_trans_result(spi_device_handle_t d, spi_transaction_t** t,
                                             unsigned wait) {
    ++sdk_spi_stub::result_calls;
    ++d->polls;
    if (wait || d->result_error != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (!d->pending || !d->ready) return ESP_ERR_TIMEOUT;
    if (d->wrong_descriptor) {
        *t = nullptr;
        return ESP_OK;
    }
    auto* rx = static_cast<std::uint8_t*>(d->pending->rx_buffer);
    auto* tx = static_cast<const std::uint8_t*>(d->pending->tx_buffer);
    for (std::size_t i = 0; i < d->pending->length / 8; ++i)
        rx[i] = d->response && i < d->response_size ? d->response[i]
                                                    : static_cast<std::uint8_t>(tx[i] ^ 0xff);
    *t = d->pending;
    d->pending = nullptr;
    return ESP_OK;
}
struct spi_bus_config_t {
    int mosi_io_num{}, miso_io_num{}, sclk_io_num{}, quadwp_io_num{}, quadhd_io_num{},
        data4_io_num{}, data5_io_num{}, data6_io_num{}, data7_io_num{}, max_transfer_sz{};
};
inline constexpr int SPI_DMA_CH_AUTO = 3;
namespace sdk_bus_stub {
inline unsigned starts{}, frees{};
inline spi_bus_config_t cfg{};
inline esp_err_t start_result = ESP_OK, free_result = ESP_OK;
inline void (*during_start)(){};
}  // namespace sdk_bus_stub
inline esp_err_t spi_bus_initialize(int host, const spi_bus_config_t* cfg, int dma) {
    ++sdk_bus_stub::starts;
    sdk_bus_stub::cfg = *cfg;
    if (sdk_bus_stub::during_start) sdk_bus_stub::during_start();
    return host == 2 && dma == SPI_DMA_CH_AUTO ? sdk_bus_stub::start_result : ESP_ERR_INVALID_STATE;
}
inline esp_err_t spi_bus_free(int host) {
    ++sdk_bus_stub::frees;
    return host == 2 ? sdk_bus_stub::free_result : ESP_ERR_INVALID_STATE;
}

inline constexpr int SPI2_HOST = 2;
struct spi_device_interface_config_t {
    int clock_speed_hz{}, mode{}, spics_io_num{}, queue_size{};
};
namespace sdk_spi_device_stub {
inline FakeSpiDevice panel;
inline unsigned adds{};
inline spi_device_interface_config_t config{};
inline esp_err_t result = ESP_OK;
}  // namespace sdk_spi_device_stub
inline esp_err_t spi_bus_add_device(int host, const spi_device_interface_config_t* cfg,
                                    spi_device_handle_t* out) {
    using namespace sdk_spi_device_stub;
    ++adds;
    config = *cfg;
    if (host != SPI2_HOST || result != ESP_OK) return ESP_ERR_INVALID_STATE;
    *out = &panel;
    return ESP_OK;
}
