#pragma once
// Off for good (v0.1.267): the BQ25896 takes the battery away from everything
// behind it ("ship mode"), which is the only way the Pager can be off. About
// 26 uA remain. POWER held for a second, or the cable, brings it back.
//
// Only the user's own "Turn off" comes here; nothing switches off by itself.
// Values: TI SLUSC76C 9.5 (REG09) and LilyGoLib LilyGo_LoRa_Pager::shutdown().
#include "bq25896.hpp"
#include "charger_probe.hpp"

#include <cstdint>

namespace meshable::pager_power {

inline constexpr std::uint8_t ship_register = 0x09;
inline constexpr std::uint8_t battery_off_bit = 0x20;  // BATFET_DIS
// What the order must not carry along: a forced measurement, the 10 s delay and
// the two pulses that ask an adapter for another voltage.
inline constexpr std::uint8_t ship_clear_mask = 0x8b;

constexpr std::uint8_t ship_value(std::uint8_t observed) noexcept {
    return static_cast<std::uint8_t>((observed & ~ship_clear_mask) | battery_off_bit);
}
constexpr bool permitted_ship_write(std::uint8_t reg, std::uint8_t value) noexcept {
    return reg == ship_register && (value & ship_clear_mask) == 0 && (value & battery_off_bit);
}

enum class Cut : std::uint8_t {
    ordered,   // the supply goes away any moment
    cable,     // it cannot be off while the cable feeds it; it goes on charging
    no_answer  // wrong chip, or the bus does not work
};

inline Cut cut_battery(RegisterIo& io) noexcept {
    std::uint8_t value{};
    const auto read = [&](std::uint8_t reg) {
        return io.observation_current() && io.read(reg, value) && io.observation_current();
    };
    if (!read(identity_register) || !expected_identity(value) || !read(status_register))
        return Cut::no_answer;
    if (decode_input(value) != Input::none) return Cut::cable;
    if (!read(ship_register) || !io.write(ship_register, ship_value(value))) return Cut::no_answer;
    return Cut::ordered;
}

}  // namespace meshable::pager_power
