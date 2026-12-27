// Shared UI foundation: fonts, theme, renderer, page layout, and screenshot
// goldens of real Bluetooth contacts screens on both device tiers.
// MESHABLE_SCREENSHOTS=<dir> also writes each screenshot as a PPM for review.
#include "check.hpp"
#include "contacts_sim.hpp"
#include "meshable/ui/page.hpp"
#include "meshable/ui/render.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace meshable;
using sim::Air;
using sim::Device;
using contacts::App;
using contacts::Key;
using contacts::Model;

namespace {
std::uint32_t fnv(const std::vector<ui::Pixel>& px) {
    std::uint32_t h = 2166136261u;
    for (const auto p : px) {
        h ^= p;
        h *= 16777619u;
    }
    return h;
}

// Paints laid-out rows exactly as a device does, footer left as surface.
std::vector<ui::Pixel> paint(const ui::Tier& tier, const ui::Screen& s) {
    std::vector<ui::Pixel> px(std::size_t{tier.width} * tier.height, ui::night.surface);
    for (std::size_t r = 0; r < s.count && r < tier.rows; ++r)
        ui::render_row(tier, ui::night, std::string_view(s.rows[r].text.data()), s.rows[r].role, 0,
                       tier.cell_h, px.data() + r * tier.cell_h * tier.width, s.tone);
    return px;
}

void dump(const char* name, const ui::Tier& tier, const std::vector<ui::Pixel>& px) {
    const char* dir = std::getenv("MESHABLE_SCREENSHOTS");
    if (!dir) return;
    const std::string path = std::string(dir) + "/" + name + ".ppm";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%u %u\n255\n", tier.width, tier.height);
        for (const auto p : px) {
            const unsigned char rgb[3] = {static_cast<unsigned char>((p >> 11) << 3),
                                          static_cast<unsigned char>(((p >> 5) & 63) << 2),
                                          static_cast<unsigned char>((p & 31) << 3)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
}

// A screenshot golden: any pixel change fails until the hash is updated on purpose.
void shot(const char* name, const ui::Tier& tier, const ui::Screen& s, std::uint32_t expected) {
    const auto px = paint(tier, s);
    dump(name, tier, px);
    const auto h = fnv(px);
    if (h != expected) std::printf("screenshot %s: 0x%08x (expected 0x%08x)\n", name, h, expected);
    CHECK(h == expected);
}

// A row as a reader sees it (markup dropped).
std::string row(const ui::Screen& s, std::size_t r) {
    char out[ui::line_bytes + 1];
    ui::plain(s.rows[r].text.data(), out, sizeof out);
    return out;
}
bool shows(const ui::Screen& s, std::string_view text) {
    for (std::size_t r = 0; r < s.count; ++r)
        if (row(s, r).find(text) != std::string::npos) return true;
    return false;
}

double luminance(ui::Pixel p) {
    auto lin = [](double c) {
        return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double r = ((p >> 11) << 3) / 255.0, g = (((p >> 5) & 63) << 2) / 255.0,
                 b = ((p & 31) << 3) / 255.0;
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}
double contrast(ui::Pixel a, ui::Pixel b) {
    double x = luminance(a), y = luminance(b);
    if (x < y) std::swap(x, y);
    return (x + 0.05) / (y + 0.05);
}

void fonts() {
    // The compact font is the original 5x7 alphabet, one pixel in, doubled vertically.
    for (unsigned c = 32; c <= 126; ++c)
        for (std::size_t y = 0; y < 16; ++y)
            for (std::size_t x = 0; x < 8; ++x) {
                const bool want = y >= 1 && y <= 14 && x >= 1 && x <= 5 &&
                                  (ui::compact5x7[c - 32][(y - 1) / 2] & (16u >> (x - 1)));
                CHECK(ui::compact.ink(static_cast<unsigned char>(c), x, y) == want);
            }
    // Spleen 12x24: capitals rows 4-18 (15 px), 2 px stems, descenders below.
    for (std::size_t y = 0; y < 24; ++y) {
        const bool cap = y >= 4 && y <= 18;
        CHECK(ui::legible.ink('H', 1, y) == cap && ui::legible.ink('H', 2, y) == cap);
        CHECK(ui::legible.ink('H', 9, y) == cap && ui::legible.ink('H', 10, y) == cap);
        CHECK(!ui::legible.ink('H', 0, y) && !ui::legible.ink('H', 11, y));
    }
    bool descends = false;
    for (std::size_t x = 0; x < 12; ++x)
        descends |= ui::legible.ink('g', x, 21);
    CHECK(descends);
    // Unsupported bytes draw the '?' glyph on both fonts.
    for (std::size_t y = 0; y < 24; ++y)
        for (std::size_t x = 0; x < 12; ++x)
            CHECK(ui::legible.ink(7, x, y) == ui::legible.ink('?', x, y));
}

void renderer() {
    // T-Deck: Spleen 8x16 'H' (stems in glyph columns 0-1 and 5-6), drawn
    // one pixel in from the left edge; every glyph column is drawn.
    std::vector<ui::Pixel> px(320 * 16);
    ui::render_row(ui::deck, ui::night, "H", ui::Role::text, 0, 16, px.data());
    for (std::size_t y = 2; y <= 11; ++y) {
        CHECK(px[y * 320 + 1] == ui::night.text && px[y * 320 + 2] == ui::night.text);
        CHECK(px[y * 320 + 6] == ui::night.text && px[y * 320 + 7] == ui::night.text);
        CHECK(px[y * 320 + 0] == ui::night.surface && px[y * 320 + 8] == ui::night.surface);
    }
    // Legible focus: hue rail, tinted fill, and a chevron in place of '>'.
    px.assign(480 * 27, 0);
    ui::render_row(ui::pager_legible, ui::night, "> Message", ui::Role::focus, 0, 27, px.data());
    const auto rail = ui::night.hue(ui::mint), tint = ui::night.tint(ui::mint);
    CHECK(px[0] == rail && px[13 * 480 + 3] == rail && px[26 * 480] == rail);
    CHECK(px[13 * 480 + 479] == tint && px[26 * 480 + 200] == tint && tint != ui::night.surface);
    bool chevron = false;  // the chevron is drawn in the rail colour beside the rail
    for (std::size_t y = 6; y < 22; ++y)
        for (std::size_t x = 5; x < 14; ++x)
            chevron |= px[y * 480 + x] == rail;
    CHECK(chevron);
    // Another section hue changes the rail and tint, nothing else.
    ui::render_row(ui::pager_legible, ui::night, "> Message", ui::Role::focus, 0, 27, px.data(),
                   ui::violet);
    CHECK(px[0] == ui::night.hue(ui::violet) && px[13 * 480 + 479] == ui::night.tint(ui::violet));
    // Edit: field fill with an underline in the section hue (not colour alone: caret too).
    ui::render_row(ui::pager_legible, ui::night, "> hi_", ui::Role::edit, 0, 27, px.data());
    CHECK(px[1 * 480 + 300] == ui::night.field() && px[26 * 480 + 300] == rail &&
          px[25 * 480 + 300] == rail);
    // Title band: the section hue with dark ink.
    ui::render_row(ui::pager_legible, ui::night, "Contacts", ui::Role::title, 0, 27, px.data(),
                   ui::amber);
    CHECK(px[0] == ui::night.hue(ui::amber) && px[26 * 480 + 479] == ui::night.hue(ui::amber));
    bool dark = false;
    for (std::size_t y = 4; y < 20; ++y)
        for (std::size_t x = 2; x < 14; ++x)
            dark |= px[y * 480 + x] == ui::night.surface;
    CHECK(dark);
    // Scanlines past the cell are surface; strips match a whole-row paint,
    // markup included.
    const char* marked =
        "\x02 OK \x01 \x83 \x12"
        "AB\x01 \x08\x08 hi \x01\x01";
    for (const char* text : {"Freq 906.875 MHz", marked}) {
        std::vector<ui::Pixel> whole(480 * 27), part(480 * 4);
        ui::render_row(ui::pager_legible, ui::night, text, ui::Role::strong, 0, 27, whole.data());
        for (std::size_t first = 0; first < 27; first += 4) {
            ui::render_row(ui::pager_legible, ui::night, text, ui::Role::strong, first, 4,
                           part.data());
            for (std::size_t i = 0; i < part.size(); ++i) {
                const auto y = first + i / 480;
                CHECK(part[i] == (y < 27 ? whole[y * 480 + i % 480] : ui::night.surface));
            }
        }
    }
    // Every role's ink on its fill reaches 7:1 in every section hue (computed, sRGB).
    double least = 100;
    for (std::uint8_t tone = 0; tone < ui::hue_count; ++tone)
        for (auto role :
             {ui::Role::text, ui::Role::strong, ui::Role::muted, ui::Role::warn, ui::Role::title,
              ui::Role::saver, ui::Role::focus, ui::Role::edit, ui::Role::hint}) {
            const auto st = ui::night.style(role, tone);
            least = std::min(least, contrast(st.ink, st.fill));
        }
    CHECK(least >= 7.0);
    // Chips (dark ink on each hue), coloured ink on the surface, text in both
    // bubbles, and keycaps: all at least 7:1.
    for (std::uint8_t h = 0; h < ui::hue_count; ++h) {
        CHECK(contrast(ui::night.surface, ui::night.hue(h)) >= 7.0);
        CHECK(contrast(ui::night.text, ui::night.tint(h)) >= 7.0);
    }
    CHECK(contrast(ui::night.text, ui::night.bubble_in()) >= 7.0);
    CHECK(contrast(ui::night.surface, ui::night.keycap()) >= 7.0);
}

// Inline markup: chips, avatars, icons and bubbles are zero-width codes that
// never change the 40-column grid, survive as plain words, and paint fills.
void markup() {
    using namespace meshable::ui;
    const std::string row =
        std::string("> ") + mk::ok + " BT ON " + mk::end + " " + ic::plus + " Pair";
    CHECK(visible(row.c_str()) == 2 + 7 + 1 + 1 + 5);
    char out[64];
    plain(row.c_str(), out, sizeof out);
    CHECK(std::string(out) == ">  BT ON  Pair");  // the icon goes with its following space
    // Line clips by visible columns, keeping markup.
    Line l{};
    std::string wide(1, mk::ok);
    wide += std::string(45, 'x');
    l.set(Role::text, wide.c_str());
    CHECK(l.columns() == page_cols && static_cast<unsigned char>(l.text[0]) == 0x02);
    // spread: right part flush to the last column, left clipped first.
    spread(l, Role::title, (std::string(1, ic::people) + " Contacts").c_str(), "87% ");
    CHECK(l.columns() == page_cols);
    plain(l.text.data(), out, sizeof out);
    CHECK(std::string(out).find("Contacts") == 0 &&
          std::string(out).rfind("87% ") + 4 == std::string(out).size());
    // title_band: the time before the battery, unless the title needs the room.
    for (const std::size_t n : {std::size_t{26}, std::size_t{27}}) {
        Line t{};
        t.set(Role::title, std::string(n, 'T').c_str());
        title_band(t, Role::title, "10:04 AM", "87% ");
        plain(t.text.data(), out, sizeof out);
        CHECK(std::string(out) ==
              std::string(n, 'T') + (n == 26 ? " 10:04 AM 87% " : "         87% "));
        CHECK(t.columns() == page_cols);
    }
    Line bare{};
    bare.set(Role::title, "Time");
    title_band(bare, Role::saver, "", "SAVER 100% CHG ");
    plain(bare.text.data(), out, sizeof out);
    CHECK(std::string(out).rfind("SAVER 100% CHG ") == page_cols - 15 && bare.role == Role::saver);
    // Colour marks take bytes but no columns: nothing of it may be cut for them.
    const auto marked = [](const char* text) {
        std::string m;
        for (; *text; ++text)
            m += {mk::ok, *text};
        return m;
    };
    bare.set(Role::title, "Time");
    title_band(bare, Role::title, marked("10:04 AM").c_str(), marked("SAVER 100% CHG ").c_str());
    plain(bare.text.data(), out, sizeof out);
    CHECK(std::string(out) == "Time" + std::string(12, ' ') + "10:04 AM SAVER 100% CHG ");
    // para wraps at word boundaries.
    Page p{};
    CHECK(para(p, Role::text, "Anyone nearby with Meshtastic can read it and also reply to it.") ==
          2);
    CHECK(std::string(p.body[0].text.data()) == "Anyone nearby with Meshtastic can read" &&
          std::string(p.body[1].text.data()) == "it and also reply to it.");
    // A green chip fills its cells (inset), with dark ink; plain text stays green-free.
    std::vector<Pixel> px(480 * 27);
    const std::string chip = std::string(" ") + mk::ok + " ON " + mk::end;
    render_row(pager_legible, night, chip, Role::text, 0, 27, px.data());
    CHECK(px[13 * 480 + 2 + 12 + 2] == night.hue(green) && px[0] == night.surface &&
          px[13 * 480 + 300] == night.surface);
    CHECK(px[1 * 480 + 2 + 12 + 6] == night.surface);  // inset: not the full cell height
    // Keycaps: hint rows draw "Enter" as a chip and hide the colon.
    render_row(pager_legible, night, " Enter: open", Role::hint, 0, 27, px.data());
    CHECK(px[23 * 480 + 2 + 12 + 2] == night.keycap());  // below the glyph, inside the chip
    bool colon = false;
    for (std::size_t y = 4; y < 22; ++y)
        for (std::size_t x = 2 + 6 * 12 + 4; x < 2 + 7 * 12; ++x)
            colon |= px[y * 480 + x] == night.muted;  // past the 3 px chip pad
    CHECK(!colon);
    // Bubbles: tinted fill; doubled codes round the first and last rows.
    const std::string bubble = std::string(1, mk::out) + mk::out + " hi " + mk::end + mk::end;
    render_row(pager_legible, night, bubble, Role::text, 0, 27, px.data(), violet);
    CHECK(px[13 * 480 + 2 + 12] == night.tint(violet) && px[0 * 480 + 2 + 12] == night.surface);
    // Icons draw in the span's ink on both sizes.
    render_row(pager_legible, night, std::string(1, ic::check), Role::strong, 0, 27, px.data(),
               sky);
    bool icon = false;
    for (std::size_t i = 0; i < px.size(); ++i)
        icon |= px[i] == night.hue(sky);
    CHECK(icon);
    std::vector<Pixel> small(320 * 16);
    render_row(deck, night, std::string(1, ic::bt), Role::strong, 0, 16, small.data(), pink);
    icon = false;
    for (auto v : small)
        icon |= v == night.hue(pink);
    CHECK(icon);
    // Avatars: stable hue per name, two initials.
    char two[3];
    initials("alex kim", two);
    CHECK(std::string(two) == "AK" && hue_of("Alex") == hue_of("Alex") &&
          hue_of("Alex") < hue_count);
    initials("Sam", two);
    CHECK(std::string(two) == "SA");
}

void layout_rules() {
    ui::Page p;
    p.title.set(ui::Role::title, "Title");
    p.hint.set(ui::Role::text, "hint");
    for (int i = 0; i < 4; ++i) {
        char t[8];
        std::snprintf(t, sizeof t, "line %d", i);
        p.add(ui::Role::text, t);
        p.gap();
    }
    ui::Screen s;
    // Room enough: spacing kept, nothing hidden, hint styled as a hint.
    ui::layout(p, 13, s);
    CHECK(s.count == 13 && row(s, 1) == "line 0" && row(s, 2).empty() && row(s, 3) == "line 1");
    CHECK(!s.hidden_above && !s.hidden_below && s.rows[12].role == ui::Role::hint);
    // Tight: spacing goes before anything scrolls.
    ui::layout(p, 6, s);
    CHECK(row(s, 1) == "line 0" && row(s, 4) == "line 3" && !s.hidden_above && !s.hidden_below);
    // Tighter still: the anchor stays visible and cues mark hidden lines.
    p.anchor = 6;  // "line 3"
    ui::layout(p, 4, s);
    CHECK(row(s, 2).find("line 3") == 0 && s.hidden_above == 2 && s.hidden_below == 0);
    CHECK(row(s, 1).size() == 40 && row(s, 1)[39] == '^' && row(s, 1).find("line 2") == 0);
    // Footers are pinned above the hint; bottom keeps the newest lines.
    p.anchor = ui::Page::none;
    p.bottom = true;
    p.add_footer(ui::Role::edit, "> draft_");
    ui::layout(p, 5, s);
    CHECK(row(s, 3) == "> draft_" && s.rows[3].role == ui::Role::edit &&
          row(s, 2).find("line 3") == 0);
    // The reader's scroll is clamped to what exists.
    p.scroll = -100;
    ui::layout(p, 5, s);
    CHECK(row(s, 1).find("line 0") == 0 && s.hidden_above == 0 && row(s, 2)[39] == 'v');
    p.scroll = 100;
    ui::layout(p, 5, s);
    CHECK(row(s, 2).find("line 3") == 0 && s.hidden_below == 0);
    // Out-of-range row counts are clamped to 4..15.
    ui::layout(p, 1, s);
    CHECK(s.count == 4);
    ui::layout(p, 40, s);
    CHECK(s.count == 15);
}

void set_region(Device& d, const char* region) {
    d.app.show();
    d.tick();
    CHECK(d.choose("My radio settings"));
    d.key(Key::select);
    CHECK(d.choose(region));
    d.key(Key::back);
}

ui::Screen screen(const Device& d) {
    ui::Screen s;
    d.app.draw(s);
    return s;
}

void pager_legible_screens() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    a.app.set_rows(ui::pager_legible.rows);
    b.app.set_rows(ui::pager_legible.rows);
    set_region(a, "US");
    set_region(b, "EU_868");
    // The pairing code: every essential line survives the move to 8 rows.
    a.app.show();
    b.app.show();
    a.tick();
    b.tick();
    a.key(Key::character, 'p');
    b.key(Key::character, 'p');
    for (int i = 0; i < 6; ++i) {
        a.tick();
        b.tick();
    }
    a.tick(App::settle_ms);
    b.tick();
    a.tick();
    REQUIRE(a.app.stage() == App::Stage::code);
    auto s = screen(a);
    CHECK(s.count == 8 && row(s, 0) == "Pair a nearby device" && shows(s, "482 913"));
    CHECK(shows(s, "Does the other screen show this code?") &&
          shows(s, "Only say yes if both codes match."));
    CHECK(row(s, 7) == " Y or Enter: yes   N or ALT: no" && !s.hidden_above && !s.hidden_below);
    shot("pager_code", ui::pager_legible, s, 0xe242e48b);
    a.key(Key::select);
    b.tick();
    b.key(Key::character, 'y');
    for (int i = 0; i < 4; ++i) {
        a.tick();
        b.tick();
    }
    REQUIRE(b.app.view() == App::View::compare);
    // Compare: the question and its legal notice stay visible; Up reveals details.
    s = screen(b);
    CHECK(row(s, 0) == "Settings differ: Pager 3F10" &&
          shows(s, "Switch to their settings? Only if legal"));
    CHECK(shows(s, "902-928 MHz.") && s.hidden_above > 0 && row(s, 1)[39] == '^');
    CHECK(row(s, 7) == " Y: switch   N: keep mine");
    shot("pager_compare", ui::pager_legible, s, 0x9f54b7fa);
    for (int i = 0; i < 10; ++i)
        b.key(Key::up);
    s = screen(b);
    CHECK(s.hidden_above == 0 && shows(s, "Meshtastic: differs") && row(s, 6)[39] == 'v');
    b.key(Key::down);
    CHECK(screen(b).hidden_above == 1);  // one press, one line: no overshoot to unwind
    b.key(Key::character, 'n');
    // Home: title band, focused item with rail, mismatch footer, key hint.
    b.key(Key::back);
    b.key(Key::back);
    for (int i = 0; i < 10; ++i)
        b.key(Key::up);
    s = screen(b);
    CHECK(row(s, 0) == "Bluetooth contacts" && s.rows[0].role == ui::Role::title);
    CHECK(shows(s, "Pager 3F10") && s.rows[6].role == ui::Role::warn &&
          row(s, 6) == "! = radio settings differ");
    CHECK(row(s, 7) == " Wheel: move  Enter: open  ALT: back");
    std::size_t focused = 0;
    for (std::size_t r = 1; r < 6; ++r)
        focused += s.rows[r].role == ui::Role::focus;
    CHECK(focused == 1);
    shot("pager_home", ui::pager_legible, s, 0xa072c9a2);
    // Chat: newest at the bottom, delivery line and the draft (Edit) pinned.
    CHECK(b.choose("Pager 3F10"));
    b.key(Key::select);
    b.type("On my way, see you at 10:42");
    b.key(Key::select);
    b.tick();
    a.tick();
    b.type("hi");
    s = screen(b);
    // My message is a right-aligned bubble; its delivery mark is an icon (green checks) beside it.
    CHECK(shows(s, "On my way, see you at 10:42") && row(s, 6) == "> hi_" &&
          s.rows[6].role == ui::Role::edit);
    bool bubble = false;
    for (std::size_t r = 1; r < 6; ++r)
        bubble |= std::string(s.rows[r].text.data()).find(ui::mk::out) != std::string::npos &&
                  row(s, r).find("On my way") > 5;
    CHECK(bubble);
    shot("pager_chat", ui::pager_legible, s, 0x3789bc63);
}

void deck_screens() {
    Air air;
    Device d(air, 0x20, Model::tdeck_plus, contacts::deck_keys);
    d.app.set_extra("Notes (RAM only)");
    using KeyLight = contacts::App::KeyLight;
    d.app.set_key_light(KeyLight::on);
    d.app.show();
    d.tick();
    auto s = screen(d);
    CHECK(s.count == 13 && shows(s, "  Notes (RAM only)") && shows(s, "  Turn keyboard light off"));
    shot("deck_home", ui::deck, s, 0x146645a2);
    // The keyboard light row reports once and the app stays where it is.
    CHECK(d.choose("Turn keyboard light off"));
    CHECK(d.app.active() && d.app.take_key_light() && !d.app.take_key_light() &&
          !d.app.take_extra());
    d.app.set_key_light(KeyLight::off);
    CHECK(d.shows("Turn keyboard light on"));
    // Hidden on a device without one; the list stays consistent.
    d.app.set_key_light(KeyLight::absent);
    CHECK(!d.shows("keyboard light") && d.shows("Notes (RAM only)"));
}
}  // namespace

int main() {
    fonts();
    renderer();
    markup();
    layout_rules();
    pager_legible_screens();
    deck_screens();
    return meshable_test::summary("ui");
}
