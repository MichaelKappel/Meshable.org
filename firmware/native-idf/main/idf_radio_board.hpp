#pragma once
// What a LoRa radio driver needs from the board that owns the shared SPI bus.
#include "driver/spi_master.h"

namespace meshable::native_radio {

class RadioBoard {
public:
    virtual bool radio_ready() noexcept = 0;         // board running, bus healthy
    virtual bool radio_power(bool on) noexcept = 0;  // radio supply rail (true when always powered)
    virtual spi_device_handle_t radio_spi() noexcept = 0;

protected:
    ~RadioBoard() = default;
};

}  // namespace meshable::native_radio
