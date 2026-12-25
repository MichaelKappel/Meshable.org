#pragma once
#include "idf_panel.hpp"
#include "input/key_events.hpp"

// Board configuration facts from LilyGoLib, source revision
// 7d81fa3690783fb5f97ae11e1c11b052af63c486, src/LilyGo_LoRa_Pager.cpp.
// The ST7796 register initialization values are derived from that file,
// MIT License, Copyright (c) 2024 ShenZhen XinYuan Electronic Technology Co., Ltd.
// See accompanying third-party notice. No board electrical authority implied.
namespace meshable::native_pager {
// Vendor landscape orientation 0: MADCTL E8, 480x222 in 480x320 GRAM.
inline constexpr native_display::PanelWindow pager_window{0, 49, 480, 320};

// Base physical QWERTY mapping. Enter selects, CAPS opens Controls and
// backspace erases. ALT is Back when tapped and, held, makes the next key a
// chord (v0.1.221) for the actions the Pager has no key of its own for:
//   ALT+Enter (or ALT + wheel press) Confirm   ALT+X Discard   ALT+D Dismiss
//   ALT+S Save draft   ALT+R Resume draft   ALT+N View network
//   ALT+E Energy Saver   ALT+Space Screen off   ALT+B Keyboard light
// Letters keep typing text on every screen. Symbols are not yet implemented.
constexpr pager_input::KeyMap pager_base_map() noexcept {
    using A = pager_app::Action;
    pager_input::KeyMap result{};
    constexpr char rows[] = "qwertyuiopasdfghjkl\nzxcvbnm";
    for (unsigned i = 0; i < 19; ++i)
        result[i] = {true, A::character, rows[i]};
    result[19] = {true, A::select, 0};
    result[20] = {true, A::back, 0, true};
    result[28] = {true, A::control_center, 0};
    result[28].capital = true;
    for (unsigned i = 0; i < 7; ++i)
        result[21 + i] = {true, A::character, rows[20 + i]};
    result[29] = {true, A::erase, 0};
    result[30] = {true, A::character, ' '};
    // The symbols printed on the keys (v0.1.246), the same in LilyGoLib
    // (7217cf1b, LilyGo_LoRa_Pager.cpp, symbol_map) and in Meshtastic's driver
    // for this keyboard (566e23b, TLoraPagerKeyboard.cpp).
    constexpr char symbols[] = "1234567890*/+-=:'\"@\0\0_$;?!,.";
    static_assert(sizeof symbols == 29);
    for (unsigned i = 0; i < 28; ++i)
        result[i].symbol = symbols[i];
    auto chord = [&result](unsigned key, A action) {
        result[key].chorded = true;
        result[key].chord = action;
    };
    chord(19, A::confirm);
    chord(22, A::discard);                // x
    chord(12, A::dismiss);                // d
    chord(11, A::save_draft);             // s
    chord(3, A::resume_draft);            // r
    chord(26, A::view_network);           // n
    chord(2, A::toggle_saver);            // e
    chord(30, A::screen_off);             // space
    chord(25, A::toggle_keyboard_light);  // b
    return result;
}

struct PanelCommand {
    std::uint8_t code, size;
    std::uint16_t wait_ms;
    std::array<std::uint8_t, 15> data;
};
// Panel reset, sleep out, manufacturer register settings, landscape,
// RGB565, inversion and display on. Keep the backlight dark until the
// actual runtime presenter has painted its first complete frame.
inline constexpr PanelCommand panel_commands[] = {
    {0x01, 0, 150, {}},
    {0x11, 0, 150, {}},
    {0xf0, 1, 0, {0xc3}},
    {0xf0, 1, 0, {0xc3}},
    {0xf0, 1, 0, {0x96}},
    {0x36, 1, 0, {0xe8}},
    {0x3a, 1, 0, {0x55}},
    {0xb4, 1, 0, {0x01}},
    {0xb6, 3, 0, {0x80, 0x02, 0x3b}},
    {0xe8, 8, 0, {0x40, 0x8a, 0, 0, 0x29, 0x19, 0xa5, 0x33}},
    {0xc1, 1, 0, {0x06}},
    {0xc2, 1, 0, {0xa7}},
    {0xc5, 1, 150, {0x18}},
    {0xe0,
     15,
     0,
     {0xf0, 0x09, 0x0b, 0x06, 0x04, 0x15, 0x2f, 0x54, 0x42, 0x3c, 0x17, 0x14, 0x18, 0x1b}},
    {0xe1,
     15,
     150,
     {0xe0, 0x09, 0x0b, 0x06, 0x04, 0x03, 0x2b, 0x43, 0x42, 0x3b, 0x16, 0x14, 0x17, 0x1b}},
    {0xf0, 1, 0, {0x3c}},
    {0xf0, 1, 150, {0x69}},
    {0x21, 0, 0, {}},
    {0x29, 0, 150, {}}};

// Concrete SPI command transport for startup. Must run before attaching IdfPanel
// and while the board owner exclusively owns the selected SPI device. Owner
// supplies a real delay (never a fake delay in target) and latches any fault.
class PanelStartupOwner {
public:
    virtual ~PanelStartupOwner() = default;
    virtual std::optional<std::uint64_t> exclusive_epoch(spi_device_handle_t) noexcept = 0;
    virtual bool data_mode(bool) noexcept = 0;
    virtual bool hide() noexcept = 0;
    virtual bool delay_ms(unsigned) noexcept = 0;
    virtual void latch_fault() noexcept = 0;
};
class IdfPagerPanelStartup final {
public:
    bool initialize(PanelStartupOwner& owner, spi_device_handle_t device) noexcept {
        if (used_) return false;
        used_ = true;
        const auto epoch = device ? owner.exclusive_epoch(device) : std::nullopt;
        if (!epoch || !*epoch) return false;
        auto current = [&]() noexcept { return owner.exclusive_epoch(device) == epoch; };
        auto fail = [&]() noexcept {
            (void)owner.hide();
            owner.latch_fault();
            return false;
        };
        if (!owner.hide() || !current()) return fail();
        auto send = [&](bool data, const std::uint8_t* bytes, unsigned count) noexcept {
            if (!current() || !owner.data_mode(data) || !current()) return false;
            alignas(4) std::array<std::uint8_t, 16> scratch{};
            for (unsigned i = 0; i < count; ++i)
                scratch[i] = bytes[i];
            spi_transaction_t transaction{};
            transaction.length = count * 8;
            transaction.tx_buffer = scratch.data();
            return spi_device_polling_transmit(device, &transaction) == ESP_OK && current();
        };
        for (const auto& cmd : panel_commands) {
            if (!send(false, &cmd.code, 1) || (cmd.size && !send(true, cmd.data.data(), cmd.size)))
                return fail();
            if (cmd.wait_ms && (!owner.delay_ms(cmd.wait_ms) || !current())) return fail();
        }
        return current() || fail();
    }

private:
    bool used_{};
};
}  // namespace meshable::native_pager
