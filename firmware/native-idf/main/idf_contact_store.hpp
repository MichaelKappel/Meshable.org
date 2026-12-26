#pragma once
// Contacts record in the ESP32-S3's internal NVS partition (namespace
// "meshable", key "contacts"), and from v0.1.222 the Meshtastic private key
// beside it (key "meshkey", 32 bytes), never inside the record. NimBLE keeps
// Bluetooth bonds in the same partition. A full web install erases the whole
// chip, which clears all of them; "Keep contacts and settings" keeps them.
#include "meshable/contacts/link.hpp"
#include "meshable/contacts/records.hpp"
#include "nvs.h"
#include "nvs_flash.h"

namespace meshable::native_bt {

class IdfContactStore final : public contacts::Store {
public:
    // Brings up NVS, which Bluetooth also needs. A partition with no free pages
    // or in a newer NVS format cannot be opened. ESP-IDF's examples erase it on
    // the spot, and so did Meshable until v0.1.249: contacts and keys gone
    // without a word. Now it stays, load() says so and the user decides.
    bool open() noexcept {
        if (ready_) return true;
        const esp_err_t e = nvs_flash_init();
        ready_ = e == ESP_OK;
        unreadable_ = e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND;
        return ready_;
    }
    bool ready() const noexcept { return ready_; }
    // Without a readable partition everything in it goes, Bluetooth bonds too.
    bool start_over() noexcept override {
        if (unreadable_) return nvs_flash_erase() == ESP_OK && open();
        nvs_handle_t h{};
        if (!ready_ || nvs_open(space, NVS_READWRITE, &h) != ESP_OK) return false;
        const bool ok = nvs_erase_all(h) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
        return ok;
    }

    contacts::StoreRead load(contacts::Saved& out) noexcept override {
        if (!ready_) return unreadable_ ? contacts::StoreRead::newer : contacts::StoreRead::error;
        nvs_handle_t h{};
        esp_err_t e = nvs_open(space, NVS_READONLY, &h);
        if (e == ESP_ERR_NVS_NOT_FOUND) return contacts::StoreRead::empty;
        if (e != ESP_OK) return contacts::StoreRead::error;
        std::size_t size = sizeof buffer_;
        e = nvs_get_blob(h, key, buffer_, &size);
        nvs_close(h);
        if (e == ESP_ERR_NVS_NOT_FOUND) return contacts::StoreRead::empty;
        if (e == ESP_ERR_NVS_INVALID_LENGTH) return contacts::StoreRead::corrupt;
        if (e != ESP_OK) return contacts::StoreRead::error;
        return contacts::store_read(contacts::decode(buffer_, size, out));
    }

    bool save(const contacts::Saved& state) noexcept override {
        if (!ready_) return false;
        const auto n = contacts::encode(state, buffer_, sizeof buffer_);
        if (!n) return false;
        nvs_handle_t h{};
        if (nvs_open(space, NVS_READWRITE, &h) != ESP_OK) return false;
        const bool ok = nvs_set_blob(h, key, buffer_, n) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
        return ok;
    }

    bool load_secret(std::array<std::uint8_t, 32>& out) noexcept override {
        if (!ready_) return false;
        nvs_handle_t h{};
        if (nvs_open(space, NVS_READONLY, &h) != ESP_OK) return false;
        std::size_t size = out.size();
        const esp_err_t e = nvs_get_blob(h, secret_key, out.data(), &size);
        nvs_close(h);
        return e == ESP_OK && size == out.size();
    }
    bool save_secret(const std::array<std::uint8_t, 32>& value) noexcept override {
        if (!ready_) return false;
        nvs_handle_t h{};
        if (nvs_open(space, NVS_READWRITE, &h) != ESP_OK) return false;
        const bool ok = nvs_set_blob(h, secret_key, value.data(), value.size()) == ESP_OK &&
                        nvs_commit(h) == ESP_OK;
        nvs_close(h);
        return ok;
    }

    bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept override {
        if (!ready_ || !name || !out) return false;
        nvs_handle_t h{};
        if (nvs_open(space, NVS_READONLY, &h) != ESP_OK) return false;
        const esp_err_t e = nvs_get_blob(h, name, out, &size);
        nvs_close(h);
        return e == ESP_OK;
    }
    bool save_blob(const char* name, const std::uint8_t* data, std::size_t size) noexcept override {
        if (!ready_ || !name || !data) return false;
        nvs_handle_t h{};
        if (nvs_open(space, NVS_READWRITE, &h) != ESP_OK) return false;
        const bool ok = nvs_set_blob(h, name, data, size) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
        return ok;
    }

private:
    static constexpr const char* space = "meshable";
    static constexpr const char* key = contacts::records::contacts;
    static constexpr const char* secret_key = contacts::records::secret;
    bool ready_{}, unreadable_{};
    std::uint8_t buffer_[contacts::saved_max]{};
};

}  // namespace meshable::native_bt
