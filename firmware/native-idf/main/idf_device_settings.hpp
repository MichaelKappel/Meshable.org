#pragma once
// Device settings (brightness, keyboard light, mute, Energy Saver) in internal
// NVS, beside the contacts but not part of an identity: they stay with the
// device when an SD card brings another identity (v0.1.245). Before this they
// were offered on screen but forgotten at every restart.
#include "app/preferences.hpp"
#include "idf_contact_store.hpp"

namespace meshable::native_bt {

class IdfDeviceSettings final : public pager_app::SettingsPort {
public:
    explicit IdfDeviceSettings(IdfContactStore& store) noexcept : store_(store) {}
    pager_app::StorageRead read(pager_app::SettingsBlob& out) noexcept override {
        using R = pager_app::StorageRead;
        if (!store_.ready()) return R::unavailable;
        std::size_t size = out.size();
        if (!store_.load_blob(key, out.data(), size)) return R::missing;
        pager_app::PreferencesState state{};
        return size == out.size() && pager_app::decode_settings(out, state) ? R::ok : R::invalid;
    }
    bool write(const pager_app::SettingsBlob& blob) noexcept override {
        return store_.save_blob(key, blob.data(), blob.size());
    }

private:
    static constexpr const char* key = "devsettings";
    IdfContactStore& store_;
};

}  // namespace meshable::native_bt
