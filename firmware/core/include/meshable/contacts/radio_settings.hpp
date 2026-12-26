#pragma once
// Per-device LoRa network settings carried in contact cards, and the rules
// for deciding whether two devices can hear each other on each network.
//
// The radio uses these settings directly (Meshtastic from v0.1.215, MeshCore
// from v0.1.232, one network at a time), so they must stay faithful to each
// protocol's own definitions.
//
// Meshtastic region and modem-preset codes, frequency ranges, licensed bands
// and per-region preset lists are transcribed (facts only, no code) from
// meshtastic/firmware commit efdecd36e44ffb6c8ad61a45eb322ebd789a6c4f:
// src/mesh/generated/meshtastic/config.pb.h and src/mesh/RadioInterface.cpp.
// UA_868 has a protocol code but no region definition at that commit, so it
// is not offered. VERY_LONG_SLOW is deprecated and in no region's list.
//
// MeshCore: two nodes must share frequency, bandwidth and spreading factor;
// coding rate need not match. The only preset offered is the one documented
// in the official MeshCore FAQ (docs/faq.md): USA/Canada (Recommended)
// 910.525 MHz, BW 62.5 kHz, SF7, CR5. Other MeshCore settings can be copied
// from a paired contact.
#include "wire.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::contacts {

// Index into Contact::heard bits and Frame/transport tags.
enum class Network : std::uint8_t { bluetooth = 0, meshtastic = 1, meshcore = 2 };

struct MeshtasticSettings {
    std::uint8_t region{};  // 0 = not set (Meshtastic UNSET)
    std::uint8_t preset{};  // Meshtastic ModemPreset code
    std::uint16_t slot{};   // frequency slot; 0 = derived from the channel name
    bool set() const noexcept { return region != 0; }
    bool operator==(const MeshtasticSettings& o) const noexcept {
        return region == o.region && preset == o.preset && slot == o.slot;
    }
    bool operator!=(const MeshtasticSettings& o) const noexcept { return !(*this == o); }
};

struct MeshCoreSettings {
    std::uint32_t frequency_khz{};  // 0 = not set
    std::uint32_t bandwidth_hz{};
    std::uint8_t spreading_factor{}, coding_rate{};
    bool set() const noexcept { return frequency_khz != 0; }
    bool operator==(const MeshCoreSettings& o) const noexcept {
        return frequency_khz == o.frequency_khz && bandwidth_hz == o.bandwidth_hz &&
               spreading_factor == o.spreading_factor && coding_rate == o.coding_rate;
    }
    bool operator!=(const MeshCoreSettings& o) const noexcept { return !(*this == o); }
};

struct RadioSettings {
    MeshtasticSettings meshtastic{};
    MeshCoreSettings meshcore{};
    bool operator==(const RadioSettings& o) const noexcept {
        return meshtastic == o.meshtastic && meshcore == o.meshcore;
    }
    bool operator!=(const RadioSettings& o) const noexcept { return !(*this == o); }
};

namespace meshtastic {
enum class Profile : std::uint8_t { standard, eu868, lite, narrow, tiny };

struct Region {
    std::uint8_t code;
    const char* name;  // protocol name, shown to the user
    std::uint32_t lower_khz, upper_khz;
    Profile profile;
    std::uint8_t default_preset;
    bool licensed;  // amateur radio license required
};

// Preset codes.
inline constexpr std::uint8_t long_fast = 0, long_slow = 1, very_long_slow = 2, medium_slow = 3,
                              medium_fast = 4, short_slow = 5, short_fast = 6, long_moderate = 7,
                              short_turbo = 8, long_turbo = 9, lite_fast = 10, lite_slow = 11,
                              narrow_fast = 12, narrow_slow = 13, tiny_fast = 14, tiny_slow = 15,
                              medium_turbo = 16;

inline constexpr std::array<Region, 34> regions{{
    {1, "US", 902000, 928000, Profile::standard, long_fast, false},
    {2, "EU_433", 433000, 434000, Profile::standard, long_fast, false},
    {3, "EU_868", 869400, 869650, Profile::eu868, long_fast, false},
    {29, "EU_866", 865600, 867600, Profile::lite, lite_fast, false},
    {32, "EU_N_868", 869400, 869650, Profile::narrow, narrow_slow, false},
    {4, "CN", 470000, 510000, Profile::standard, long_fast, false},
    {5, "JP", 920500, 923500, Profile::standard, long_fast, false},
    {6, "ANZ", 915000, 928000, Profile::standard, long_fast, false},
    {22, "ANZ_433", 433050, 434790, Profile::standard, long_fast, false},
    {9, "RU", 868700, 869200, Profile::standard, long_fast, false},
    {7, "KR", 920000, 923000, Profile::standard, long_fast, false},
    {8, "TW", 920000, 925000, Profile::standard, long_fast, false},
    {10, "IN", 865000, 867000, Profile::standard, long_fast, false},
    {11, "NZ_865", 864000, 868000, Profile::standard, long_fast, false},
    {12, "TH", 920000, 925000, Profile::standard, long_fast, false},
    {14, "UA_433", 433000, 434700, Profile::standard, long_fast, false},
    {16, "MY_433", 433000, 435000, Profile::standard, long_fast, false},
    {17, "MY_919", 919000, 924000, Profile::standard, long_fast, false},
    {18, "SG_923", 917000, 925000, Profile::standard, long_fast, false},
    {19, "PH_433", 433000, 434700, Profile::standard, long_fast, false},
    {20, "PH_868", 868000, 869400, Profile::standard, long_fast, false},
    {21, "PH_915", 915000, 918000, Profile::standard, long_fast, false},
    {23, "KZ_433", 433075, 434775, Profile::standard, long_fast, false},
    {24, "KZ_863", 863000, 868000, Profile::standard, long_fast, false},
    {25, "NP_865", 865000, 868000, Profile::standard, long_fast, false},
    {26, "BR_902", 902000, 907500, Profile::standard, long_fast, false},
    {13, "LORA_24", 2400000, 2483500, Profile::standard, long_fast, false},
    {27, "ITU1_2M", 144000, 146000, Profile::tiny, tiny_fast, true},
    {28, "ITU2_2M", 144000, 148000, Profile::tiny, tiny_fast, true},
    {33, "ITU3_2M", 144000, 148000, Profile::tiny, tiny_fast, true},
    {37, "ITU2_125CM", 220000, 225000, Profile::narrow, narrow_slow, true},
    {34, "ITU1_70CM", 430000, 440000, Profile::narrow, narrow_slow, true},
    {35, "ITU2_70CM", 420000, 450000, Profile::narrow, narrow_slow, true},
    {36, "ITU3_70CM", 430000, 450000, Profile::narrow, narrow_slow, true},
}};

inline const Region* region(std::uint8_t code) noexcept {
    if (!code) return nullptr;
    for (const auto& r : regions)
        if (r.code == code) return &r;
    return nullptr;
}

inline constexpr std::uint8_t standard_presets[] = {
    long_fast,  long_slow,     medium_slow, medium_fast, short_slow,
    short_fast, long_moderate, short_turbo, long_turbo,  medium_turbo};
inline constexpr std::uint8_t eu868_presets[] = {long_fast,  long_slow,  medium_slow,  medium_fast,
                                                 short_slow, short_fast, long_moderate};
inline constexpr std::uint8_t lite_presets[] = {lite_fast, lite_slow};
inline constexpr std::uint8_t narrow_presets[] = {narrow_fast, narrow_slow};
inline constexpr std::uint8_t tiny_presets[] = {tiny_fast, tiny_slow};

struct PresetList {
    const std::uint8_t* codes;
    std::size_t size;
};
inline PresetList presets(Profile p) noexcept {
    switch (p) {
        case Profile::eu868:
            return {eu868_presets, sizeof eu868_presets};
        case Profile::lite:
            return {lite_presets, sizeof lite_presets};
        case Profile::narrow:
            return {narrow_presets, sizeof narrow_presets};
        case Profile::tiny:
            return {tiny_presets, sizeof tiny_presets};
        case Profile::standard:
            break;
    }
    return {standard_presets, sizeof standard_presets};
}

inline const char* preset_name(std::uint8_t code) noexcept {
    constexpr const char* names[] = {
        "Long Fast",  "Long Slow",   "Very Long Slow", "Medium Slow", "Medium Fast",
        "Short Slow", "Short Fast",  "Long Moderate",  "Short Turbo", "Long Turbo",
        "Lite Fast",  "Lite Slow",   "Narrow Fast",    "Narrow Slow", "Tiny Fast",
        "Tiny Slow",  "Medium Turbo"};
    return code < sizeof names / sizeof names[0] ? names[code] : "Unknown preset";
}

inline bool allows(const Region& r, std::uint8_t preset) noexcept {
    const auto list = presets(r.profile);
    for (std::size_t i = 0; i < list.size; ++i)
        if (list.codes[i] == preset) return true;
    return false;
}

// A set value this firmware understands: a defined region and a preset that
// region accepts. Not-set is valid too (region 0, other fields zero).
inline bool valid(const MeshtasticSettings& s) noexcept {
    if (!s.set()) return s.preset == 0 && s.slot == 0;
    const auto* r = region(s.region);
    return r && allows(*r, s.preset);
}
}  // namespace meshtastic

namespace meshcore {
struct Preset {
    const char* name;
    MeshCoreSettings settings;
};
inline constexpr std::array<Preset, 2> presets{{
    {"USA/Canada (Recommended)", {910525, 62500, 7, 5}},
    {"USA/Canada, no repeaters", {918000, 62500, 7, 5}},
}};

// MeshCore leaves passing messages on to repeaters: a personal device that
// did it too would fill the channel and lead routes through someone's
// pocket. Only on these frequencies, kept for groups without a repeater, do
// personal devices do it (companion_radio repeat_freq_ranges, 0ec9083,
// 2026-12-10).
inline bool without_repeaters(const MeshCoreSettings& s) noexcept {
    return s.frequency_khz == 433000 || s.frequency_khz == 869495 || s.frequency_khz == 918000;
}

inline bool valid_bandwidth(std::uint32_t hz, bool wide) noexcept {
    constexpr std::uint32_t sub_ghz[] = {7800,  10400, 15600,  20800,  31250,
                                         41700, 62500, 125000, 250000, 500000};
    constexpr std::uint32_t ghz24[] = {203125, 406250, 812500, 1625000};
    if (wide) {
        for (const auto v : ghz24)
            if (v == hz) return true;
        return false;
    }
    for (const auto v : sub_ghz)
        if (v == hz) return true;
    return false;
}

inline bool valid(const MeshCoreSettings& s) noexcept {
    if (!s.set()) return s.bandwidth_hz == 0 && s.spreading_factor == 0 && s.coding_rate == 0;
    const bool sub_ghz = s.frequency_khz >= 137000 && s.frequency_khz <= 1020000;
    const bool wide = s.frequency_khz >= 2400000 && s.frequency_khz <= 2500000;
    return (sub_ghz || wide) && valid_bandwidth(s.bandwidth_hz, wide) && s.spreading_factor >= 5 &&
           s.spreading_factor <= 12 && s.coding_rate >= 5 && s.coding_rate <= 8;
}

// Frequency, bandwidth and spreading factor must agree; coding rate need not.
inline bool same_channel(const MeshCoreSettings& a, const MeshCoreSettings& b) noexcept {
    return a.frequency_khz == b.frequency_khz && a.bandwidth_hz == b.bandwidth_hz &&
           a.spreading_factor == b.spreading_factor;
}
}  // namespace meshcore

inline bool valid(const RadioSettings& s) noexcept {
    return meshtastic::valid(s.meshtastic) && meshcore::valid(s.meshcore);
}

// How this device's settings compare with a contact's, per network.
enum class Match : std::uint8_t {
    unset,        // neither device has set this network
    same,         // settings agree
    heard,        // a message from them arrived on this network: it works
    different,    // both set, but they cannot hear each other
    they_unset,   // only this device has set it
    we_unset,     // only the contact has set it
    unsupported,  // their settings are not understood by this firmware
};
inline bool mismatch(Match m) noexcept {
    return m == Match::different || m == Match::they_unset || m == Match::we_unset ||
           m == Match::unsupported;
}
// Whether "switch to their settings" is possible for this network.
inline bool adoptable(Match m) noexcept {
    return m == Match::different || m == Match::we_unset;
}

inline Match compare(const MeshtasticSettings& ours, const MeshtasticSettings& theirs) noexcept {
    if (!meshtastic::valid(theirs)) return Match::unsupported;
    if (!ours.set() && !theirs.set()) return Match::unset;
    if (!theirs.set()) return Match::they_unset;
    if (!ours.set()) return Match::we_unset;
    return ours == theirs ? Match::same : Match::different;
}
inline Match compare(const MeshCoreSettings& ours, const MeshCoreSettings& theirs) noexcept {
    if (!meshcore::valid(theirs)) return Match::unsupported;
    if (!ours.set() && !theirs.set()) return Match::unset;
    if (!theirs.set()) return Match::they_unset;
    if (!ours.set()) return Match::we_unset;
    return meshcore::same_channel(ours, theirs) ? Match::same : Match::different;
}

// Short descriptions for 40-column screens. Output is always NUL-terminated.
inline void describe(const MeshtasticSettings& s, char* out, std::size_t size) noexcept {
    if (!size) return;
    if (!s.set()) {
        fit(out, size, "Not set");
        return;
    }
    const auto* r = meshtastic::region(s.region);
    if (!r) {
        fit(out, size, "Region %u (unknown)", static_cast<unsigned>(s.region));
        return;
    }
    if (s.slot)
        fit(out, size, "%s %s slot %u", r->name, meshtastic::preset_name(s.preset),
            static_cast<unsigned>(s.slot));
    else
        fit(out, size, "%s %s", r->name, meshtastic::preset_name(s.preset));
}

inline void describe_band(std::uint32_t lower_khz, std::uint32_t upper_khz, char* out,
                          std::size_t size) noexcept {
    if (!size) return;
    fit(out, size, "%u.%03u-%u.%03u MHz", static_cast<unsigned>(lower_khz / 1000),
        static_cast<unsigned>(lower_khz % 1000), static_cast<unsigned>(upper_khz / 1000),
        static_cast<unsigned>(upper_khz % 1000));
}

inline void describe(const MeshCoreSettings& s, char* out, std::size_t size) noexcept {
    if (!size) return;
    if (!s.set()) {
        fit(out, size, "Not set");
        return;
    }
    const auto bw = s.bandwidth_hz;
    if (bw % 1000)
        fit(out, size, "%u.%03u MHz BW%u.%u SF%u CR%u",
            static_cast<unsigned>(s.frequency_khz / 1000),
            static_cast<unsigned>(s.frequency_khz % 1000), static_cast<unsigned>(bw / 1000),
            static_cast<unsigned>((bw % 1000) / 100), static_cast<unsigned>(s.spreading_factor),
            static_cast<unsigned>(s.coding_rate));
    else
        fit(out, size, "%u.%03u MHz BW%u SF%u CR%u", static_cast<unsigned>(s.frequency_khz / 1000),
            static_cast<unsigned>(s.frequency_khz % 1000), static_cast<unsigned>(bw / 1000),
            static_cast<unsigned>(s.spreading_factor), static_cast<unsigned>(s.coding_rate));
}

}  // namespace meshable::contacts
