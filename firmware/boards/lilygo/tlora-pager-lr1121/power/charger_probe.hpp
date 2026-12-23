#pragma once
#include <cstdint>
#include <optional>

namespace meshable::pager_power {
// BQ25896-specific prototype; not connected to the Arduino sketch or physical I2C.
// TI SLUSC76C sections 9.4.4, 9.4.5, 9.4.21; see durable safety design.
inline constexpr std::uint8_t identity_register = 0x14;
inline constexpr std::uint8_t control_register = 0x03;
inline constexpr std::uint8_t current_register = 0x04;
inline constexpr unsigned current_step_ma = 64;
inline constexpr unsigned candidate_limit_ma = 640;
inline constexpr unsigned board_ceiling_ma = 750;
inline constexpr std::uint8_t candidate_code = candidate_limit_ma / current_step_ma;
static_assert(candidate_limit_ma % current_step_ma == 0);
static_assert(candidate_limit_ma * 105U < board_ceiling_ma * 100U);

class RegisterIo {
public:
    virtual ~RegisterIo() = default;
    // Host fixtures are continuously prepared by construction. Native ports
    // must override to invalidate staged and cached observations on owner loss.
    virtual bool observation_current() noexcept { return true; }
    virtual bool read(std::uint8_t reg, std::uint8_t& value) noexcept = 0;
    virtual bool write(std::uint8_t reg, std::uint8_t value) noexcept = 0;
};

enum class Result {
    observed_inhibited,
    io_error,
    unexpected_identity,
    control_mismatch,
    current_mismatch,
    sample_timeout
};

// Match documented PN=000 and DEV_REV=10, reject reset in progress.
// Not a board/SKU attestation. ICO status and TS profile are not identity bits.
constexpr bool expected_identity(std::uint8_t value) noexcept {
    return (value & 0xbbU) == 0x02U;
}

// A successful result is only a register observation at that instant, never
// permission to boot, enable charge, or enable any other peripheral.
class Inspection final {
public:
    void reset() noexcept {
        stage_ = 0;
        result_.reset();
    }
    bool step(RegisterIo& io) noexcept {
        if (result_) return true;
        std::uint8_t value{};
        const auto reg = stage_ == 0   ? identity_register
                         : stage_ == 1 ? control_register
                                       : current_register;
        if (!io.read(reg, value)) return finish(Result::io_error);
        if (stage_ == 0 && !expected_identity(value)) return finish(Result::unexpected_identity);
        if (stage_ == 1 && (value & 0xf0U) != 0) return finish(Result::control_mismatch);
        if (stage_ == 2)
            return finish(value == candidate_code ? Result::observed_inhibited
                                                  : Result::current_mismatch);
        ++stage_;
        return false;
    }
    const std::optional<Result>& result() const noexcept { return result_; }

private:
    bool finish(Result result) noexcept {
        result_ = result;
        return true;
    }
    unsigned stage_{};
    std::optional<Result> result_;
};
inline Result inspect(RegisterIo& io) noexcept {
    Inspection inspection;
    while (!inspection.step(io)) {
    }
    return *inspection.result();
}

// Host-testable candidate sequence. Disable battery load, boost and charging;
// avoid triggering WD_RST, preserve low nibble. Do not enable charging.
// No guessed I2C pins, watchdog policy, or physical transport supplied.
inline Result prepare_inhibited(RegisterIo& io) noexcept {
    std::uint8_t value{};
    if (!io.read(identity_register, value)) return Result::io_error;
    if (!expected_identity(value)) return Result::unexpected_identity;
    if (!io.read(control_register, value)) return Result::io_error;
    const auto control = static_cast<std::uint8_t>(value & 0x0fU);
    if (!io.write(control_register, control)) return Result::io_error;
    if (!io.read(control_register, value)) return Result::io_error;
    if (value != control) return Result::control_mismatch;
    // ICHG=10 (640 mA), EN_PUMPX=0. Charging must remain disabled.
    if (!io.write(current_register, candidate_code)) return Result::io_error;
    return inspect(io);
}
}  // namespace meshable::pager_power
