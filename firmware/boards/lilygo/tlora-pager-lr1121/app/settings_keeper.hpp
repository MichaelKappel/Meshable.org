#pragma once
// Loads the device settings once and saves changes by themselves (v0.1.245):
// a short while after the last change, so turning through the brightness
// levels writes once. A failed save is not repeated until something changes.
#include "preferences.hpp"

namespace meshable::pager_app {

class SettingsKeeper {
public:
    static constexpr std::uint64_t quiet_ms = 1500;

    void service(DeviceSettings& s, SettingsPort& port, std::uint64_t now) noexcept {
        service(s, port, now,
                [&s](const SettingsRequest& r, StorageRead result,
                     const SettingsBlob& blob) noexcept { return s.complete(r, result, blob); });
    }
    // `finish_load` publishes a load; the controller checks that the screen
    // which asked for it is still open.
    template <class FinishLoad>
    void service(DeviceSettings& s, SettingsPort& port, std::uint64_t now,
                 FinishLoad finish_load) noexcept {
        if (!loaded_) {
            loaded_ = true;
            if (!s.changes_pending()) (void)s.load(port);
        }
        if (const auto r = s.request()) {
            if (r->operation == SettingsOperation::save)
                (void)s.service_save(port);
            else if (r->operation == SettingsOperation::revalidate)
                (void)s.complete_revalidation(*r, compare(port, r->blob));
            else {
                SettingsBlob blob{};
                const auto result = port.read(blob);
                (void)finish_load(*r, result, blob);
            }
            seen_ = s.revision();
            return;
        }
        if (!s.changes_pending() || s.status() == SettingsStatus::failed) return;
        if (s.revision() != seen_) {
            seen_ = s.revision();
            changed_ = now;
        } else if (now - changed_ >= quiet_ms && s.request_save()) {
            (void)s.service_save(port);
            seen_ = s.revision();
        }
    }

private:
    static BaselineCheck compare(SettingsPort& port, const SettingsBlob& live) noexcept {
        SettingsBlob saved{};
        switch (port.read(saved)) {
            case StorageRead::ok:
            case StorageRead::recovered:
                return saved == live ? BaselineCheck::matched : BaselineCheck::changed;
            case StorageRead::missing:
                return BaselineCheck::no_baseline;
            case StorageRead::invalid:
                return BaselineCheck::invalid;
            case StorageRead::unsupported:
                return BaselineCheck::unsupported;
            case StorageRead::unavailable:
                break;
        }
        return BaselineCheck::unavailable;
    }
    bool loaded_{};
    std::uint64_t seen_{}, changed_{};
};

}  // namespace meshable::pager_app
