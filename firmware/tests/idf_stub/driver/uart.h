#pragma once
// Host stand-in for ESP-IDF's UART driver: tests give it what a receiver on the
// pin says, at the speed it says it.
#include "spi_master.h"
#include <cstdint>
#include <cstring>
#include <string>

enum uart_port_t { UART_NUM_0, UART_NUM_1, UART_NUM_2 };
enum {
    UART_DATA_8_BITS = 3,
    UART_PARITY_DISABLE = 0,
    UART_STOP_BITS_1 = 1,
    UART_HW_FLOWCTRL_DISABLE = 0,
    UART_SCLK_DEFAULT = 4,
    UART_PIN_NO_CHANGE = -1
};
struct uart_config_t {
    int baud_rate{}, data_bits{}, parity{}, stop_bits{}, flow_ctrl{}, rx_flow_ctrl_thresh{},
        source_clk{};
};
namespace uart_stub {
struct Port {
    bool installed{};
    int baud{}, tx{-2}, rx{-2};
    unsigned installs{}, deletes{}, reads{};
    esp_err_t install{ESP_OK}, config{ESP_OK}, pins{ESP_OK};
    int speaks_at{};   // the receiver's speed, 0: silence
    std::string line;  // what it has said and nobody read
};
inline Port port;
}  // namespace uart_stub
inline esp_err_t uart_driver_install(uart_port_t, int rx, int, int, void*, int) {
    auto& p = uart_stub::port;
    if (p.installed || rx <= 128) return ESP_ERR_INVALID_STATE;
    if (p.install != ESP_OK) return p.install;
    p.installed = true;
    ++p.installs;
    return ESP_OK;
}
inline esp_err_t uart_param_config(uart_port_t, const uart_config_t* c) {
    uart_stub::port.baud = c->baud_rate;
    return uart_stub::port.config;
}
inline esp_err_t uart_set_pin(uart_port_t, int tx, int rx, int, int) {
    uart_stub::port.tx = tx;
    uart_stub::port.rx = rx;
    return uart_stub::port.pins;
}
inline esp_err_t uart_driver_delete(uart_port_t) {
    auto& p = uart_stub::port;
    if (!p.installed) return ESP_ERR_INVALID_STATE;
    p.installed = false;
    ++p.deletes;
    return ESP_OK;
}
inline int uart_read_bytes(uart_port_t, void* out, std::uint32_t size, unsigned) {
    auto& p = uart_stub::port;
    ++p.reads;
    if (!p.installed) return -1;
    if (!p.speaks_at || p.baud != p.speaks_at) return 0;
    const auto n = p.line.size() < size ? p.line.size() : size;
    std::memcpy(out, p.line.data(), n);
    p.line.erase(0, n);
    return static_cast<int>(n);
}
