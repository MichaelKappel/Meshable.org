#pragma once
#include "messaging.hpp"
#include "lora_airtime.hpp"
#include "wire_frame.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <string_view>
namespace dualmesh {
// Synthetic host contract only. No national rules or physical authorization.
// Frequency: Hz; power: milli-dBm; gain/loss: milli-dB; time: microseconds.
struct SyntheticRadioProfile {
    std::uint32_t jurisdiction{}, rule_revision{}, hardware{}, radio{}, antenna{},
        protocol_revision{}, profile_revision{};
    Network network{};
    std::uint64_t center_hz{}, nominal_bw_hz{}, occupied_bw_hz{};
    std::int32_t conducted_mdbm{}, gain_mdbi{}, loss_mdb{};
    bool occupied_evidence{}, access_evidence{};
    std::uint16_t preamble_symbols{};
    std::uint8_t spreading_factor{}, coding_rate_index{};
    bool implicit_header{}, payload_crc{}, low_data_rate_optimization{};
};
struct SyntheticRadioRule {
    std::uint32_t jurisdiction{}, revision{}, hardware{}, radio{}, antenna{}, protocol_revision{},
        profile_revision{};
    Network network{};
    std::uint64_t lower_hz{}, upper_hz{}, max_bw_hz{}, dwell_us{}, budget_us{};
    std::int32_t max_conducted_mdbm{}, max_eirp_mdbm{};
    bool require_access_evidence{};
    std::uint64_t window_us{}, valid_until_us{}, max_access_age_us{};
};
// A synthetic observation is not real LBT or physical channel ownership.
struct SyntheticAccessObservation {
    std::uint32_t epoch{};
    std::uint64_t sequence{}, sampled_us{};
};
// Dispatcher-owned, noncopyable. Full modeled airtime is conservatively charged
// until predicted end + window, including rejected/busy transport attempts.
// This is a bounded synthetic sliding-window ledger, NOT a regulatory algorithm.
// Actual encoded-frame ownership, trusted time, emission completion and measured
// RF bounds are future physical adapter requirements. Never reconstruct this
// instance to recover authority or budget in an operational adapter.
// The intent label is diagnostic only; the envelope cannot prove payload semantics.
enum class EmissionIntent : std::uint8_t { user, ack, relay, timer };
class SyntheticRegionalAdmission final {
public:
    static constexpr std::size_t history_capacity = 16;
    explicit SyntheticRegionalAdmission(SyntheticRadioRule r) noexcept : rule_(r) {}
    // Explicit same-policy synthetic sharing for a single modeled radio. Both
    // network profiles must satisfy ALL the same pinned rule fields; this is
    // not a mechanism for mixing real regulatory or modem rules.
    SyntheticRegionalAdmission(SyntheticRadioRule r, Network second) noexcept
        : rule_(r), second_(second) {}
    SyntheticRegionalAdmission(const SyntheticRegionalAdmission&) = delete;
    SyntheticRegionalAdmission& operator=(const SyntheticRegionalAdmission&) = delete;
    bool configure(SyntheticRadioProfile p) noexcept {
        armed_ = false;
        if (epoch_ == std::numeric_limits<std::uint32_t>::max()) {
            exhausted_ = true;
            return false;
        }
        ++epoch_;
        profile_ = p;
        return valid();
    }
    bool arm(std::uint64_t now_us) noexcept {
        const bool was_armed = armed_;
        armed_ = advance(now_us) && valid() && !uncertain_ && !exhausted_;
        if (armed_ && !was_armed) armed_since_us_ = now_us;
        return armed_;
    }
    std::uint32_t epoch() const noexcept {
        return armed_ && !uncertain_ && !exhausted_ ? epoch_ : 0;
    }
    void uncertain() noexcept {
        uncertain_ = true;
        armed_ = false;
    }
    std::uint64_t remaining() const noexcept { return rule_.budget_us - used_; }
    // Call on every cooperative tick even during receive-only mode. The caller
    // must provide the same monotonically increasing clock to every method.
    bool advance(std::uint64_t now_us) noexcept {
        if (clock_seen_ && now_us < last_now_) {
            uncertain();
            return false;
        }
        clock_seen_ = true;
        last_now_ = now_us;
        if (uncertain_ || exhausted_) return false;
        while (count_ && history_[head_].release_us <= now_us) {
            used_ -= history_[head_].airtime_us;
            head_ = (head_ + 1) % history_capacity;
            --count_;
        }
        if (!rule_.valid_until_us || now_us >= rule_.valid_until_us) {
            armed_ = false;
            return false;
        }
        return true;
    }
    // Only a synthetic already-encoded PHY byte view, never application text.
    // The profile's modem parameters, not an externally supplied airtime, drive
    // the model. Binary bytes including NUL are accepted; no payload retained.
    Error admit(std::uint32_t epoch, Network network, std::string_view frame, std::uint64_t now_us,
                SyntheticAccessObservation observation = {}) noexcept {
        if (!advance(now_us) || !epoch || epoch != this->epoch() || network != profile_.network ||
            !valid() || frame.empty() || frame.size() > 255 || now_us < next_start_us_)
            return Error::invalid;
        const auto airtime = model_lora_airtime_us(model(static_cast<std::uint16_t>(frame.size())));
        if (!airtime || *airtime > rule_.dwell_us || *airtime > remaining() ||
            count_ == history_capacity)
            return Error::invalid;
        if (rule_.require_access_evidence &&
            (observation.epoch != epoch || !observation.sequence ||
             observation.sequence <= last_access_sequence_ || observation.sampled_us > now_us ||
             observation.sampled_us < next_start_us_ || observation.sampled_us < armed_since_us_ ||
             now_us - observation.sampled_us > rule_.max_access_age_us))
            return Error::invalid;
        // Checked arithmetic: neither a frame nor its charge can wrap a clock.
        const auto max = std::numeric_limits<std::uint64_t>::max();
        if (*airtime > max - now_us) return Error::invalid;
        const auto end = now_us + *airtime;
        if (end > rule_.valid_until_us || rule_.window_us > max - end) return Error::invalid;
        history_[(head_ + count_) % history_capacity] = {end + rule_.window_us, *airtime};
        ++count_;
        used_ += *airtime;
        next_start_us_ = end;
        if (rule_.require_access_evidence) last_access_sequence_ = observation.sequence;
        return Error::none;
    }
    // Structural fixture admission shares the existing ledger with legacy
    // synthetic callers. It never authorizes physical emission. A future radio
    // owner must also prove payload semantics, lease and final dispatch.
    Error admit_frame(std::uint32_t epoch, EmissionIntent intent, const wire::Frame& frame,
                      std::uint64_t now_us, SyntheticAccessObservation observation = {}) noexcept {
        if (!advance(now_us)) return Error::invalid;
        switch (intent) {
            case EmissionIntent::user:
            case EmissionIntent::ack:
            case EmissionIntent::relay:
            case EmissionIntent::timer:
                break;
            default:
                return Error::invalid;
        }
        wire::Envelope envelope{};
        if (wire::inspect(frame, envelope) != wire::Status::ok) return Error::invalid;
        return admit(
            epoch, frame.network,
            std::string_view(reinterpret_cast<const char*>(frame.bytes.data()), frame.length),
            now_us, observation);
    }

private:
    LoRaAirtimeInput model(std::uint16_t bytes) const noexcept {
        const auto& p = profile_;
        return {bytes,
                p.preamble_symbols,
                static_cast<std::uint32_t>(p.nominal_bw_hz),
                p.spreading_factor,
                p.coding_rate_index,
                p.implicit_header,
                p.payload_crc,
                p.low_data_rate_optimization};
    }
    bool valid() const noexcept {
        const auto& p = profile_;
        const auto& r = rule_;
        if (!r.jurisdiction || !r.revision || !r.hardware || !r.radio || !r.antenna ||
            !r.protocol_revision || !r.profile_revision || !valid_network(r.network) ||
            (second_ && (!valid_network(*second_) || *second_ == r.network)) ||
            (p.network != r.network && (!second_ || p.network != *second_)) ||
            p.jurisdiction != r.jurisdiction || p.rule_revision != r.revision ||
            p.hardware != r.hardware || p.radio != r.radio || p.antenna != r.antenna ||
            p.protocol_revision != r.protocol_revision ||
            p.profile_revision != r.profile_revision || !p.occupied_evidence || !p.nominal_bw_hz ||
            !p.occupied_bw_hz || p.occupied_bw_hz > r.max_bw_hz || p.nominal_bw_hz > r.max_bw_hz ||
            p.nominal_bw_hz > 1000000 || !r.lower_hz || r.lower_hz >= r.upper_hz || !r.dwell_us ||
            !r.budget_us || !r.window_us || r.dwell_us > r.window_us || r.budget_us > r.window_us ||
            !r.valid_until_us ||
            (r.require_access_evidence && (!p.access_evidence || !r.max_access_age_us)) ||
            p.loss_mdb < 0 || p.conducted_mdbm > r.max_conducted_mdbm ||
            !model_lora_airtime_us(model(1)))
            return false;
        const auto half = p.occupied_bw_hz / 2 + p.occupied_bw_hz % 2;
        if (p.center_hz < r.lower_hz || p.center_hz > r.upper_hz ||
            half > p.center_hz - r.lower_hz || half > r.upper_hz - p.center_hz)
            return false;
        const auto eirp = static_cast<std::int64_t>(p.conducted_mdbm) + p.gain_mdbi - p.loss_mdb;
        return eirp <= r.max_eirp_mdbm;
    }
    struct Charge {
        std::uint64_t release_us{}, airtime_us{};
    };
    const SyntheticRadioRule rule_;
    const std::optional<Network> second_{};
    SyntheticRadioProfile profile_{};
    std::array<Charge, history_capacity> history_{};
    std::size_t head_{}, count_{};
    std::uint64_t used_{}, last_now_{}, next_start_us_{}, last_access_sequence_{},
        armed_since_us_{};
    std::uint32_t epoch_{};
    bool armed_{}, uncertain_{}, exhausted_{}, clock_seen_{};
};
}  // namespace dualmesh
