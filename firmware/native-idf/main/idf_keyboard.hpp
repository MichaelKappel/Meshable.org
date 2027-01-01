#pragma once
#include "idf_prepared_i2c.hpp"
#include "input/key_events.hpp"
#include <array>
#include <optional>
namespace meshable::native_input {
// Detached TCA8418 poller. Single serialized owner, synchronous I2C handle
// (no asynchronous callbacks), verified configuration/map, clean initial FIFO
// and independently verified all-released state required. No GPIO/rail/reset
// or register-data writes. Reading KEY_EVENT_A consumes an event. Not an IRQ
// handler; K_INT is deliberately not acknowledged. Use a separate bounded
// input worker, not the mandatory RF/audio service path.
class IdfKeyboard final {
public:
    bool released() const noexcept { return initialized_ && held_ == 0; }
    enum class Result { detached, pending, idle, delivered, fault };
    IdfKeyboard() = default;
    IdfKeyboard(const IdfKeyboard&) = delete;
    IdfKeyboard& operator=(const IdfKeyboard&) = delete;
    bool attach(pager_bus::PreparedI2cOwner& owner, i2c_master_dev_handle_t handle,
                pager_input::Events& events, bool verified_all_released) noexcept {
        if (state_ != State::detached || !verified_all_released || events.fault() ||
            !session_.bind(owner, handle))
            return false;
        handle_ = handle;
        events_ = &events;
        state_ = State::config;
        revision_ = events.revision();
        return true;
    }
    // Power/reset, lost ownership or bus uncertainty must invalidate this
    // instance. Reconstruct only after reviewed physical recovery; no replay.
    // A fault with the bus still current (a late read, a wheel turn during a
    // batch, an uncertain edge) can instead be re-synchronised: resync().
    void invalidate() noexcept {
        if (state_ != State::detached && state_ != State::fault) {
            state_ = State::fault;
            events_->invalidate();
        }
    }
    // v0.1.239 (review C4): starts a new observation after a fault while the
    // I2C session is still current, instead of stopping the device. Nothing
    // captured before is delivered: the first batch is read and dropped. From
    // then on a release whose press was not seen is dropped, so no key is
    // replayed and no action fires without its press. A press of a key already
    // held (a lost release) is still a fault. The caller re-anchors `events`
    // (Events::recover) first and limits how often this happens.
    bool resync(pager_input::Events& events) noexcept {
        if (state_ != State::fault || events_ != &events || events.fault() || !session_.current())
            return false;
        state_ = State::config;
        revision_ = events.revision();
        held_ = staged_held_ = 0;
        count_ = used_ = kept_ = 0;
        discard_ = lenient_ = true;
        return true;
    }
    bool faulted() const noexcept { return state_ == State::fault; }
    bool lenient() const noexcept { return lenient_; }
    // One synchronous transfer at most per poll. The dispatcher supplies a
    // fresh monotonic millisecond observation before and after every transfer.
    // A late return cannot be cancelled; quarantine the capture before any UI
    // event publication. Budget is caller-reviewed, not a measured deadline.
    template <class Sample>
    Result poll_checked(Sample&& sample, std::uint64_t budget_ms) noexcept {
        if (state_ == State::detached) return Result::detached;
        if (state_ == State::fault) return Result::fault;
        if (events_->fault() || !session_.current()) return fail();
        // Normal sleep/encoder actions between completed batches are allowed.
        // A change during capture invalidates the staged history.
        if (state_ == State::config && initialized_) revision_ = events_->revision();
        if (events_->revision() != revision_) {
            // No event has been admitted to an empty observation. Restart
            // the observation after ordinary navigation/sleep rather than
            // quarantine a quiescent keyboard at every idle transition.
            if (initialized_ &&
                (state_ == State::status || state_ == State::count ||
                 ((state_ == State::verify_config || state_ == State::verify_status) &&
                  count_ == 0))) {
                state_ = State::config;
                revision_ = events_->revision();
                return Result::pending;
            }
            return fail();
        }
        auto observed_read = [&](std::uint8_t reg, std::uint8_t& value) noexcept {
            const auto before = sample();
            if (!budget_ms || !before || (last_time_ && *before < *last_time_) ||
                events_->fault() || events_->revision() != revision_)
                return false;
            const bool success = read(reg, value);
            const auto after = sample();
            if (!after || *after < *before || *after - *before > budget_ms || !success ||
                !session_.current() || events_->fault() || events_->revision() != revision_)
                return false;
            last_time_ = after;
            return true;
        };
        std::uint8_t value{};
        switch (state_) {
            case State::config:
                if (!observed_read(0x01, value) || !overflow_config(value)) return fail();
                state_ = State::status;
                break;
            case State::status:
                if (!observed_read(0x02, value) || !key_only(value)) return fail();
                state_ = State::count;
                break;
            case State::count:
                if (!observed_read(0x03, value) || (value & 0xf0u) ||
                    (value & 0x0fu) > buffer_.size())
                    return fail();
                count_ = value & 0x0fu;
                used_ = kept_ = 0;
                staged_held_ = held_;
                // Never deliver pre-attach or unverified startup input; after
                // resync() it is read and dropped instead.
                if (!initialized_ && count_ && !discard_) return fail();
                state_ = count_ ? State::event : State::verify_config;
                break;
            case State::event: {
                if (!observed_read(0x04, value)) return fail();
                const unsigned code = value & 0x7fu;
                const bool pressed = (value & 0x80u) != 0;
                if (!code || code > std::tuple_size<pager_input::KeyMap>::value) return fail();
                const auto bit = std::uint64_t{1} << (code - 1);
                if (discard_) {  // dropped: captured before resync()
                    if (++used_ == count_) state_ = State::verify_config;
                    break;
                }
                // A lost/duplicate edge makes the captured history uncertain,
                // except a release without its press after resync(): dropped.
                if (pressed == ((staged_held_ & bit) != 0)) {
                    if (pressed || !lenient_) return fail();
                    if (++used_ == count_) state_ = State::verify_config;
                    break;
                }
                if (pressed)
                    staged_held_ |= bit;
                else
                    staged_held_ &= ~bit;
                buffer_[kept_++] = value;
                if (++used_ == count_) state_ = State::verify_config;
                break;
            }
            case State::verify_config:
                if (!observed_read(0x01, value) || !overflow_config(value)) return fail();
                state_ = State::verify_status;
                break;
            case State::verify_status:
                if (!observed_read(0x02, value) || !key_only(value) ||
                    events_->revision() != revision_ || events_->fault())
                    return fail();
                // No UI action until every captured byte and both status/config
                // observations have passed. Later FIFO events belong to next poll.
                initialized_ = true;
                state_ = State::config;
                if (discard_) {  // the batch captured before resync()
                    discard_ = false;
                    held_ = 0;
                    revision_ = events_->revision();
                    return Result::idle;
                }
                held_ = staged_held_;
                for (std::size_t i = 0; i < kept_; ++i)  // dropped releases are not kept
                    events_->keyboard(buffer_[i]);
                revision_ = events_->revision();
                return kept_ ? Result::delivered : Result::idle;
            default:
                return fail();
        }
        return Result::pending;
    }

private:
    enum class State {
        detached,
        config,
        status,
        count,
        event,
        verify_config,
        verify_status,
        fault
    };
    // SCPS215G section 8.6.4: both OVR_FLOW_M and OVR_FLOW_IEN
    // are required for overflow detection. Never clear the overflow flag here.
    static bool overflow_config(std::uint8_t value) noexcept { return (value & 0x28u) == 0x28u; }
    // Only key interrupt allowed. CAD erratum may produce false positive:
    // quarantine rather than interpret it as an action or clear it.
    static bool key_only(std::uint8_t value) noexcept { return (value & 0xfeu) == 0; }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept {
        // One that fails is a fault of this observation, not of the bus.
        return session_.read_transient(handle_, reg, &value, 1);
    }
    Result fail() noexcept {
        invalidate();
        return Result::fault;
    }
    pager_bus::PreparedI2cSession session_;
    State state_{State::detached};
    i2c_master_dev_handle_t handle_{};
    pager_input::Events* events_{};
    std::optional<std::uint64_t> last_time_{};
    bool initialized_{}, discard_{}, lenient_{};
    std::uint64_t revision_{}, held_{}, staged_held_{};
    std::array<std::uint8_t, 10> buffer_{};
    std::size_t count_{}, used_{}, kept_{};
};
}  // namespace meshable::native_input
