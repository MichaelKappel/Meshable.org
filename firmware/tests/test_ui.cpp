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
        ui::render_row(tier, ui::night, std::string_view(s.rows[r].text.data(), ui::page_cols), s.rows[r].role, 0,
                       tier.cell_h, px.data() + r * tier.cell_h * tier.width);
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

std::string_view row(const ui::Screen& s, std::size_t r) { return s.rows[r].text.data(); }
bool shows(const ui::Screen& s, std::string_view text) {
    for (std::size_t r = 0; r < s.count; ++r)
        if (row(s, r).find(text) != std::string_view::npos) return true;
    return false;
}

double luminance(ui::Pixel p) {
    auto lin = [](double c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    const double r = ((p >> 11) << 3) / 255.0, g = (((p >> 5) & 63) << 2) / 255.0, b = ((p & 31) << 3) / 255.0;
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
    for (std::size_t x = 0; x < 12; ++x) descends |= ui::legible.ink('g', x, 21);
    CHECK(descends);
    // Unsupported bytes draw the '?' glyph on both fonts.
    for (std::size_t y = 0; y < 24; ++y)
        for (std::size_t x = 0; x < 12; ++x) CHECK(ui::legible.ink(7, x, y) == ui::legible.ink('?', x, y));
}

void renderer() {
    // T-Deck regression: every glyph column is drawn (v0.1.213 lost the left one).
    std::vector<ui::Pixel> px(320 * 16);
    ui::render_row(ui::deck, ui::night, "H", ui::Role::text, 0, 16, px.data());
    for (std::size_t y = 1; y <= 14; ++y) {
        CHECK(px[y * 320 + 1] == ui::night.text && px[y * 320 + 5] == ui::night.text);
        CHECK(px[y * 320 + 0] == ui::night.surface && px[y * 320 + 6] == ui::night.surface);
    }
    // Legible focus: rail, top and bottom border on the 27 px row; the '>' becomes the rail.
    px.assign(480 * 27, 0);
    ui::render_row(ui::pager_legible, ui::night, "> Message", ui::Role::focus, 0, 27, px.data());
    CHECK(px[0] == ui::night.accent && px[26 * 480 + 200] == ui::night.accent && px[13 * 480 + 479] == ui::night.accent);
    CHECK(px[13 * 480 + 3] == ui::night.accent && px[13 * 480 + 6] == ui::night.raised);
    bool marker = false;  // no '>' glyph pixels in column 0 beyond the rail
    for (std::size_t y = 1; y < 26; ++y)
        for (std::size_t x = 4; x < 12; ++x) marker |= px[y * 480 + x] == ui::night.accent;
    CHECK(!marker);
    // Edit is the inverse of text, distinct from focus without colour alone.
    ui::render_row(ui::pager_legible, ui::night, "> hi_", ui::Role::edit, 0, 27, px.data());
    CHECK(px[1 * 480 + 300] == ui::night.accent && px[0] == ui::night.accent);
    bool ink = false;
    for (std::size_t y = 6; y < 21; ++y)
        for (std::size_t x = 12; x < 48; ++x) ink |= px[y * 480 + x] == ui::night.surface;
    CHECK(ink);
    // Scanlines past the cell are surface; strips match a whole-row paint.
    std::vector<ui::Pixel> whole(480 * 27), part(480 * 4);
    ui::render_row(ui::pager_legible, ui::night, "Freq 906.875 MHz", ui::Role::strong, 0, 27, whole.data());
    for (std::size_t first = 0; first < 27; first += 4) {
        ui::render_row(ui::pager_legible, ui::night, "Freq 906.875 MHz", ui::Role::strong, first, 4, part.data());
        for (std::size_t i = 0; i < part.size(); ++i) {
            const auto y = first + i / 480;
            CHECK(part[i] == (y < 27 ? whole[y * 480 + i % 480] : ui::night.surface));
        }
    }
    // Every role's ink on its fill clears WCAG AA with margin (computed, sRGB).
    double least = 100;
    for (auto role : {ui::Role::text, ui::Role::strong, ui::Role::muted, ui::Role::warn, ui::Role::title,
                      ui::Role::saver, ui::Role::focus, ui::Role::edit, ui::Role::hint}) {
        const auto s = ui::night.style(role);
        least = std::min(least, contrast(s.ink, s.fill));
    }
    CHECK(least >= 7.0);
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
    CHECK(s.rows[1].text[39] == '^' && row(s, 1).find("line 2") == 0);
    // Footers are pinned above the hint; bottom keeps the newest lines.
    p.anchor = ui::Page::none;
    p.bottom = true;
    p.add_footer(ui::Role::edit, "> draft_");
    ui::layout(p, 5, s);
    CHECK(row(s, 3) == "> draft_" && s.rows[3].role == ui::Role::edit && row(s, 2).find("line 3") == 0);
    // The reader's scroll is clamped to what exists.
    p.scroll = -100;
    ui::layout(p, 5, s);
    CHECK(row(s, 1).find("line 0") == 0 && s.hidden_above == 0 && s.rows[2].text[39] == 'v');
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
    CHECK(shows(s, "Does the other screen show this code?") && shows(s, "Only say yes if both codes match."));
    CHECK(row(s, 7) == "Y or Enter: yes   N or ALT: no" && !s.hidden_above && !s.hidden_below);
    shot("pager_code", ui::pager_legible, s, 0x4ed4b990);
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
    CHECK(row(s, 0) == "Settings differ: Pager 3F10" && shows(s, "Switch to their settings? Only if legal"));
    CHECK(shows(s, "902-928 MHz.") && s.hidden_above > 0 && s.rows[1].text[39] == '^');
    CHECK(row(s, 7) == "Y: switch   N: keep mine");
    shot("pager_compare", ui::pager_legible, s, 0x78b5526e);
    for (int i = 0; i < 10; ++i) b.key(Key::up);
    s = screen(b);
    CHECK(s.hidden_above == 0 && shows(s, "Meshtastic: differs") && s.rows[6].text[39] == 'v');
    b.key(Key::down);
    CHECK(screen(b).hidden_above == 1);  // one press, one line: no overshoot to unwind
    b.key(Key::character, 'n');
    // Home: title band, focused item with rail, mismatch footer, key hint.
    b.key(Key::back);
    b.key(Key::back);
    for (int i = 0; i < 10; ++i) b.key(Key::up);
    s = screen(b);
    CHECK(row(s, 0) == "Bluetooth contacts" && s.rows[0].role == ui::Role::title);
    CHECK(shows(s, "Pager 3F10") && s.rows[6].role == ui::Role::warn && row(s, 6) == "! = radio settings differ");
    CHECK(row(s, 7) == "Wheel: move  Enter: open  ALT: back");
    std::size_t focused = 0;
    for (std::size_t r = 1; r < 6; ++r) focused += s.rows[r].role == ui::Role::focus;
    CHECK(focused == 1);
    shot("pager_home", ui::pager_legible, s, 0x678a8581);
    // Chat: newest at the bottom, delivery line and the draft (Edit) pinned.
    CHECK(b.choose("Pager 3F10"));
    b.key(Key::select);
    b.type("On my way, see you at 10:42");
    b.key(Key::select);
    b.tick();
    a.tick();
    b.type("hi");
    s = screen(b);
    CHECK(shows(s, "Me: On my way, see you at 10:42") && row(s, 6) == "> hi_" && s.rows[6].role == ui::Role::edit);
    shot("pager_chat", ui::pager_legible, s, 0xba262853);
}

void deck_screens() {
    Air air;
    Device d(air, 0x20, Model::tdeck_plus, contacts::deck_keys);
    d.app.set_extra("Notes (RAM only)");
    d.app.set_extra2("Set up SD card");
    d.app.show();
    d.tick();
    auto s = screen(d);
    CHECK(s.count == 13 && shows(s, "  Notes (RAM only)") && shows(s, "  Set up SD card"));
    shot("deck_home", ui::deck, s, 0xb619781d);
    // The second extra item reports once and hands control back to the host.
    CHECK(d.choose("Set up SD card"));
    CHECK(!d.app.active() && d.app.take_extra2() && !d.app.take_extra2() && !d.app.take_extra());
    // Hidden when the host clears it; the list stays consistent.
    d.app.set_extra2(nullptr);
    d.app.show();
    CHECK(!d.shows("Set up SD card") && d.shows("Notes (RAM only)"));
}
}  // namespace

int main() {
    fonts();
    renderer();
    layout_rules();
    pager_legible_screens();
    deck_screens();
    return meshable_test::summary("ui");
}
