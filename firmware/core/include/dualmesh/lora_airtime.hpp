#pragma once
#include <cstdint>
#include <optional>
namespace dualmesh {
// Model only: Semtech SX1276/77/78/79 Rev 7 (May 2020), p31.
// Restrict to SF7–12; newer SF5/6 modes require their own verified formula.
// PHY bytes, not application bytes. Round up to integer microseconds.
struct LoRaAirtimeInput {
    std::uint16_t phy_bytes{}, preamble_symbols{};
    std::uint32_t bandwidth_hz{};
    std::uint8_t spreading_factor{}, coding_rate_index{};  // 1=4/5 ... 4=4/8
    bool implicit_header{}, payload_crc{}, low_data_rate_optimization{};
};
inline std::optional<std::uint64_t> model_lora_airtime_us(LoRaAirtimeInput p) noexcept {
    if (!p.phy_bytes || p.phy_bytes > 255 || p.preamble_symbols < 6 || !p.bandwidth_hz ||
        p.bandwidth_hz > 1000000 || p.spreading_factor < 7 || p.spreading_factor > 12 ||
        p.coding_rate_index < 1 || p.coding_rate_index > 4)
        return std::nullopt;
    const auto sf = static_cast<int>(p.spreading_factor);
    const std::uint64_t chips = std::uint64_t{1} << sf;
    // Datasheet requires DE for symbol durations exceeding 16 ms.
    if (chips * 1000 > std::uint64_t{16} * p.bandwidth_hz && !p.low_data_rate_optimization)
        return std::nullopt;
    const int numerator =
        8 * p.phy_bytes - 4 * sf + 28 + (p.payload_crc ? 16 : 0) - (p.implicit_header ? 20 : 0);
    const int denominator = 4 * (sf - (p.low_data_rate_optimization ? 2 : 0));
    const int groups = numerator > 0 ? (numerator + denominator - 1) / denominator : 0;
    const std::uint64_t quarter_symbols =
        4 * (std::uint64_t{p.preamble_symbols} + 8 + groups * (p.coding_rate_index + 4)) + 17;
    // Bounds above ensure product < 2^64; ceil by quotient/remainder.
    const auto n = quarter_symbols * chips * 1000000;
    const auto d = std::uint64_t{4} * p.bandwidth_hz;
    return n / d + (n % d != 0);
}
}  // namespace dualmesh
