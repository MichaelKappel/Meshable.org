#pragma once
#include "idf_spi.hpp"
namespace meshable::native_radio {
// No GPIO/rail owner is supplied here. A future reviewed electrical owner must
// report a coherent, serialized snapshot. The continuity epoch must change on
// *any* lost preparation (including a transient loss followed by restoration),
// and must become unknown on event overflow, reset or wrap. It is not a timer.
struct PreparedRadioConditions {
    spi_device_handle_t handle{};
    std::uint64_t generation{}, continuity_epoch{};
    bool continuity_known{}, rails_ready{}, spi_verified{}, nss_per_descriptor{},
        busy_polarity_verified{}, awake_for_inspection{}, exclusive_dispatcher{};
    bool valid(spi_device_handle_t expected, std::uint64_t gen) const noexcept {
        return expected && handle == expected && gen && generation == gen && continuity_epoch &&
               continuity_known && rails_ready && spi_verified && nss_per_descriptor &&
               busy_polarity_verified && awake_for_inspection && exclusive_dispatcher;
    }
};
class PreparedRadioOwner {
public:
    virtual ~PreparedRadioOwner() = default;
    virtual PreparedRadioConditions snapshot() noexcept = 0;
    virtual std::optional<bool> busy() noexcept = 0;
};
struct StatusErrors {
    std::uint8_t stat1{}, stat2{};
    std::uint32_t irq{};
    std::uint16_t errors{};
};
struct Version {
    std::uint8_t hardware{}, type{};
    std::uint16_t firmware{};
};
// One-shot, read-only GetVersion candidate, not the SWDR001 synchronous HAL.
// One dispatcher, static lifetime through any outstanding descriptor. No
// reset/wake/configuration/TX, retries, or RF authorization. No spinning.
class IdfLr1121Probe {
public:
    enum class State {
        detached,
        ready,
        wait_command,
        command,
        wait_response,
        response,
        complete,
        incompatible,
        fault,
        wait_status,
        status,
        wait_errors,
        errors,
        wait_error_response,
        error_response,
        retired
    };
    IdfLr1121Probe() = default;
    IdfLr1121Probe(PreparedRadioOwner& owner, spi_device_handle_t handle, pager_bus::SpiGate& gate,
                   pager_bus::SpiClock& clock, std::uint64_t generation) noexcept
        : owner_(&owner),
          handle_(handle),
          gate_(&gate),
          clock_(&clock),
          generation_(generation),
          state_(State::ready) {}
    IdfLr1121Probe(const IdfLr1121Probe&) = delete;
    IdfLr1121Probe& operator=(const IdfLr1121Probe&) = delete;
    State state() const noexcept { return state_; }
    std::optional<Version> version() const noexcept {
        return state_ == State::complete ? version_ : std::nullopt;
    }
    std::optional<StatusErrors> status_errors() const noexcept {
        return state_ == State::complete ? diagnostic_ : std::nullopt;
    }
    bool queued() const noexcept { return spi_.queued(); }
    bool start(std::uint64_t budget) noexcept {
        if (state_ != State::ready || !handle_ || !generation_ || !budget) return false;
        const auto now = clock_->micros();
        if (!now || !pager_bus::known_spi_time(*now)) {
            fail();
            return false;
        }
        if (!pager_bus::representable_spi_deadline(*now, budget)) return false;
        const auto evidence = owner_->snapshot();
        if (!evidence.valid(handle_, generation_)) return false;
        lease_ = gate_->reserve_radio();
        if (!lease_) return false;
        epoch_ = evidence.continuity_epoch;
        deadline_ = *now + budget;
        last_ = *now;
        state_ = State::wait_command;
        if (!checked()) return false;
        return true;
    }
    // Explicit second one-shot inspection, only after successful identification.
    // No clear-status, clear-errors, IRQ clearing, reset, wake or RF command.
    bool start_diagnostics(std::uint64_t budget) noexcept {
        if (state_ != State::complete || !version_ || diagnostic_attempted_ || !budget)
            return false;
        if (!idle_current()) return false;
        const auto now = clock_->micros();
        if (!now || !pager_bus::known_spi_time(*now) || *now < last_) {
            fail();
            return false;
        }
        if (!pager_bus::representable_spi_deadline(*now, budget)) return false;
        lease_ = gate_->reserve_radio();
        if (!lease_) return false;
        diagnostic_attempted_ = true;
        deadline_ = *now + budget;
        last_ = *now;
        state_ = State::wait_status;
        return checked().has_value();
    }
    // Explicit lifecycle retirement. An idle, current graph can retire without
    // touching the bus. An interrupted operation is uncertain, never a clean
    // cancellation. Keep the object and prepared SDK handle alive until drain
    // and separately reviewed board recovery. Neither path restarts the probe.
    bool retire() noexcept {
        if (state_ == State::retired) return true;
        if (state_ == State::detached) {
            state_ = State::retired;
            return true;
        }
        if (state_ == State::fault || lease_ || spi_.queued()) {
            fail();
            return false;
        }
        if (!idle_current()) return false;
        version_.reset();
        diagnostic_.reset();
        state_ = State::retired;
        return true;
    }
    // At most one BUSY observation and one SDK queue/result action per step.
    State step() noexcept {
        if (state_ == State::fault) {
            drain();
            return state_;
        }
        // Observations are historical, not electrical authorization. Revoke
        // their availability on a serviced owner/clock/bus fault even after
        // the original operation released its reservation.
        if (state_ == State::complete || state_ == State::incompatible) {
            (void)idle_current();
            return state_;
        }
        if (state_ == State::wait_status || state_ == State::status ||
            state_ == State::wait_errors || state_ == State::errors ||
            state_ == State::wait_error_response || state_ == State::error_response)
            return step_diagnostics();
        if (state_ != State::wait_command && state_ != State::command &&
            state_ != State::wait_response && state_ != State::response)
            return state_;
        auto now = checked();
        if (!now) {
            drain();
            return state_;
        }
        if (state_ == State::wait_command || state_ == State::wait_response) {
            const auto busy = owner_->busy();
            now = checked();
            if (!now || !busy) {
                fail();
                return state_;
            }
            if (*busy) return state_;
            if (*now == deadline_) {
                fail();
                return state_;
            }  // no positive transfer budget
            const bool command = state_ == State::wait_command;
            const std::uint8_t request[]{0x01, 0x01};
            const std::uint8_t nops[5]{};
            // Transport clamps its own grant to the original absolute deadline.
            const auto result =
                spi_.start(*gate_, pager_bus::SpiClient::radio, handle_, command ? request : nops,
                           command ? sizeof(request) : sizeof(nops), *clock_, deadline_ - *now,
                           lease_, deadline_);
            if (result != pager_bus::IdfSpi::Result::pending || !checked()) {
                fail();
                return state_;
            }
            state_ = command ? State::command : State::response;
            return state_;
        }
        const bool command = state_ == State::command;
        const auto result = spi_.poll(rx_.data(), command ? 2 : 5);
        if (!checked() || result == pager_bus::IdfSpi::Result::fault ||
            result == pager_bus::IdfSpi::Result::rejected) {
            fail();
            return state_;
        }
        if (result == pager_bus::IdfSpi::Result::pending) return state_;
        if (command) {
            state_ = State::wait_response;
            return state_;
        }
        // First byte is discarded per Semtech read HAL contract. Observed
        // version is not firmware approval; only LR1121 type is admitted.
        const Version observed{
            rx_[1], rx_[2],
            static_cast<std::uint16_t>((static_cast<unsigned>(rx_[3]) << 8) | rx_[4])};
        if (!gate_->release_radio(lease_)) {
            fail();
            return state_;
        }
        lease_ = 0;
        if (observed.type != 3) {
            state_ = State::incompatible;
            return state_;
        }
        version_ = observed;
        state_ = State::complete;
        return state_;
    }

private:
    bool owner_current() noexcept {
        const auto evidence = owner_->snapshot();
        return evidence.valid(handle_, generation_) &&
               (!epoch_ || evidence.continuity_epoch == epoch_);
    }
    bool idle_current() noexcept {
        const auto before = clock_->micros();
        if (!handle_ || !generation_ || !before || *before < last_ || !gate_->observe(*before) ||
            !owner_current()) {
            fail();
            return false;
        }
        const auto after = clock_->micros();
        if (!after || *after < *before || !gate_->observe(*after)) {
            fail();
            return false;
        }
        last_ = *after;
        return true;
    }
    State step_diagnostics() noexcept {
        auto now = checked();
        if (!now) {
            drain();
            return state_;
        }
        if (state_ == State::wait_status || state_ == State::wait_errors ||
            state_ == State::wait_error_response) {
            const auto busy = owner_->busy();
            now = checked();
            if (!now || !busy) {
                fail();
                return state_;
            }
            if (*busy) return state_;
            if (*now == deadline_) {
                fail();
                return state_;
            }
            const std::uint8_t nops[6]{}, request[]{0x01, 0x0d};
            const bool command = state_ == State::wait_errors;
            const std::size_t length = state_ == State::wait_status ? 6 : (command ? 2 : 3);
            const auto result =
                spi_.start(*gate_, pager_bus::SpiClient::radio, handle_, command ? request : nops,
                           length, *clock_, deadline_ - *now, lease_, deadline_);
            if (result != pager_bus::IdfSpi::Result::pending || !checked()) {
                fail();
                return state_;
            }
            state_ = state_ == State::wait_status
                         ? State::status
                         : (command ? State::errors : State::error_response);
            return state_;
        }
        const std::size_t length = state_ == State::status ? 6 : (state_ == State::errors ? 2 : 3);
        const auto result = spi_.poll(rx_.data(), length);
        if (!checked() || result == pager_bus::IdfSpi::Result::fault ||
            result == pager_bus::IdfSpi::Result::rejected) {
            fail();
            return state_;
        }
        if (result == pager_bus::IdfSpi::Result::pending) return state_;
        if (state_ == State::status) {
            staged_ = {rx_[0], rx_[1],
                       (static_cast<std::uint32_t>(rx_[2]) << 24) |
                           (static_cast<std::uint32_t>(rx_[3]) << 16) |
                           (static_cast<std::uint32_t>(rx_[4]) << 8) | rx_[5],
                       0};
            state_ = State::wait_errors;
            return state_;
        }
        if (state_ == State::errors) {
            state_ = State::wait_error_response;
            return state_;
        }
        staged_.errors = static_cast<std::uint16_t>((static_cast<unsigned>(rx_[1]) << 8) | rx_[2]);
        if (!gate_->release_radio(lease_)) {
            fail();
            return state_;
        }
        lease_ = 0;
        diagnostic_ = staged_;
        state_ = State::complete;
        return state_;
    }
    void fail() noexcept {
        if (gate_) gate_->inhibit();
        state_ = State::fault;
        version_.reset();
        diagnostic_.reset();
    }
    std::optional<std::uint64_t> checked() noexcept {
        // Ownership check is bracketed by time observations to avoid admitting
        // a slow owner callback as a fresh grant.
        const auto before = clock_->micros();
        if (!before || *before < last_ || *before > deadline_ ||
            !gate_->radio_current(lease_, *before) || !owner_current()) {
            fail();
            return {};
        }
        const auto after = clock_->micros();
        if (!after || *after < *before || *after > deadline_ ||
            !gate_->radio_current(lease_, *after)) {
            fail();
            return {};
        }
        last_ = *after;
        return after;
    }
    void drain() noexcept {
        if (spi_.queued())
            (void)spi_.poll(rx_.data(), rx_.size());  // gate is faulted; no publication
    }
    PreparedRadioOwner* owner_{};
    spi_device_handle_t handle_{};
    pager_bus::SpiGate* gate_{};
    pager_bus::SpiClock* clock_{};
    std::uint64_t generation_{}, epoch_{}, lease_{}, deadline_{}, last_{};
    State state_{State::detached};
    pager_bus::IdfSpi spi_{};
    std::array<std::uint8_t, 6> rx_{};
    std::optional<Version> version_{};
    bool diagnostic_attempted_{};
    StatusErrors staged_{};
    std::optional<StatusErrors> diagnostic_{};
};
}  // namespace meshable::native_radio
