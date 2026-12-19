#pragma once
#include <cstdint>

// Semantic colour tokens shared by every Meshable screen. Screens say what a
// row means (its Role); only the device theme decides how that looks. State is
// never shown by colour alone: focus adds a rail and border, edit inverts the
// row, and warnings keep their "!" or words in the text itself.
namespace meshable::ui {
using Pixel = std::uint16_t;  // RGB565
constexpr Pixel rgb(unsigned r, unsigned g, unsigned b) noexcept {
    return static_cast<Pixel>(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3));
}

enum class Role : std::uint8_t {
    text,    // ordinary content
    strong,  // emphasised content (a pairing code, a key fact)
    muted,   // secondary content, explanations
    warn,    // needs attention; text also says why
    title,   // screen title band
    saver,   // title band while Energy Saver is on
    focus,   // the item Select acts on (Navigate)
    edit,    // the field keys type into (Edit)
    hint,    // key hints at the bottom
};

struct Style {
    Pixel ink, fill;
    bool frame;  // rail and border in ink colour
};

struct Theme {
    Pixel surface, raised, text, muted, accent, warn;
    constexpr Style style(Role role) const noexcept {
        switch (role) {
            case Role::strong: return {accent, surface, false};
            case Role::muted:
            case Role::hint: return {muted, surface, false};
            case Role::warn: return {warn, surface, false};
            case Role::title: return {accent, raised, false};
            case Role::saver: return {warn, raised, false};
            case Role::focus: return {accent, raised, true};
            case Role::edit: return {surface, accent, false};
            case Role::text: break;
        }
        return {text, surface, false};
    }
};

// The shipped dark theme. Values are the ones both devices already used, so
// existing screens keep their exact pixels. Computed sRGB contrast of every
// ink/fill pair is at least 7.98:1 (muted on surface).
inline constexpr Theme night{rgb(11, 17, 23),    rgb(25, 36, 45),    rgb(233, 242, 245),
                             rgb(151, 171, 184), rgb(142, 224, 183), rgb(255, 195, 74)};
}  // namespace meshable::ui
