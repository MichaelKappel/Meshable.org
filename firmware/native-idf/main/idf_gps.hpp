#pragma once
// The GPS receiver as a source of the time (v0.1.253) and the place
// (v0.1.255). It says once a second what it knows; the device only listens. The
// T-Deck Plus's has power whenever the device has; the Pager's has a switch, and
// is off unless somebody wants to know the place.
#include "driver/uart.h"
#include "idf_time.hpp"

namespace meshable::native_clock {

class IdfGps final : public GpsPort {
public:
    explicit IdfGps(int pin, GpsPower* power = nullptr) noexcept : pin_(pin), power_(power) {}
    bool open(unsigned baud) noexcept override {
        if (power_ && !power_->gps_power(true)) return false;
        // Half a second of its words at the usual speed, for a slow loop.
        if (uart_driver_install(port, 2048, 0, 0, nullptr, 0) != ESP_OK) {
            if (power_) (void)power_->gps_power(false);
            return false;
        }
        uart_config_t c{};
        c.baud_rate = static_cast<int>(baud);
        c.data_bits = UART_DATA_8_BITS;
        c.parity = UART_PARITY_DISABLE;
        c.stop_bits = UART_STOP_BITS_1;
        c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
        c.source_clk = UART_SCLK_DEFAULT;
        if (uart_param_config(port, &c) == ESP_OK &&
            uart_set_pin(port, UART_PIN_NO_CHANGE, pin_, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) ==
                ESP_OK)
            return true;
        close();
        return false;
    }
    void close() noexcept override {
        (void)uart_driver_delete(port);
        if (power_) (void)power_->gps_power(false);
    }
    std::size_t read(char* out, std::size_t size) noexcept override {
        const int n = uart_read_bytes(port, out, static_cast<std::uint32_t>(size), 0);
        return n > 0 ? static_cast<std::size_t>(n) : 0;
    }

private:
    static constexpr auto port = UART_NUM_1;
    int pin_;
    GpsPower* power_;
};

}  // namespace meshable::native_clock
