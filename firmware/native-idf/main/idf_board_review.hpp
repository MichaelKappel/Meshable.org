#pragma once
#include "idf_power.hpp"
#include "idf_sd_detect.hpp"
#include "idf_lr1121_probe.hpp"
namespace meshable::native_board {
// A separately reviewed, already prepared physical fixture is REQUIRED. This
// record is an external owner's attestation, not a board-identification oracle.
// No GPIO, charger, rail, radio configuration, mounting, or boot authorization.
struct ReviewEvidence {
    std::uint64_t generation{}, epoch{};
    bool exact_board_reviewed{}, preboot_power_safe{}, recovery_reviewed{}, isolated_rf{},
        exclusive_dispatcher{}, observation_authorized{};
    bool valid() const noexcept {
        return generation && epoch && exact_board_reviewed && preboot_power_safe &&
               recovery_reviewed && isolated_rf && exclusive_dispatcher && observation_authorized;
    }
};
class ReviewOwner {
public:
    virtual ~ReviewOwner() = default;
    // Serialized coherent evidence. Change epoch on EVERY loss, even if restored,
    // including SD removal/reinsert, RF isolation and power-preparation loss.
    // Unknown on overflow/reset. No I/O or physical changes in snapshot/latch.
    virtual ReviewEvidence snapshot() noexcept = 0;
    virtual void latch_recovery() noexcept = 0;
};
// One complete read-only commissioning capture across existing native adapters.
// Exact, already prepared handles and owners must outlive this object; one
// dispatcher only. Keep the object alive through any outstanding SPI drain.
// Completion is observational, NOT G1, power or radio permission.
class IdfBoardReview final : private pager_bus::PreparedI2cOwner,
                             private native_radio::PreparedRadioOwner {
public:
    enum class State {
        detached,
        ready,
        charger,
        gauge,
        sd_detect,
        radio_version,
        complete,
        blocked,
        fault
    };
    enum class Reason { none, admission, continuity, clock, charger, gauge, sd_detect, radio };
    // Historical measurements from the capture; not live rail/card status.
    struct Observation {
        pager_gauge::Snapshot battery;
        native_sd::IdfSdDetect::Presence card;
        native_radio::Version radio;
    };
    IdfBoardReview() = default;
    IdfBoardReview(ReviewOwner& review, pager_bus::PreparedI2cOwner& i2c,
                   i2c_master_dev_handle_t charger, i2c_master_dev_handle_t gauge,
                   i2c_master_dev_handle_t expander, native_sd::IdfSdDetect::ActiveLevel sd_level,
                   native_radio::PreparedRadioOwner& radio, spi_device_handle_t radio_handle,
                   pager_bus::SpiGate& gate, pager_bus::SpiClock& clock,
                   std::uint64_t generation) noexcept
        : review_(&review),
          i2c_(&i2c),
          radio_owner_(&radio),
          gate_(&gate),
          clock_(&clock),
          charger_(charger),
          gauge_(gauge),
          expander_(expander),
          radio_handle_(radio_handle),
          generation_(generation),
          sd_level_(sd_level),
          detect_(*this, expander, sd_level),
          radio_(*this, radio_handle, gate, clock, generation),
          state_(State::ready) {}
    IdfBoardReview(const IdfBoardReview&) = delete;
    IdfBoardReview& operator=(const IdfBoardReview&) = delete;
    State state() const noexcept { return state_; }
    Reason reason() const noexcept { return reason_; }
    bool queued() const noexcept { return radio_.queued(); }
    // Budget spans the entire capture, including the existing bounded SDK reads.
    // A timeout is checked at completion; it cannot cancel a blocking SDK call.
    bool start(std::uint64_t budget_us) noexcept {
        if (state_ != State::ready) return false;
        if (!charger_ || !gauge_ || !expander_ || charger_ == gauge_ || charger_ == expander_ ||
            gauge_ == expander_ || !radio_handle_ ||
            (sd_level_ != native_sd::IdfSdDetect::ActiveLevel::low &&
             sd_level_ != native_sd::IdfSdDetect::ActiveLevel::high) ||
            !generation_ || !gate_->may_suspend())
            return block();
        const auto t = clock_->micros();
        if (!t || !pager_bus::representable_spi_deadline(*t, budget_us)) return block();
        const auto e = review_->snapshot();
        const auto i = i2c_->continuity_epoch(charger_);
        const auto r = radio_owner_->snapshot();
        if (!e.valid() || e.generation != generation_ || !i || !*i ||
            !r.valid(radio_handle_, generation_))
            return block();
        epoch_ = e.epoch;
        i2c_epoch_ = *i;
        radio_epoch_ = r.continuity_epoch;
        last_ = *t;
        deadline_ = *t + budget_us;
        if (!prepared()) return block();
        state_ = State::charger;
        if (!power_.attach(*this, charger_, gauge_) || !checked())
            return fail(Reason::continuity), false;
        return true;
    }
    State step() noexcept {
        if (state_ == State::fault) {
            if (radio_.queued()) (void)radio_.step();
            return state_;
        }
        if (!engaged()) return state_;
        if (!checked()) {
            if (radio_.queued()) (void)radio_.step();
            return state_;
        }
        switch (state_) {
            case State::charger:
                if (charger_capture_.step(power_)) {
                    if (!checked()) break;
                    if (charger_capture_.result() != pager_power::Result::observed_inhibited) {
                        fail(Reason::charger);
                        break;
                    }
                    state_ = State::gauge;
                }
                break;
            case State::gauge:
                if (gauge_capture_.step(power_)) {
                    if (!checked()) break;
                    const auto& s = gauge_capture_.result()->sample;
                    if (!s || s->shutdown_requested() || s->overtemperature()) {
                        fail(Reason::gauge);
                        break;
                    }
                    battery_ = *s;
                    state_ = State::sd_detect;
                }
                break;
            case State::sd_detect: {
                // Existing detector brackets five register reads. Its input read
                // can acknowledge IRQ; external owner must preserve edge evidence.
                auto current = [&]() noexcept { return checked(); };
                if (!detect_.capturing() && !detect_.begin_checked(current)) {
                    fail(Reason::sd_detect);
                    break;
                }
                const auto sample = detect_.step_checked(current);
                if (!checked() || !sample) break;
                card_ = *sample;
                if (card_ == native_sd::IdfSdDetect::Presence::unknown) {
                    fail(Reason::sd_detect);
                    break;
                }
                state_ = State::radio_version;
                if (!radio_.start(deadline_ - last_)) {
                    fail(Reason::radio);
                    break;
                }
                break;
            }
            case State::radio_version: {
                const auto r = radio_.step();
                if (!checked()) break;
                if (r == native_radio::IdfLr1121Probe::State::complete) {
                    if (!radio_.version()) {
                        fail(Reason::radio);
                        break;
                    }
                    state_ = State::complete;
                } else if (r == native_radio::IdfLr1121Probe::State::fault ||
                           r == native_radio::IdfLr1121Probe::State::incompatible)
                    fail(Reason::radio);
                break;
            }
            case State::complete:  // Observations remain available only while the original custody
                                   // is current.
                if (radio_.step() != native_radio::IdfLr1121Probe::State::complete)
                    fail(Reason::radio);
                break;
            default:
                break;
        }
        if (engaged()) (void)checked();
        return state_;
    }
    std::optional<Observation> observation() noexcept {
        if (state_ != State::complete || step() != State::complete || !battery_ ||
            !radio_.version())
            return {};
        return Observation{*battery_, card_, *radio_.version()};
    }
    // Explicit terminal abandonment, never automatic cleanup/retry. No release
    // claim is made; the real owner controls physical recovery and handles.
    void abandon() noexcept {
        if (engaged()) fail(Reason::continuity);
    }

private:
    bool engaged() const noexcept {
        return state_ == State::charger || state_ == State::gauge || state_ == State::sd_detect ||
               state_ == State::radio_version || state_ == State::complete;
    }
    bool block() noexcept {
        state_ = State::blocked;
        reason_ = Reason::admission;
        return false;
    }
    void fail(Reason reason) noexcept {
        if (state_ == State::fault) return;
        reason_ = reason;
        state_ = State::fault;
        battery_.reset();
        card_ = native_sd::IdfSdDetect::Presence::unknown;
        gate_->inhibit();
        i2c_->latch_recovery();
        review_->latch_recovery();
    }
    bool prepared() noexcept {
        const auto e = review_->snapshot();
        if (!e.valid() || e.generation != generation_ || e.epoch != epoch_) return false;
        for (auto h : {charger_, gauge_, expander_})
            if (i2c_->continuity_epoch(h) != i2c_epoch_) return false;
        const auto r = radio_owner_->snapshot();
        if (!r.valid(radio_handle_, generation_) || r.continuity_epoch != radio_epoch_)
            return false;
        const auto after = review_->snapshot();
        return after.valid() && after.generation == generation_ && after.epoch == epoch_;
    }
    bool checked() noexcept {
        if (!engaged()) return false;
        const auto before = clock_->micros();
        if (!before || *before < last_ || *before >= deadline_) {
            fail(Reason::clock);
            return false;
        }
        if (!prepared() || gate_->faulted() ||
            (state_ != State::radio_version && !gate_->may_suspend())) {
            fail(Reason::continuity);
            return false;
        }
        const auto after = clock_->micros();
        if (!after || *after < *before || *after >= deadline_) {
            fail(Reason::clock);
            return false;
        }
        last_ = *after;
        return true;
    }
    std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t h) noexcept override {
        if ((h != charger_ && h != gauge_ && h != expander_) || !checked()) return {};
        return i2c_epoch_;
    }
    void latch_recovery() noexcept override { fail(Reason::continuity); }
    native_radio::PreparedRadioConditions snapshot() noexcept override {
        if (!checked()) return {};
        const auto r = radio_owner_->snapshot();
        return r.valid(radio_handle_, generation_) && r.continuity_epoch == radio_epoch_
                   ? r
                   : native_radio::PreparedRadioConditions{};
    }
    std::optional<bool> busy() noexcept override {
        if (!checked()) return {};
        const auto value = radio_owner_->busy();
        return checked() ? value : std::nullopt;
    }
    ReviewOwner* review_{};
    pager_bus::PreparedI2cOwner* i2c_{};
    native_radio::PreparedRadioOwner* radio_owner_{};
    pager_bus::SpiGate* gate_{};
    pager_bus::SpiClock* clock_{};
    i2c_master_dev_handle_t charger_{}, gauge_{}, expander_{};
    spi_device_handle_t radio_handle_{};
    std::uint64_t generation_{}, epoch_{}, i2c_epoch_{}, radio_epoch_{}, last_{}, deadline_{};
    native_sd::IdfSdDetect::ActiveLevel sd_level_{native_sd::IdfSdDetect::ActiveLevel::unknown};
    pager_bus::IdfPower power_;
    native_sd::IdfSdDetect detect_;
    native_radio::IdfLr1121Probe radio_;
    pager_power::Inspection charger_capture_;
    pager_gauge::Capture gauge_capture_;
    std::optional<pager_gauge::Snapshot> battery_;
    native_sd::IdfSdDetect::Presence card_{native_sd::IdfSdDetect::Presence::unknown};
    State state_{State::detached};
    Reason reason_{Reason::none};
};
}  // namespace meshable::native_board
