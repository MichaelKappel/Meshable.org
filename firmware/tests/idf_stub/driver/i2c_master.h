#pragma once
#include "spi_master.h"
#include <array>
#include <cstring>
#include "../../fake_bq27220.hpp"
struct FakeI2cDevice {
    unsigned writes{}, ignore_at{};
    std::array<std::uint8_t, 256> registers{};
    unsigned calls{}, fail_at{}, change_at{};
    std::uint8_t change_reg{}, change_value{}, last_reg{};
    bool keyboard{}, power_registers{}, board_registers{}, stock_charger{}, gauge_model{};
    std::array<std::uint16_t, 256> power_words{};
    std::array<std::uint8_t, 10> fifo{};
    std::size_t head{}, count{};
    // T-Deck Plus keyboard: {0x01, duty} sets its light (v0.1.245).
    bool deck_keyboard{};
    unsigned light{}, light_commands{};
    FakeBq27220 gauge{};  // used when gauge_model is set; reads then come from gauge.words
    // GT911 touch controller (T-Deck Plus): 16-bit registers 0x8000-0x81FF.
    bool gt911{};
    std::array<std::uint8_t, 512> wide{};
    unsigned gt911_reads{};
    void touch(std::uint16_t raw_x, std::uint16_t raw_y) {
        wide[0x14E] = 0x81;
        wide[0x14F] = 0;
        wide[0x150] = static_cast<std::uint8_t>(raw_x);
        wide[0x151] = static_cast<std::uint8_t>(raw_x >> 8);
        wide[0x152] = static_cast<std::uint8_t>(raw_y);
        wide[0x153] = static_cast<std::uint8_t>(raw_y >> 8);
    }
    void lift() { wide[0x14E] = 0x80; }
    // PCF85063A clock chip (v0.1.253): several registers at once.
    bool clock_chip{};
};
// Charger writes the Pager charge policy may issue (charge_policy.hpp).
inline bool fake_policy_write_allowed(std::uint8_t reg, std::uint8_t value) {
    return (reg == 3 && !(value & 0xe0)) || (reg == 4 && value == 10) ||
           (reg == 6 && (value >> 2) == 23) ||
           (reg == 7 && !(value & 0x30) && (value & 0x88) == 0x88) ||
           (reg == 9 && !(value & 0x8b) && (value & 0x20));
}
using i2c_master_dev_handle_t = FakeI2cDevice*;
namespace sdk_i2c_stub {
inline unsigned calls{};
// Runs before every transfer (tests use it to make a read late).
inline void (*before_transfer)(FakeI2cDevice*) = nullptr;
}  // namespace sdk_i2c_stub
inline esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t dev, const std::uint8_t* tx,
                                             std::size_t txlen, std::uint8_t* rx, std::size_t rxlen,
                                             int timeout) {
    ++sdk_i2c_stub::calls;
    if (sdk_i2c_stub::before_transfer) sdk_i2c_stub::before_transfer(dev);
    if (dev && dev->gt911) {
        if (txlen != 2 || timeout != 20 || !rxlen) return ESP_ERR_INVALID_STATE;
        const unsigned reg = (unsigned(tx[0]) << 8) | tx[1];
        if (reg < 0x8000 || reg + rxlen > 0x8200) return ESP_ERR_INVALID_STATE;
        ++dev->gt911_reads;
        std::memcpy(rx, &dev->wide[reg - 0x8000], rxlen);
        return ESP_OK;
    }
    if (!dev || txlen != 1 || timeout != 20) return ESP_ERR_INVALID_STATE;
    if (dev->clock_chip) {
        ++dev->calls;
        if (dev->calls == dev->fail_at) return ESP_ERR_TIMEOUT;
        if (*tx + rxlen > 18) return ESP_ERR_INVALID_STATE;
        std::memcpy(rx, &dev->registers[*tx], rxlen);
        return ESP_OK;
    }
    if (dev->power_registers) {
        if (rxlen != 1 && rxlen != 2) return ESP_ERR_INVALID_STATE;
        dev->last_reg = *tx;
        ++dev->calls;
        if (dev->calls == dev->fail_at) return ESP_ERR_TIMEOUT;
        const auto value = dev->gauge_model ? dev->gauge.read(*tx) : dev->power_words[*tx];
        rx[0] = static_cast<std::uint8_t>(value);
        if (rxlen == 2) rx[1] = static_cast<std::uint8_t>(value >> 8);
        return ESP_OK;
    }
    if (rxlen != 1 || (!dev->board_registers && *tx >= 8)) return ESP_ERR_INVALID_STATE;
    dev->last_reg = *tx;
    ++dev->calls;
    if (dev->calls == dev->fail_at) return ESP_ERR_TIMEOUT;
    if (dev->calls == dev->change_at) dev->registers[dev->change_reg] = dev->change_value;
    if (dev->keyboard && *tx == 3) {
        *rx = static_cast<std::uint8_t>((dev->registers[3] & 0xf0u) | dev->count);
        return ESP_OK;
    }
    if (dev->keyboard && *tx == 4) {
        *rx = dev->count ? dev->fifo[dev->head++] : 0;
        if (dev->count) --dev->count;
        return ESP_OK;
    }
    *rx = dev->registers[*tx];
    return ESP_OK;
}
inline esp_err_t i2c_master_transmit(i2c_master_dev_handle_t dev, const std::uint8_t* tx,
                                     std::size_t size, int timeout) {
    ++sdk_i2c_stub::calls;
    if (sdk_i2c_stub::before_transfer) sdk_i2c_stub::before_transfer(dev);
    if (dev && dev->gt911) {
        if (!tx || size != 3 || timeout != 20) return ESP_ERR_INVALID_STATE;
        const unsigned reg = (unsigned(tx[0]) << 8) | tx[1];
        if (reg < 0x8000 || reg >= 0x8200) return ESP_ERR_INVALID_STATE;
        ++dev->writes;
        dev->wide[reg - 0x8000] = tx[2];
        return ESP_OK;
    }
    if (dev && dev->deck_keyboard) {
        if (!tx || size != 2 || tx[0] != 0x01 || timeout != 20) return ESP_ERR_INVALID_STATE;
        ++dev->light_commands;
        dev->light = tx[1];
        return ESP_OK;
    }
    if (dev && dev->clock_chip) {
        ++dev->calls;
        if (dev->calls == dev->fail_at) return ESP_ERR_TIMEOUT;
        if (!tx || size < 2 || tx[0] + size - 1 > 18 || timeout != 20) return ESP_ERR_INVALID_STATE;
        ++dev->writes;
        std::memcpy(&dev->registers[tx[0]], tx + 1, size - 1);
        return ESP_OK;
    }
    if (!dev || (!dev->power_registers && !dev->board_registers) || !tx || timeout != 20 ||
        (size != 2 && !(dev->gauge_model && size == 3)))
        return ESP_ERR_INVALID_STATE;
    ++dev->calls;
    if (dev->calls == dev->fail_at) return ESP_ERR_TIMEOUT;
    if (dev->gauge_model) {
        ++dev->writes;
        return dev->gauge.write(tx, size) ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    if (dev->board_registers) {
        ++dev->writes;
        if (dev->calls != dev->ignore_at) dev->registers[tx[0]] = tx[1];
        return ESP_OK;
    }
    if (dev->stock_charger) {
        if (!fake_policy_write_allowed(tx[0], tx[1])) return ESP_ERR_INVALID_STATE;
        ++dev->writes;
        if (dev->calls != dev->ignore_at) dev->power_words[tx[0]] = tx[1];
        return ESP_OK;
    }
    if (dev->writes == 0) {
        if (tx[0] != 3 || tx[1] != (dev->power_words[3] & 15u)) return ESP_ERR_INVALID_STATE;
    } else if (dev->writes != 1 || tx[0] != 4 || tx[1] != 10)
        return ESP_ERR_INVALID_STATE;
    ++dev->writes;
    if (dev->calls != dev->ignore_at) dev->power_words[tx[0]] = tx[1];
    return ESP_OK;
}

// Host-only allocation API double for the real Pager bus initializer.
using gpio_num_t = int;
inline constexpr int I2C_NUM_0 = 0, I2C_CLK_SRC_DEFAULT = 0, I2C_ADDR_BIT_LEN_7 = 0;
struct i2c_master_bus_config_t {
    int i2c_port{}, sda_io_num{}, scl_io_num{}, clk_source{};
    unsigned glitch_ignore_cnt{};
    struct {
        bool enable_internal_pullup{};
    } flags;
};
struct i2c_device_config_t {
    int dev_addr_length{};
    std::uint16_t device_address{};
    std::uint32_t scl_speed_hz{};
};
struct FakeI2cBus {
    std::array<FakeI2cDevice, 7> devices{};
    unsigned missing{};  // devices the bus never got
};
using i2c_master_bus_handle_t = FakeI2cBus*;
namespace sdk_i2c_alloc_stub {
inline FakeI2cBus bus;
inline i2c_master_bus_config_t config;
inline std::array<i2c_device_config_t, 7> configs{};
inline std::array<i2c_master_dev_handle_t, 7> removed{};
inline unsigned calls{}, additions{}, removals{}, fail_at{};
inline void (*during_call)(){};
inline void (*on_add)(FakeI2cDevice&, std::uint16_t){};
inline bool step() {
    ++calls;
    if (during_call) during_call();
    return calls != fail_at;
}
inline void reset() {
    bus = {};
    config = {};
    configs = {};
    removed = {};
    calls = additions = removals = fail_at = 0;
    during_call = nullptr;
    on_add = nullptr;
}
}  // namespace sdk_i2c_alloc_stub
inline esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t* cfg,
                                    i2c_master_bus_handle_t* out) {
    using namespace sdk_i2c_alloc_stub;
    config = *cfg;
    if (!step()) return ESP_ERR_TIMEOUT;
    *out = &bus;
    return ESP_OK;
}
inline esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t h,
                                           const i2c_device_config_t* cfg,
                                           i2c_master_dev_handle_t* out) {
    using namespace sdk_i2c_alloc_stub;
    if (h != &bus || additions >= 7 || !step()) return ESP_ERR_TIMEOUT;
    configs[additions] = *cfg;
    *out = &bus.devices[additions++];
    if (on_add) on_add(**out, cfg->device_address);
    return ESP_OK;
}
inline esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t h) {
    using namespace sdk_i2c_alloc_stub;
    if (!h || removals >= 7 || !step()) return ESP_ERR_TIMEOUT;
    removed[removals++] = h;
    return ESP_OK;
}
inline esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t h) {
    using namespace sdk_i2c_alloc_stub;
    return h == &bus && removals == 7 - bus.missing && step() ? ESP_OK : ESP_ERR_TIMEOUT;
}

inline esp_err_t i2c_master_receive(i2c_master_dev_handle_t dev, std::uint8_t* data,
                                    std::size_t size, int timeout) {
    if (!dev || size != 1 || timeout != 20 || dev->fail_at) return ESP_ERR_TIMEOUT;
    *data = dev->registers[0];
    dev->registers[0] = 0;
    return ESP_OK;
}
