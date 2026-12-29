#pragma once
#include "meshtastic.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::mesh {

// Board radio driver boundary (LR1121 on the Pager; simulated in host tests).
class LoRaRadio {
public:
    struct Frame {
        std::array<std::uint8_t, meshtastic::max_frame> data{};
        std::size_t size{};
        std::int16_t rssi_dbm{};
        std::int8_t snr_db{};
    };
    enum class Event : std::uint8_t { none, tx_done, tx_failed, received, fault };
    // Standby, apply these parameters and receive continuously.
    virtual bool configure(const meshtastic::LoRaParams& p) noexcept = 0;
    // Starts one transmission; the radio returns to receive afterwards.
    virtual bool transmit(const std::uint8_t* data, std::size_t size) noexcept = 0;
    // True while a frame is being received (preamble or header seen).
    virtual bool channel_busy() noexcept = 0;
    virtual Event poll(Frame& out) noexcept = 0;
    virtual void sleep() noexcept = 0;
    // Highest output power this board allows for the band.
    virtual std::int8_t max_power_dbm(bool wide) const noexcept = 0;
    // Whether the chip can do these settings at all, without asking it
    // (v0.1.250): the pickers refuse what would only end in LORA ERROR.
    virtual bool can(const meshtastic::LoRaParams&) const noexcept { return true; }

protected:
    ~LoRaRadio() = default;
};

}  // namespace meshable::mesh
