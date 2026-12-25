#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
namespace meshable::pager_app {
// User intent, never a physical power/codec/rail setting. Energy Saver is a persisted user intent;
// network ownership is not.
struct PreferencesState {
    std::uint8_t brightness{75}, volume{60};
    bool keyboard_light{true}, mute{false}, saver{false}, vibrate{true};
    bool valid() const noexcept {
        return brightness >= 25 && brightness <= 100 && brightness % 25 == 0 && volume <= 100 &&
               volume % 20 == 0;
    }
    bool operator==(const PreferencesState& b) const noexcept {
        return brightness == b.brightness && volume == b.volume &&
               keyboard_light == b.keyboard_light && mute == b.mute && saver == b.saver &&
               vibrate == b.vibrate;
    }
    // What the speaker gets.
    unsigned sound() const noexcept { return mute ? 0u : volume; }
    // The next choice for the sound: a step louder, and off after the loudest.
    PreferencesState louder() const noexcept {
        auto next = *this;
        next.mute = false;
        if (!mute || !volume)
            next.volume = volume >= 100 ? 0 : static_cast<std::uint8_t>(volume + 20);
        return next;
    }
};
using SettingsBlob = std::array<std::uint8_t, 16>;
inline std::uint32_t settings_crc(const SettingsBlob& blob) noexcept {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < 12; ++i) {
        crc ^= blob[i];
        for (unsigned b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
// Bit 3 (v0.1.246) is set only while vibration is off, so that settings nobody
// changed stay readable for older versions.
inline SettingsBlob encode_settings(const PreferencesState& state) noexcept {
    SettingsBlob blob{
        'M',
        'S',
        'P',
        1,
        state.brightness,
        state.volume,
        static_cast<std::uint8_t>((state.keyboard_light ? 1 : 0) | (state.mute ? 2 : 0) |
                                  (state.saver ? 4 : 0) | (state.vibrate ? 0 : 8)),
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0};
    auto crc = settings_crc(blob);
    for (unsigned i = 0; i < 4; ++i)
        blob[12 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    return blob;
}
inline bool decode_settings(const SettingsBlob& blob, PreferencesState& output) noexcept {
    if (blob[0] != 'M' || blob[1] != 'S' || blob[2] != 'P' || blob[3] != 1 || (blob[6] & 0xf0u))
        return false;
    for (unsigned i = 7; i < 12; ++i)
        if (blob[i]) return false;
    std::uint32_t crc = 0;
    for (unsigned i = 0; i < 4; ++i)
        crc |= static_cast<std::uint32_t>(blob[12 + i]) << (8 * i);
    if (crc != settings_crc(blob)) return false;
    PreferencesState state{blob[4],           blob[5],           bool(blob[6] & 1),
                           bool(blob[6] & 2), bool(blob[6] & 4), !(blob[6] & 8)};
    if (!state.valid()) return false;
    output = state;
    return true;
}
enum class StorageRead { ok, recovered, missing, unavailable, invalid, unsupported };
class SettingsPort {
public:
    virtual ~SettingsPort() = default;
    virtual StorageRead read(SettingsBlob&) noexcept = 0;
    virtual bool write(const SettingsBlob&) noexcept = 0;
    // Ports that verify their complete final record under one lease override
    // this to avoid adopting a second, unrelated observation.
    virtual bool write_verified(const SettingsBlob& expected) noexcept {
        SettingsBlob check{};
        return write(expected) && read(check) == StorageRead::ok && check == expected;
    }
};
enum class BaselineCheck {
    unavailable,
    no_baseline,
    changed,
    invalid,
    unsupported,
    matched,
    stale
};
enum class SettingsStatus {
    unsaved,
    loaded,
    dirty,
    load_requested,
    save_requested,
    saved,
    recovered,
    missing,
    unavailable,
    invalid,
    failed,
    unsupported,
    baseline_requested,
    baseline_checked,
    reload_canceled
};
// Tokens are session-local; the dispatcher must own and serialize all state.
enum class SettingsOperation { load, save, revalidate };
struct SettingsRequest {
    std::uint64_t id{};
    SettingsOperation operation{};
    SettingsBlob blob{};
};
class DeviceSettings final {
public:
    const PreferencesState& value() const noexcept { return value_; }
    SettingsStatus status() const noexcept { return status_; }
    BaselineCheck baseline_check() const noexcept { return baseline_check_; }
    bool changes_pending() const noexcept { return dirty_; }
    std::uint64_t revision() const noexcept { return revision_; }
    bool revision_current(std::uint64_t r) const noexcept {
        return revision_ != UINT64_MAX && revision_ == r;
    }
    std::optional<SettingsRequest> request() const noexcept { return request_; }
    bool current(const SettingsRequest& r) const noexcept {
        return request_ && request_->id == r.id && request_->operation == r.operation &&
               request_->blob == r.blob;
    }
    bool replace(const PreferencesState& state) noexcept {
        if (!state.valid()) return false;
        if (!(state == value_)) {
            advance_revision();
            value_ = state;
            dirty_ = true;
            status_ = retired_ ? SettingsStatus::unavailable : SettingsStatus::dirty;
            request_.reset();
        }
        return true;
    }
    // A completion may publish only for the exact outstanding request. Edits,
    // media loss and replacement requests cannot be cleared by older work.
    bool complete(const SettingsRequest& r, StorageRead result, const SettingsBlob& blob) noexcept {
        if (!current(r) || r.operation == SettingsOperation::revalidate) return false;
        request_.reset();
        if (r.operation == SettingsOperation::save) {
            if (result != StorageRead::ok || blob != r.blob) {
                status_ = SettingsStatus::failed;
                return false;
            }
            dirty_ = false;
            status_ = SettingsStatus::saved;
            return true;
        }
        if (result != StorageRead::ok && result != StorageRead::recovered) {
            status_ = result == StorageRead::unsupported ? SettingsStatus::unsupported
                      : result == StorageRead::invalid   ? SettingsStatus::invalid
                      : result == StorageRead::missing   ? SettingsStatus::missing
                                                         : SettingsStatus::unavailable;
            return false;
        }
        PreferencesState state{};
        if (!decode_settings(blob, state)) {
            status_ = SettingsStatus::invalid;
            return false;
        }
        advance_revision();
        value_ = state;
        dirty_ = false;
        status_ =
            result == StorageRead::recovered ? SettingsStatus::recovered : SettingsStatus::loaded;
        return true;
    }
    bool complete_revalidation(const SettingsRequest& r, BaselineCheck result) noexcept {
        if (r.operation != SettingsOperation::revalidate || !current(r)) return false;
        request_.reset();
        baseline_check_ = result;
        status_ = SettingsStatus::baseline_checked;
        return result == BaselineCheck::matched;
    }
    bool request_revalidation() noexcept { return begin(SettingsOperation::revalidate); }
    // Compatibility synchronous owner path; ordinary runtime uses StorageWorker.
    bool load(SettingsPort& port) noexcept { return request_load() && service_load(port); }
    void storage_unavailable() noexcept {
        advance_revision();
        request_.reset();
        status_ = SettingsStatus::unavailable;
        baseline_check_ = BaselineCheck::unavailable;
    }
    void retire_storage() noexcept {
        retired_ = true;
        storage_unavailable();
    }
    bool request_load() noexcept { return begin(SettingsOperation::load); }
    bool request_save() noexcept { return begin(SettingsOperation::save); }
    bool cancel_load(const SettingsRequest& r) noexcept {
        if (r.operation != SettingsOperation::load || !current(r)) return false;
        request_.reset();
        advance_revision();
        status_ = SettingsStatus::reload_canceled;
        return true;
    }
    bool service_load(SettingsPort& port) noexcept {
        if (!request_ || request_->operation != SettingsOperation::load) return false;
        const auto r = *request_;
        SettingsBlob blob{};
        const auto result = port.read(blob);
        return complete(r, result, blob);
    }
    bool service_save(SettingsPort& port) noexcept {
        if (!request_ || request_->operation != SettingsOperation::save) return false;
        const auto r = *request_;
        const auto result =
            port.write_verified(r.blob) ? StorageRead::ok : StorageRead::unavailable;
        return complete(r, result, r.blob);
    }

private:
    bool begin(SettingsOperation op) noexcept {
        if (retired_ || request_ || sequence_ == UINT64_MAX) return false;
        advance_revision();
        request_ = SettingsRequest{++sequence_, op, encode_settings(value_)};
        status_ = op == SettingsOperation::save         ? SettingsStatus::save_requested
                  : op == SettingsOperation::revalidate ? SettingsStatus::baseline_requested
                                                        : SettingsStatus::load_requested;
        return true;
    }
    PreferencesState value_{};
    SettingsStatus status_{SettingsStatus::unsaved};
    bool dirty_{}, retired_{};
    BaselineCheck baseline_check_{BaselineCheck::unavailable};
    void advance_revision() noexcept {
        if (revision_ != UINT64_MAX) ++revision_;
    }
    std::uint64_t sequence_{}, revision_{};
    std::optional<SettingsRequest> request_;
};
}  // namespace meshable::pager_app
