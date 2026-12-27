#pragma once
// The clock chip of the T-LoRa Pager, an NXP PCF85063A (v0.1.253): what its
// registers hold, without the bus. It runs on while the device is off, as long
// as the battery has some charge left.
//
// The chip keeps UTC. Its one free byte says that Meshable set it, and where
// the time came from; a time that other firmware left there is not used, it
// may be local time or a default.
#include "clock.hpp"
#include <array>

namespace meshable::clocks::pcf85063 {

inline constexpr std::uint16_t address = 0x51;
// Control_1 | Control_2 | Offset | RAM_byte | seconds | minutes | hours | days
// | weekdays | months | years. Read in one go: the chip holds the time still
// meanwhile. The top bit of the seconds says that it had stopped.
inline constexpr std::uint8_t control = 0x00, memory = 0x03, seconds = 0x04;
inline constexpr std::size_t register_count = 11;
using Registers = std::array<std::uint8_t, register_count>;
inline constexpr std::uint8_t stopped = 0x20, twelve_hours = 0x02, test_mode = 0x80, was_off = 0x80,
                              ours = 0xa0;

struct Reading {
    Source source{};  // none: nothing to believe in there
    std::uint32_t utc{};
};

namespace detail {
constexpr bool bcd(std::uint8_t v, unsigned max, unsigned& out) noexcept {
    out = (v >> 4) * 10u + (v & 15u);
    return (v & 15u) <= 9 && (v >> 4) <= 9 && out <= max;
}
constexpr std::uint8_t to_bcd(unsigned v) noexcept {
    return static_cast<std::uint8_t>((v / 10 % 10) << 4 | v % 10);
}
}  // namespace detail

inline Reading decode(const Registers& r) noexcept {
    const auto source = static_cast<Source>(r[memory] & 15u);
    if ((r[memory] & 0xf0u) != ours || source == Source::none || source > last_source) return {};
    if (r[control] & (stopped | twelve_hours | test_mode) || r[seconds] & was_off) return {};
    unsigned s{}, m{}, h{}, day{}, month{}, year{};
    if (!detail::bcd(r[4] & 0x7f, 59, s) || !detail::bcd(r[5] & 0x7f, 59, m) ||
        !detail::bcd(r[6] & 0x3f, 23, h) || !detail::bcd(r[7] & 0x3f, 31, day) ||
        !detail::bcd(r[9] & 0x1f, 12, month) || !detail::bcd(r[10], 99, year))
        return {};
    const auto full = static_cast<std::int32_t>(2000 + year);
    if (!real_date(full, month, day)) return {};
    const auto utc = seconds_of(full, month, day, h, m, s);
    if (!plausible(utc)) return {};
    return {source, static_cast<std::uint32_t>(utc)};
}

// The registers for a time, from Control_1 on. Written in two steps: first
// everything with the clock standing still, then Control_1 to let it run.
inline Registers encode(Source source, std::uint32_t utc) noexcept {
    const auto t = moment_of(utc);
    using detail::to_bcd;
    return {stopped,
            0,
            0,
            static_cast<std::uint8_t>(ours | static_cast<std::uint8_t>(source)),
            to_bcd(t.second),
            to_bcd(t.minute),
            to_bcd(t.hour),
            to_bcd(t.date.day),
            static_cast<std::uint8_t>(t.date.weekday),
            to_bcd(t.date.month),
            to_bcd(static_cast<unsigned>(t.date.year % 100))};
}
inline constexpr std::uint8_t running = 0x00;

}  // namespace meshable::clocks::pcf85063
