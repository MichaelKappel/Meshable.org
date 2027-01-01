#pragma once
// The two program places of the ESP32-S3 and ESP-IDF's record of which one
// starts (v0.1.257; partitions.txt). The rules are in meshable/update.hpp.
#include "esp_app_desc.h"
#include "esp_flash_partitions.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "meshable/update.hpp"
#include "meshable/version.hpp"
#include <cstddef>
#include <cstdint>

namespace meshable::native_update {

class IdfUpdate {
public:
    void begin() noexcept {
        const auto* running = esp_ota_get_running_partition();
        other_ = esp_ota_get_next_update_partition(nullptr);
        if (other_ == running) other_ = nullptr;
        esp_app_desc_t desc{};
        const bool named = other_ && esp_ota_get_partition_description(other_, &desc) == ESP_OK;
        desc.version[sizeof desc.version - 1] = 0;
        const auto start = on_trial(state(running)) ? Trial::Start::on_trial
                           : other_ && (on_trial(state(other_)) || failed(state(other_)))
                               ? Trial::Start::fell_back
                               : Trial::Start::usual;
        trial_.begin(start, version_text, named ? desc.version : nullptr,
                     start == Trial::Start::on_trial ? use_a_start(*running) : 1);
        tell();
    }
    const Trial& trial() const noexcept { return trial_; }

    // The user turns it off with this very version: it works. The starts that only
    // look after the cable would use up its trial otherwise.
    void keep() noexcept {
        if (trial_.start() == Trial::Start::on_trial && !trial_.settled())
            (void)esp_ota_mark_app_valid_cancel_rollback();
    }

    // Every loop. Writes to the internal flash at most once.
    void step(bool visible, std::uint64_t now) noexcept {
        switch (trial_.step(visible, now)) {
            case Trial::Todo::nothing:
                return;
            case Trial::Todo::keep:
                if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK)
                    ESP_LOGW("meshable", "Program: %s",
                             "the bootloader's record cannot be written");
                break;
            case Trial::Todo::forget:
                forget();
                return;  // said at the start already
        }
        tell();
    }

private:
    // As the bootloader reads them: it starts a NEW program once as
    // PENDING_VERIFY, and calls it off at the next start that still finds that.
    static bool on_trial(esp_ota_img_states_t s) noexcept {
        return s == ESP_OTA_IMG_NEW || s == ESP_OTA_IMG_PENDING_VERIFY;
    }
    static bool failed(esp_ota_img_states_t s) noexcept {
        return s == ESP_OTA_IMG_ABORTED || s == ESP_OTA_IMG_INVALID;
    }
    static esp_ota_img_states_t state(const esp_partition_t* place) noexcept {
        auto s = ESP_OTA_IMG_UNDEFINED;
        return place && esp_ota_get_state_partition(place, &s) == ESP_OK ? s
                                                                         : ESP_OTA_IMG_UNDEFINED;
    }
    void tell() const noexcept {
        char text[80];
        trial_.describe(text, sizeof text);
        ESP_LOGI("meshable", "Program: %s", text);
    }
    static const esp_partition_t* record() noexcept {
        return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA,
                                        nullptr);
    }
    // Calls `todo(record, address, entry)` for each row about this place.
    template <class Todo>
    static void rows_of(const esp_partition_t& place, Todo todo) noexcept {
        const auto* all = record();
        if (!all) return;
        const auto slot =
            static_cast<std::uint32_t>(place.subtype) - ESP_PARTITION_SUBTYPE_APP_OTA_MIN;
        for (std::size_t at = 0; at < all->size; at += all->erase_size) {
            esp_ota_select_entry_t entry{};
            if (esp_partition_read(all, at, &entry, sizeof entry) != ESP_OK) return;
            if (entry.ota_seq && entry.ota_seq != UINT32_MAX && (entry.ota_seq - 1) % 2 == slot)
                todo(all, at, entry);
        }
    }
    // One of the new version's starts is used up. Unless it is the last one,
    // the bootloader may start it as new again. Both only clear bits, so the row
    // is changed where it is; the bootloader does not use the label and keeps
    // it. Returns which start this is.
    static unsigned use_a_start(const esp_partition_t& running) noexcept {
        unsigned number = 1;
        rows_of(running, [&](const esp_partition_t* all, std::size_t at,
                             esp_ota_select_entry_t& entry) noexcept {
            while (number < Trial::starts && !(entry.seq_label[0] >> (number - 1) & 1u))
                ++number;
            if (number >= Trial::starts) return;
            entry.seq_label[0] = static_cast<std::uint8_t>(entry.seq_label[0] << 1u);
            entry.ota_state = ESP_OTA_IMG_NEW;
            (void)esp_partition_write(all, at, &entry, sizeof entry);
        });
        return number;
    }
    // The user has been told once; the failed program's row goes, so that the
    // next start says nothing any more. The other row stays untouched.
    void forget() noexcept {
        if (!other_) return;
        rows_of(*other_, [](const esp_partition_t* all, std::size_t at,
                            const esp_ota_select_entry_t&) noexcept {
            (void)esp_partition_erase_range(all, at, all->erase_size);
        });
    }

    Trial trial_;
    const esp_partition_t* other_{};
};

}  // namespace meshable::native_update
