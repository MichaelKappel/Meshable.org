#pragma once
// API-shape fixture, not a model of actual ESP-IDF flash or NVS power cuts.
#include "driver/spi_master.h"
#include <array>
#include <cstring>
using nvs_handle_t = std::uint32_t;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
namespace sdk_nvs_stub {
struct State {
    std::array<std::uint8_t, 124> bytes{}, pending{};
    std::size_t length{124};
    bool present{true}, space_exists{true}, held{}, writable{}, pending_set{};
    bool open_fail{}, read_fail{}, set_fail{}, commit_fail{}, commit_lies{}, corrupt_after_commit{};
    unsigned opens{}, read_opens{}, write_opens{}, reads{}, sets{}, commits{}, closes{};
    void (*after_set)(){};
};
inline State state{};
}  // namespace sdk_nvs_stub

// Default-partition model for the contacts record (nvs_open). Independent of
// the checkpoint model above; one blob per key, committed on nvs_commit.
inline constexpr esp_err_t ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110c,
                           ESP_ERR_NVS_NO_FREE_PAGES = 0x110d,
                           ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110;
namespace sdk_nvs_stub {
struct Default {
    bool initialized{}, open_fail{}, commit_fail{};
    std::size_t length{};
    std::array<std::uint8_t, 4096> bytes{}, pending{};
    std::size_t pending_length{};
    bool present{}, space{};
    unsigned commits{};
    bool pending_set{};
};
inline Default contacts{};
inline Default meshkey{};      // v0.1.222: the Meshtastic private key beside the record
inline Default meshpeers{};    // v0.1.223: learned Meshtastic keys
inline Default meshnames{};    // v0.1.249: names of people heard on Meshtastic
inline Default corepeers{};    // v0.1.232: MeshCore peers
inline Default corereps{};     // v0.1.250: names of MeshCore repeaters
inline Default corekeys{};     // v0.1.250: private MeshCore channels
inline Default corechans{};    // v0.1.234: MeshCore hashtag channels
inline Default devsettings{};  // v0.1.245: brightness, keyboard light, ...
// Every key of the "meshable" namespace, for commit and erase.
inline std::array<Default*, 9> all() {
    return {&contacts, &meshkey,  &meshpeers, &meshnames,  &corepeers,
            &corereps, &corekeys, &corechans, &devsettings};
}
inline Default* blob(const char* key) {
    if (!std::strcmp(key, "contacts")) return &contacts;
    if (!std::strcmp(key, "meshkey")) return &meshkey;
    if (!std::strcmp(key, "meshpeers")) return &meshpeers;
    if (!std::strcmp(key, "meshnames")) return &meshnames;
    if (!std::strcmp(key, "corepeers")) return &corepeers;
    if (!std::strcmp(key, "corereps")) return &corereps;
    if (!std::strcmp(key, "corekeys")) return &corekeys;
    if (!std::strcmp(key, "corechans")) return &corechans;
    if (!std::strcmp(key, "devsettings")) return &devsettings;
    return nullptr;
}
}  // namespace sdk_nvs_stub
inline esp_err_t nvs_open_from_partition(const char* partition, const char* name,
                                         nvs_open_mode_t mode, nvs_handle_t* out) {
    auto& s = sdk_nvs_stub::state;
    ++s.opens;
    if (mode == NVS_READONLY)
        ++s.read_opens;
    else
        ++s.write_opens;
    if (s.open_fail || s.held || !s.space_exists || std::strcmp(partition, "meshable_cp") ||
        std::strcmp(name, "vault"))
        return ESP_ERR_INVALID_STATE;
    s.held = true;
    s.writable = mode == NVS_READWRITE;
    *out = 1;
    return ESP_OK;
}
inline esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* out,
                              std::size_t* length) {
    if (handle == 2) {
        auto* dp = sdk_nvs_stub::blob(key);
        if (!dp) return ESP_ERR_INVALID_STATE;
        auto& d = *dp;
        if (!d.present) return ESP_ERR_NVS_NOT_FOUND;
        if (*length < d.length) return ESP_ERR_NVS_INVALID_LENGTH;
        std::memcpy(out, d.bytes.data(), d.length);
        *length = d.length;
        return ESP_OK;
    }
    auto& s = sdk_nvs_stub::state;
    ++s.reads;
    if (handle != 1 || !s.held || !s.present || s.read_fail || std::strcmp(key, "checkpoint") ||
        *length < s.length)
        return ESP_ERR_INVALID_STATE;
    std::memcpy(out, s.bytes.data(), s.length);
    *length = s.length;
    return ESP_OK;
}
inline esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* bytes,
                              std::size_t length) {
    if (handle == 2) {
        auto* dp = sdk_nvs_stub::blob(key);
        if (!dp || length > dp->pending.size()) return ESP_ERR_INVALID_STATE;
        auto& d = *dp;
        std::memcpy(d.pending.data(), bytes, length);
        d.pending_length = length;
        d.pending_set = true;
        return ESP_OK;
    }
    auto& s = sdk_nvs_stub::state;
    ++s.sets;
    if (handle != 1 || !s.held || !s.writable || std::strcmp(key, "checkpoint") ||
        length != s.pending.size())
        return ESP_ERR_INVALID_STATE;
    std::memcpy(s.pending.data(), bytes, length);
    s.pending_set = true;
    if (s.after_set) s.after_set();
    // An error may occur after data changes: do not model failure as harmless.
    if (s.set_fail) {
        s.bytes = s.pending;
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}
inline esp_err_t nvs_commit(nvs_handle_t handle) {
    if (handle == 2) {
        auto& d = sdk_nvs_stub::contacts;
        ++d.commits;
        if (d.commit_fail) return ESP_ERR_INVALID_STATE;
        for (auto* b : sdk_nvs_stub::all())
            if (b->pending_set) {
                b->bytes = b->pending;
                b->length = b->pending_length;
                b->present = true;
                b->pending_set = false;
            }
        return ESP_OK;
    }
    auto& s = sdk_nvs_stub::state;
    ++s.commits;
    if (handle != 1 || !s.held || !s.writable || !s.pending_set) return ESP_ERR_INVALID_STATE;
    if (!s.commit_lies) s.bytes = s.pending;
    if (s.corrupt_after_commit) s.bytes[1] ^= 1;
    return s.commit_fail ? ESP_ERR_INVALID_STATE : ESP_OK;
}
// Erases the namespace at once; the real one waits for nvs_commit.
inline esp_err_t nvs_erase_all(nvs_handle_t handle) {
    if (handle != 2) return ESP_ERR_INVALID_STATE;
    for (auto* b : sdk_nvs_stub::all())
        b->present = b->pending_set = false;
    return ESP_OK;
}
inline void nvs_close(nvs_handle_t handle) {
    if (handle == 2) return;
    auto& s = sdk_nvs_stub::state;
    ++s.closes;
    s.held = s.writable = s.pending_set = false;
}

inline esp_err_t nvs_open(const char* name, nvs_open_mode_t mode, nvs_handle_t* out) {
    auto& d = sdk_nvs_stub::contacts;
    if (!d.initialized || d.open_fail || std::strcmp(name, "meshable"))
        return ESP_ERR_INVALID_STATE;
    if (mode == NVS_READONLY && !d.space) return ESP_ERR_NVS_NOT_FOUND;
    d.space = true;
    *out = 2;
    return ESP_OK;
}
