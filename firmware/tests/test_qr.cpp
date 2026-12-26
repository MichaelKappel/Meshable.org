// QR codes for join links (v0.1.249): the encoder against codes made by an
// independent program, the strips both devices paint, and what the app puts
// in a code, read back from the painted pixels.
#include "check.hpp"
#include "contacts_sim.hpp"
#include "mesh_air.hpp"
#include "meshable/contacts/join.hpp"
#include "meshable/ui/render.hpp"
#include <optional>
#include <string>
#include <vector>

using namespace meshable;
using namespace meshable::contacts;
using namespace sim;
namespace qr = meshable::ui::qr;

namespace {
std::string sample(std::size_t n) {
    static const std::string base =
        "https://meshable.org/join#0123456789abcdefghijklmnopqrstuvwxyz-_"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string s;
    while (s.size() < n)
        s += base;
    return s.substr(0, n);
}
struct Format {
    bool medium{};
    unsigned mask{};
};
Format format(const qr::Code& c) {
    unsigned w = 0;
    for (unsigned i = 0; i < 15; ++i) {
        const bool dark = i < 6    ? c.at(8, i)
                          : i == 6 ? c.at(8, 7)
                          : i == 7 ? c.at(8, 8)
                          : i == 8 ? c.at(7, 8)
                                   : c.at(14 - i, 8);
        w |= static_cast<unsigned>(dark) << i;
    }
    w ^= 0x5412u;
    return {(w >> 13) == 0, (w >> 10) & 7u};
}
// Reads a code without error correction: what a phone sees when nothing is dirty.
std::string read(const qr::Code& c) {
    const std::size_t version = (c.size - 17u) / 4u;
    const auto f = format(c);
    const auto& v = qr::detail::table[version - 1];
    const auto level = f.medium ? v.medium : v.low;
    const qr::detail::Frame frame{version, c.size};
    std::vector<std::uint8_t> words;
    unsigned byte = 0, have = 0;
    bool up = true;
    for (int right = c.size - 1; right > 0; right -= 2, up = !up) {
        if (right == 6) right = 5;
        for (std::size_t step = 0; step < c.size; ++step)
            for (int j = 0; j < 2; ++j) {
                const auto x = static_cast<std::size_t>(right - j);
                const auto y = up ? c.size - 1 - step : step;
                if (frame.reserved(x, y)) continue;
                byte = byte << 1 | (c.at(x, y) != qr::detail::masked(f.mask, x, y) ? 1u : 0u);
                if (++have == 8) {
                    words.push_back(static_cast<std::uint8_t>(byte));
                    byte = have = 0;
                }
            }
    }
    CHECK(words.size() == v.codewords);
    const std::size_t total = qr::detail::data_bytes(v, level), blocks = level.blocks;
    std::vector<std::vector<std::uint8_t>> parts(blocks);
    std::size_t at = 0;
    for (std::size_t i = 0; at < total; ++i)
        for (std::size_t b = 0; b < blocks; ++b)
            if (i < total / blocks || b >= blocks - total % blocks) parts[b].push_back(words[at++]);
    std::vector<std::uint8_t> data;
    for (const auto& p : parts)
        data.insert(data.end(), p.begin(), p.end());
    const auto nibble = [&](std::size_t i) { return data[i / 2] >> (i % 2 ? 0 : 4) & 15; };
    CHECK(nibble(0) == 4);
    std::size_t n = 0, pos = 1;
    for (std::size_t i = 0; i < (version < 10 ? 2u : 4u); ++i)
        n = n << 4 | static_cast<std::size_t>(nibble(pos++));
    std::string out;
    for (std::size_t i = 0; i < n; ++i, pos += 2)
        out += static_cast<char>(nibble(pos) << 4 | nibble(pos + 1));
    return out;
}

// Paints a screen the way a device does, in strips of `step` scanlines, and
// reads the code back from the middle of each module.
std::optional<qr::Code> from_pixels(const ui::Screen& s, const ui::Tier& tier, std::size_t step,
                                    std::size_t size) {
    std::vector<ui::Pixel> panel(std::size_t{tier.width} * s.count * tier.cell_h);
    for (std::size_t r = 0; r < s.count; ++r)
        for (std::size_t y = 0; y < tier.cell_h; y += step)
            ui::render_row(tier, ui::night,
                           std::string_view(s.rows[r].text.data(), s.rows[r].text.size()),
                           s.rows[r].role, y, std::min(step, tier.cell_h - y),
                           panel.data() + (r * tier.cell_h + y) * tier.width, s.tone);
    const ui::Pixel white = ui::rgb(255, 255, 255), black = ui::rgb(0, 0, 0);
    const auto pixel = [&](std::size_t x, std::size_t y) { return panel[y * tier.width + x]; };
    // The light square: its left edge, top (below the title) and side.
    const std::size_t top = tier.cell_h;
    std::size_t left = 0;
    while (left < tier.width && pixel(left, top) != white)
        ++left;
    std::size_t side = 0;
    while (left + side < tier.width && pixel(left + side, top) == white)
        ++side;
    if (!side || left != (tier.width - side) / 2) return std::nullopt;
    std::size_t margin = 0;
    while (margin < side && pixel(left + margin, top + margin) == white)
        ++margin;
    const std::size_t px = (side - 2 * margin) / size;
    if (margin < 3 * px || px < 3 || size * px + 2 * margin != side) return std::nullopt;
    qr::Code c{};
    c.size = static_cast<std::uint8_t>(size);
    for (std::size_t y = 0; y < size * px; ++y)
        for (std::size_t x = 0; x < size * px; ++x) {
            const auto p = pixel(left + margin + x, top + margin + y);
            if (p != white && p != black) return std::nullopt;
            if (x % px == 0 && y % px == 0) c.set(x / px, y / px, p == black);
            if (c.at(x / px, y / px) != (p == black)) return std::nullopt;  // whole modules
        }
    for (std::size_t x = 0; x < side; ++x)  // light all around
        if (pixel(left + x, top + side - 1) != white) return std::nullopt;
    return c;
}

// Text length, modules per side, level, mask and CRC-32 of the modules as
// '0' and '1', row by row, made with the Python package qrcode 8 for the same
// text, version, level and mask.
struct Golden {
    std::size_t text, size;
    bool medium;
    unsigned mask;
    std::uint32_t crc;
};
constexpr Golden golden[] = {
    {1, 21, true, 1, 0xb703f336},    {14, 21, true, 2, 0x78d1a7e5},
    {15, 21, false, 3, 0x34ceef05},  {17, 21, false, 3, 0x4b5e6910},
    {18, 25, true, 6, 0x3d9e1016},   {26, 25, true, 2, 0x76d28822},
    {32, 25, false, 3, 0x66178082},  {33, 29, true, 3, 0x533e05e4},
    {42, 29, true, 2, 0x20698376},   {53, 29, false, 3, 0x36a46195},
    {62, 33, true, 2, 0x2ba9bd52},   {78, 33, false, 6, 0x978ef125},
    {84, 37, true, 4, 0xd34cd9d0},   {106, 37, false, 2, 0x0af66f7a},
    {107, 41, false, 5, 0xb857441f}, {122, 41, false, 2, 0x07ab7d6a},
    {134, 41, false, 2, 0xcff8df10}, {135, 45, false, 2, 0x751524fd},
    {152, 45, false, 3, 0x3047945e}, {154, 45, false, 2, 0x2cff10de},
    {155, 49, false, 2, 0x05ada185}, {180, 49, false, 7, 0x2130b087},
    {192, 49, false, 5, 0x83ef00f6}, {193, 53, false, 2, 0x0250eb4a},
    {213, 53, false, 2, 0x332044e0}, {230, 53, false, 2, 0xf22cf645},
    {231, 57, false, 2, 0xc4503b4a}, {271, 57, false, 4, 0xc32acae7},
};

void the_encoder_matches_an_independent_one() {
    qr::Code c{};
    for (const auto& g : golden) {
        const auto text = sample(g.text);
        CHECK(qr::encode(text, c) && c.size == g.size);
        const auto f = format(c);
        CHECK(f.medium == g.medium && f.mask == g.mask);
        std::string modules;
        for (std::size_t y = 0; y < c.size; ++y)
            for (std::size_t x = 0; x < c.size; ++x)
                modules += c.at(x, y) ? '1' : '0';
        CHECK(crc32(reinterpret_cast<const std::uint8_t*>(modules.data()), modules.size()) ==
              g.crc);
        CHECK(read(c) == text);
    }
    for (std::size_t n = 1; n <= 271; ++n)
        CHECK(qr::encode(sample(n), c) && read(c) == sample(n));
    std::string bytes;  // any byte, not only text
    for (int i = 0; i < 256; ++i)
        bytes += static_cast<char>(i);
    CHECK(qr::encode(bytes, c) && read(c) == bytes);
    CHECK(!qr::encode("", c) && c.size == 0);
    CHECK(!qr::encode(sample(272), c) && c.size == 0);
}

void strips_paint_the_whole_code() {
    qr::Code c{};
    for (const auto* tier : {&ui::pager_legible, &ui::deck}) {
        const std::size_t rows = tier == &ui::deck ? 13 : 8;
        for (const std::size_t n : {17u, 32u, 53u, 78u, 106u, 134u, 154u, 192u, 230u, 271u}) {
            CHECK(qr::encode(sample(n), c));
            ui::Page page{};
            page.title.set(ui::Role::title, "Scan to join");
            page.add(ui::Role::text, "Too large");
            page.code = &c;
            ui::Screen s{};
            ui::layout(page, rows, s);
            CHECK(s.count == rows && std::string(s.rows[0].text.data()) == "Scan to join");
            if (tier == &ui::pager_legible && n > 192) {  // more than one row's text can carry
                for (std::size_t r = 0; r < rows; ++r)
                    CHECK(s.rows[r].role != ui::Role::code);
                CHECK(std::string(s.rows[1].text.data()) == "Too large");
                continue;
            }
            for (const std::size_t step : {std::size_t{1}, std::size_t{4}, std::size_t{16}}) {
                const auto seen = from_pixels(s, *tier, step, c.size);
                CHECK(seen && seen->bits == c.bits);
            }
            // Rows compare as text: no zero byte inside, so nothing is cut.
            for (std::size_t r = 1; r < rows; ++r)
                CHECK(s.rows[r].role == ui::Role::code && s.rows[r].size() >= 6);
        }
    }
    // A damaged or empty strip paints nothing but the background.
    std::vector<ui::Pixel> out(480 * 27, 1);
    ui::render_row(ui::pager_legible, ui::night, "", ui::Role::code, 0, 27, out.data());
    for (const auto p : out)
        CHECK(p == ui::night.surface);
    const char wide[] = "\xff\xff\xff\xff\x80\x80";
    ui::render_row(ui::pager_legible, ui::night, wide, ui::Role::code, 0, 27, out.data());
    for (const auto p : out)
        CHECK(p == ui::night.surface);
}

// What the device shows, as a phone reads it: a link, or nothing.
std::string scanned(const App& app, Model model) {
    const auto& tier = model == Model::pager ? ui::pager_legible : ui::deck;
    ui::Screen s{};
    app.draw(s);
    for (std::size_t size = 21; size <= 57; size += 4)
        if (const auto c = from_pixels(s, tier, 4, size))
            if (static_cast<std::size_t>(static_cast<unsigned char>(s.rows[1].text[0]) & 127u) ==
                size)
                return read(*c);
    return {};
}
Saved someone() {
    Saved s{};
    s.has_identity = s.setup_done = true;
    s.id[0] = 0x42;
    s.id[15] = 7;
    s.name.assign("Mike Kappel's Pager2");  // as long as names get
    s.settings.meshtastic = {1, meshtastic::long_fast, 0};
    return s;
}
// A device with a radio that starts as this person.
struct Owner : Device {
    MeshAir ether;
    mesh::Node node{ether.add()};
    Owner(Air& air, Model model, const Saved& s)
        : Device(air, 0x10, model, model == Model::pager ? pager_keys : deck_keys) {
        app.attach_lora(&node);
        app.set_rows(model == Model::pager ? 8 : 13);
        std::uint8_t b[saved_max];
        const auto n = encode(s, b, sizeof b);
        CHECK(n > 0);
        store.bytes.assign(b, b + n);
        app.show();
        tick();
    }
};

void the_app_shows_a_join_link() {
    for (const Model model : {Model::pager, Model::tdeck_plus}) {
        Air air;
        const bool pager = model == Model::pager;
        Owner a(air, model, someone());
        // The public channel: nothing secret in it, so no question.
        CHECK(a.choose("My network") && a.choose("Show a code to invite people"));
        CHECK(a.app.tag_stage() == App::TagStage::code && a.shows("Scan to join"));
        CHECK(a.shows(pager ? "ALT: back" : "Left: back"));
        auto j = parse_join_url(scanned(a.app, model));
        REQUIRE(j);
        CHECK(j->key == Join::Key::public_key && j->has_contact && j->id == someone().id &&
              j->name == someone().name && j->meshtastic == someone().settings.meshtastic);
        a.key(Key::back);
        CHECK(a.app.view() == App::View::network && scanned(a.app, model).empty());

        // A private network: the key only on purpose, "No" first.
        auto s = someone();
        s.channel.name.assign("Family11byt");
        s.channel.key_size = 32;
        for (std::size_t i = 0; i < 32; ++i)
            s.channel.key[i] = static_cast<std::uint8_t>(200 - i);
        Owner b(air, model, s);
        CHECK(b.choose("My network") && b.choose("Show a code to invite people"));
        CHECK(b.app.tag_stage() == App::TagStage::key_choice);
        CHECK(b.shows("Put your network key in the code?") && b.shows("anyone who scans it"));
        b.key(Key::select);
        j = parse_join_url(scanned(b.app, model));
        CHECK(j && j->key == Join::Key::withheld && j->channel.name == s.channel.name);
        b.key(Key::select);  // done
        CHECK(b.app.view() == App::View::network);
        CHECK(b.choose("Show a code to invite people"));
        b.key(Key::up);
        b.key(Key::select);
        const auto link = scanned(b.app, model);
        CHECK(link.size() <= 192);  // the longest link still fits the Pager
        j = parse_join_url(link);
        CHECK(j && j->key == Join::Key::included && j->channel.key == s.channel.key);
        b.key(Key::back);
        CHECK(b.choose("Show a code to invite people"));
        b.key(Key::back);  // from the question
        CHECK(b.app.view() == App::View::network);

        // No region, nothing to join: not offered.
        auto none = someone();
        none.settings.meshtastic = {};
        Owner c(air, model, none);
        CHECK(c.choose("My network") && !c.shows("Show a code"));
    }
}
}  // namespace

int main() {
    the_encoder_matches_an_independent_one();
    strips_paint_the_whole_code();
    the_app_shows_a_join_link();
    return meshable_test::summary("qr");
}
