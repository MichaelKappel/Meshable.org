#pragma once
#include <array>
#include <cstdint>

// Semantic colour tokens shared by every Meshable screen. Screens say what a
// row means (its Role) and which section they belong to (a tone: one of the
// eight hues); only the device theme decides how that looks. State is never
// shown by colour alone: focus adds a rail, a tinted fill and a chevron, edit
// adds an underline and caret, warnings keep their "!" or words in the text,
// and every chip carries words or an icon beside its colour.
namespace meshable::ui {
using Pixel = std::uint16_t;  // RGB565
constexpr Pixel rgb(unsigned r, unsigned g, unsigned b) noexcept {
    return static_cast<Pixel>(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3));
}
// a weighted toward b by w/256, per channel (RGB565 in and out).
constexpr Pixel mix(Pixel a, Pixel b, unsigned w) noexcept {
    const unsigned ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    const unsigned br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    const unsigned r = (ar * (256 - w) + br * w) / 256, g = (ag * (256 - w) + bg * w) / 256,
                   bl = (ab * (256 - w) + bb * w) / 256;
    return static_cast<Pixel>((r << 11) | (g << 5) | bl);
}

enum class Role : std::uint8_t {
    text,    // ordinary content
    strong,  // emphasised content in the section hue (a pairing code, a key fact)
    muted,   // secondary content, explanations
    warn,    // needs attention; text also says why
    title,   // screen title band, filled with the section hue
    saver,   // title band while Energy Saver is on (amber)
    focus,   // the item Select acts on (Navigate)
    edit,    // the field keys type into (Edit)
    hint,    // key hints at the bottom, keys drawn as keycaps
    code,    // a strip of a QR code (qr_rows.hpp), not text
    picture  // a strip of a map (picture.hpp), not text
};

struct Style {
    Pixel ink, fill;
    Pixel rail;      // left rail colour when rail is set
    bool rail_on;    // focus: rail on the left edge
    bool underline;  // edit: 2 px line in the section hue at the bottom
    bool hairline;   // hint: 1 px separator at the top
};

struct Theme {
    Pixel surface, raised, text, muted, accent, warn;
    std::array<Pixel, 8> hues;  // mint, sky, violet, pink, amber, coral, green, cyan
    constexpr Pixel hue(std::uint8_t h) const noexcept { return hues[h & 7]; }
    // Focus rows and my chat bubbles: the hue at about 22 % over the surface.
    constexpr Pixel tint(std::uint8_t h) const noexcept { return mix(surface, hue(h), 56); }
    constexpr Pixel field() const noexcept { return mix(raised, text, 18); }  // edit row fill
    constexpr Pixel bubble_in() const noexcept {
        return mix(surface, hue(1), 40);
    }  // their bubbles
    constexpr Pixel keycap() const noexcept { return muted; }
    constexpr Style style(Role role, std::uint8_t tone = 0) const noexcept {
        switch (role) {
            case Role::strong:
                return {hue(tone), surface, 0, false, false, false};
            case Role::muted:
                return {muted, surface, 0, false, false, false};
            case Role::hint:
                return {muted, surface, raised, false, false, true};
            case Role::warn:
                return {warn, surface, 0, false, false, false};
            case Role::title:
                return {surface, hue(tone), 0, false, false, false};
            case Role::saver:
                return {surface, warn, 0, false, false, false};
            case Role::focus:
                return {text, tint(tone), hue(tone), true, false, false};
            case Role::edit:
                return {text, field(), hue(tone), false, true, false};
            case Role::text:
            case Role::code:
            case Role::picture:
                break;
        }
        return {text, surface, 0, false, false, false};
    }
};

// The shipped dark theme. Base values are the ones both devices used before
// v0.1.218; the eight hues are bright enough that each reaches at least 7:1
// as ink on the surface and with the surface as ink on a hue-filled chip or
// band (checked in test_ui).
inline constexpr Theme night{
    rgb(11, 17, 23),
    rgb(25, 36, 45),
    rgb(233, 242, 245),
    rgb(151, 171, 184),
    rgb(142, 224, 183),
    rgb(255, 195, 74),
    {rgb(142, 224, 183), rgb(128, 200, 255), rgb(196, 168, 255), rgb(255, 150, 205),
     rgb(255, 195, 74), rgb(255, 135, 120), rgb(136, 224, 120), rgb(96, 222, 222)}};
}  // namespace meshable::ui
