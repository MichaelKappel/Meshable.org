#pragma once
#include "driver/spi_master.h"
#include "bus/spi_gate.hpp"
#include <array>
#include <cstring>
namespace meshable::pager_bus {
// Compile-only candidate for one preconfigured full-duplex SPI device.
// All calls by ONE dispatcher task; static lifetime required while queued.
// No bus/device init, register writes, power control or radio commands here.
// Does not cover SDSPI/FAT or multi-phase display transfers. No bypass allowed.
class IdfSpi {
public:
    enum class Result { rejected, pending, complete, fault };
    IdfSpi() = default;
    IdfSpi(const IdfSpi&) = delete;
    IdfSpi& operator=(const IdfSpi&) = delete;
    static constexpr std::size_t capacity = 512;
    Result start(SpiGate& gate, SpiClient client, spi_device_handle_t handle,
                 const std::uint8_t* bytes, std::size_t size, SpiClock& clock, std::uint64_t budget,
                 std::uint64_t lease = 0,
                 std::optional<std::uint64_t> absolute_deadline = {}) noexcept {
        if (handle_ || !handle || !bytes || !size || size > capacity || client == SpiClient::sd)
            return Result::rejected;
        const auto now = clock.micros();
        if (!now || !known_spi_time(*now)) {
            gate.inhibit();
            return Result::fault;
        }
        if (absolute_deadline) {
            if (!known_spi_time(*absolute_deadline) || *now >= *absolute_deadline) {
                gate.inhibit();
                return Result::fault;
            }
            const auto remaining = *absolute_deadline - *now;
            if (budget > remaining) budget = remaining;
        }
        const auto grant = gate.begin(client, size, capacity, *now, budget, lease);
        if (!grant.id) return Result::rejected;
        std::memcpy(tx_.data(), bytes, size);
        rx_.fill(0);
        transaction_ = {};
        transaction_.length = size * 8;
        transaction_.rxlength = size * 8;
        transaction_.tx_buffer = tx_.data();
        transaction_.rx_buffer = rx_.data();
        gate_ = &gate;
        clock_ = &clock;
        grant_ = grant;
        size_ = size;
        handle_ = handle;
        const auto err = spi_device_queue_trans(handle_, &transaction_, 0);
        const auto after = clock_->micros();
        if (err != ESP_OK) {
            // Conservative lock on any error. No descriptor reuse or new grants;
            // the board owner must verify SDK/device state before reconstruction.
            gate_->complete(grant_, false, after);
            return Result::fault;
        }
        queued_ = true;
        if (!after) {
            gate_->inhibit();
            return Result::fault;
        }
        return gate_->current(grant_, *after) ? Result::pending : Result::fault;
    }
    Result poll(std::uint8_t* out, std::size_t size) noexcept {
        if (!queued_ || !handle_ || !gate_)
            return Result::rejected;  // never poll a descriptor not known accepted
        // A malformed destination is a caller contract fault, not permission
        // to release the bus as healthy. Still drain the exact accepted result.
        const bool destination_valid = out && size == size_;
        if (!destination_valid) gate_->inhibit();
        const auto before = clock_->micros();
        if (before)
            gate_->observe(*before);
        else
            gate_->inhibit();
        spi_transaction_t* returned = nullptr;
        const auto err = spi_device_get_trans_result(handle_, &returned, 0);
        const auto after = clock_->micros();
        if (after)
            gate_->observe(*after);
        else
            gate_->inhibit();
        if (err == ESP_ERR_TIMEOUT) return gate_->faulted() ? Result::fault : Result::pending;
        if (err != ESP_OK || returned != &transaction_) {
            gate_->complete(grant_, false, after);
            return Result::fault;
        }
        const bool valid = gate_->complete(grant_, true, after);
        queued_ = false;
        handle_ = nullptr;
        gate_ = nullptr;
        clock_ = nullptr;
        if (!valid || !destination_valid) return Result::fault;
        std::memcpy(out, rx_.data(), size);
        return Result::complete;
    }
    bool queued() const noexcept { return queued_; }

private:
    bool queued_{};
    spi_device_handle_t handle_{};
    SpiGate* gate_{};
    SpiClock* clock_{};
    SpiGrant grant_{};
    std::size_t size_{};
    spi_transaction_t transaction_{};
    alignas(4) std::array<std::uint8_t, capacity> tx_{}, rx_{};
};
}  // namespace meshable::pager_bus
