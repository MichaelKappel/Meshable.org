#pragma once
#include <cstdint>
#include <array>
#include <optional>

namespace meshable::pager_gauge {
// BQ27220 standard data commands (TI SLUUBD4A, chapter 2).
// Read-only telemetry. Capacity provisioning is separate (gauge_capacity.hpp).
inline constexpr std::uint8_t battery_status = 0x0a, operation_status = 0x3a;
inline constexpr std::uint8_t voltage = 0x08, current = 0x0c, temperature = 0x06;
inline constexpr std::uint8_t remaining = 0x10, full = 0x12, time_empty = 0x16, time_full = 0x18,
                              soc = 0x2c;
inline constexpr std::uint8_t design_capacity = 0x3c;
// The Pager cell is 1500 mAh; the BQ27220 ROM default is 3000 mAh (SLUUBD4A).
inline constexpr std::uint16_t pager_capacity_mah = 1500;
class WordReader {
public:
    virtual ~WordReader() = default;
    // Host fixtures are continuously prepared by construction. Native ports
    // must override to invalidate staged and cached observations on owner loss.
    virtual bool observation_current() noexcept { return true; }
    // Return exactly two bytes, low then high, from a standard command.
    virtual bool read(std::uint8_t command, std::uint8_t& low, std::uint8_t& high) noexcept = 0;
};
struct Snapshot {
    std::uint16_t millivolts{}, remaining_mah{}, full_mah{}, gauge_deci_kelvin{}, design_mah{};
    std::int32_t milliamps{};
    std::uint8_t percent{};
    std::optional<std::uint16_t> minutes_to_empty, minutes_to_full;
    std::uint16_t status{};
    constexpr bool charge_inhibited() const noexcept { return (status & 0x0100U) != 0; }
    constexpr bool shutdown_requested() const noexcept { return (status & 0x0002U) != 0; }
    constexpr bool overtemperature() const noexcept { return (status & 0x0c00U) != 0; }
    // Only a gauge provisioned for the real cell reports a trustworthy SOC.
    constexpr bool capacity_matches(std::uint16_t cell_mah) const noexcept {
        return design_mah == cell_mah;
    }
};
enum class Error { none, io, not_ready, invalid_value, status_changed, sample_timeout };
struct Reading {
    Error error;
    std::optional<Snapshot> sample;
};
constexpr std::int32_t signed_word(std::uint16_t word) noexcept {
    return word < 0x8000U ? word : static_cast<std::int32_t>(word) - 65536;
}
inline bool word(WordReader& reader, std::uint8_t command, std::uint16_t& out) noexcept {
    std::uint8_t low{}, high{};
    if (!reader.read(command, low, high)) return false;
    out = static_cast<std::uint16_t>(low | (static_cast<unsigned>(high) << 8U));
    return true;
}
constexpr bool ready(std::uint16_t battery, std::uint16_t operation) noexcept {
    // BATTPRES, INITCOMP; reject CFGUPDATE and CALMD.
    return (battery & 0x0008U) && (operation & 0x0020U) && !(operation & 0x0401U);
}
// One standard command per step, no partial sample publication. The caller
// owns serialization and elapsed-time limits. No gauge configuration writes.
class Capture final {
public:
    void reset() noexcept {
        used_ = 0;
        result_.reset();
    }
    bool step(WordReader& reader) noexcept {
        if (result_) return true;
        if (!word(reader, commands_[used_], words_[used_])) return finish(Error::io);
        ++used_;
        if (used_ == 2 && !ready(words_[0], words_[1])) return finish(Error::not_ready);
        if (used_ != commands_.size()) return false;
        if (!ready(words_[11], words_[12])) return finish(Error::not_ready);
        if (words_[0] != words_[11] || words_[1] != words_[12])
            return finish(Error::status_changed);
        Snapshot s{};
        s.millivolts = words_[2];
        s.milliamps = signed_word(words_[3]);
        s.gauge_deci_kelvin = words_[4];
        s.remaining_mah = words_[5];
        s.full_mah = words_[6];
        if (words_[7] > 100 || s.millivolts == 0 || s.millivolts > 6000 ||
            s.gauge_deci_kelvin == 0 || s.gauge_deci_kelvin == 0xffffU || s.full_mah == 0 ||
            s.remaining_mah > s.full_mah)
            return finish(Error::invalid_value);
        s.percent = static_cast<std::uint8_t>(words_[7]);
        s.status = words_[11];
        s.design_mah = words_[10];
        if (words_[8] != 0xffffU) s.minutes_to_empty = words_[8];
        if (words_[9] != 0xffffU) s.minutes_to_full = words_[9];
        result_ = Reading{Error::none, s};
        return true;
    }
    const std::optional<Reading>& result() const noexcept { return result_; }
    static constexpr std::size_t steps = 13;  // one standard command per step
private:
    bool finish(Error error) noexcept {
        result_ = Reading{error, {}};
        return true;
    }
    static constexpr std::array<std::uint8_t, steps> commands_{battery_status,
                                                               operation_status,
                                                               voltage,
                                                               current,
                                                               temperature,
                                                               remaining,
                                                               full,
                                                               soc,
                                                               time_empty,
                                                               time_full,
                                                               design_capacity,
                                                               battery_status,
                                                               operation_status};
    std::array<std::uint16_t, steps> words_{};
    std::size_t used_{};
    std::optional<Reading> result_;
};
// Retained synchronous diagnostic helper; never used by the runtime monitor.
inline Reading read_snapshot(WordReader& reader) noexcept {
    Capture capture;
    while (!capture.step(reader)) {
    }
    return *capture.result();
}
}  // namespace meshable::pager_gauge
