#pragma once
#include "gpio.h"
#include "i2c_master.h"
#include <cstdint>
#include <vector>
// I2S transmitter as ESP-IDF 5.5's esp_driver_i2s behaves: a ring of DMA
// pieces that a test empties with play(); a write without a wait takes what
// fits and reports a timeout for the rest.
#define I2S_NUM_0 0
#define I2S_ROLE_MASTER 0
#define I2S_CLK_SRC_DEFAULT 0
#define I2S_MCLK_MULTIPLE_256 256
#define I2S_DATA_BIT_WIDTH_16BIT 16
#define I2S_SLOT_BIT_WIDTH_AUTO 0
#define I2S_SLOT_MODE_MONO 1
#define I2S_STD_SLOT_BOTH 3
#define I2S_GPIO_UNUSED (-1)
struct i2s_chan_config_t {
    int id{}, role{};
    std::uint32_t dma_desc_num{}, dma_frame_num{};
    bool auto_clear_after_cb{};
};
struct i2s_std_config_t {
    struct {
        std::uint32_t sample_rate_hz{};
        int clk_src{}, mclk_multiple{};
    } clk_cfg;
    struct {
        int data_bit_width{}, slot_bit_width{}, slot_mode{}, slot_mask{};
        std::uint32_t ws_width{};
        bool bit_shift{}, left_align{};
    } slot_cfg;
    struct {
        gpio_num_t mclk{}, bclk{}, ws{}, dout{}, din{};
    } gpio_cfg;
};
struct FakeI2sChannel {};
using i2s_chan_handle_t = FakeI2sChannel*;
namespace sdk_i2s_stub {
inline FakeI2sChannel channel;
inline i2s_chan_config_t made{};
inline i2s_std_config_t config{};
inline bool exists{}, ready{}, enabled{};
inline unsigned opened{}, calls{}, fail_at{};
inline std::vector<std::int16_t> ring{}, heard{};  // waiting, and played
inline bool ok() {
    return ++calls != fail_at;
}
inline void reset() {
    made = {};
    config = {};
    exists = ready = enabled = false;
    opened = calls = fail_at = 0;
    heard.clear();
    ring.clear();
}
// Time passes: up to `n` samples go out; the rest of the time is silence.
inline void play(std::size_t n) {
    if (!enabled) return;
    const auto k = n < ring.size() ? n : ring.size();
    heard.insert(heard.end(), ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(k));
    ring.erase(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(k));
}
}  // namespace sdk_i2s_stub
inline esp_err_t i2s_new_channel(const i2s_chan_config_t* c, i2s_chan_handle_t* tx,
                                 i2s_chan_handle_t* rx) {
    using namespace sdk_i2s_stub;
    if (exists || !tx || rx || !ok()) return ESP_ERR_INVALID_STATE;
    made = *c;
    exists = true;
    *tx = &channel;
    return ESP_OK;
}
inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t* c) {
    using namespace sdk_i2s_stub;
    if (h != &channel || !exists || enabled || !ok()) return ESP_ERR_INVALID_STATE;
    config = *c;
    ready = true;
    return ESP_OK;
}
inline esp_err_t i2s_channel_enable(i2s_chan_handle_t h) {
    using namespace sdk_i2s_stub;
    if (h != &channel || !ready || enabled || !ok()) return ESP_ERR_INVALID_STATE;
    enabled = true;
    ++opened;
    return ESP_OK;
}
inline esp_err_t i2s_channel_disable(i2s_chan_handle_t h) {
    using namespace sdk_i2s_stub;
    if (h != &channel || !enabled || !ok()) return ESP_ERR_INVALID_STATE;
    enabled = false;
    ring.clear();
    return ESP_OK;
}
inline esp_err_t i2s_del_channel(i2s_chan_handle_t h) {
    using namespace sdk_i2s_stub;
    if (h != &channel || !exists || enabled || !ok()) return ESP_ERR_INVALID_STATE;
    exists = ready = false;
    return ESP_OK;
}
inline esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void* src, std::size_t size,
                                   std::size_t* written, std::uint32_t timeout_ms) {
    using namespace sdk_i2s_stub;
    if (h != &channel || !enabled || timeout_ms || size % 2 || !ok()) return ESP_ERR_INVALID_STATE;
    const auto* pcm = static_cast<const std::int16_t*>(src);
    const std::size_t room = made.dma_desc_num * made.dma_frame_num - ring.size(), n = size / 2;
    const auto k = n < room ? n : room;
    ring.insert(ring.end(), pcm, pcm + k);
    *written = k * 2;
    return k == n ? ESP_OK : ESP_ERR_TIMEOUT;
}
