// Maps on the device (v0.1.255): unpacking, PNG tiles, one-file maps, the
// viewer that draws a part of one, and the page around it. The packed data
// comes from Python's zlib and the PMTiles project's own library
// (tools/map_vectors.py).
#include "check.hpp"
#include "map_card.hpp"
#include "map_vectors.hpp"
#include "meshable/contacts/map_page.hpp"
#include "meshable/ui/render.hpp"
#include "town_map.hpp"
#include <random>
#include <set>

using namespace meshable;
using namespace meshable::map;
namespace v = map_vectors;
namespace {

using Bytes = std::vector<std::uint8_t>;
template <std::size_t N>
Bytes bytes(const unsigned char (&d)[N]) {
    return Bytes(d, d + N);
}

// ---- unpacking ------------------------------------------------------------------------
void unpacking() {
    const auto text = bytes(v::text);
    Bytes out(text.size() + 10);
    const auto same = [&](std::size_t n) {
        return n == text.size() && std::equal(text.begin(), text.end(), out.begin());
    };
    const auto fixed = bytes(v::text_fixed), stored = bytes(v::text_stored),
               packed = bytes(v::text_gzip);
    CHECK(same(Inflate::raw(fixed.data(), fixed.size(), out.data(), out.size())));
    CHECK(same(Inflate::zlib(stored.data(), stored.size(), out.data(), out.size())));
    CHECK(same(Inflate::gzip(packed.data(), packed.size(), out.data(), out.size())));
    // Exactly enough room, and one byte too little.
    CHECK(same(Inflate::gzip(packed.data(), packed.size(), out.data(), text.size())));
    CHECK(!Inflate::gzip(packed.data(), packed.size(), out.data(), text.size() - 1));
    CHECK(!Inflate::zlib(stored.data(), stored.size(), out.data(), text.size() - 1));
    CHECK(!Inflate::raw(fixed.data(), fixed.size(), out.data(), text.size() - 1));
    // Every cut-off beginning is refused, whatever it was packed with.
    for (std::size_t n = 0; n < fixed.size(); ++n)
        CHECK(!Inflate::raw(fixed.data(), n, out.data(), out.size()));
    for (std::size_t n = 0; n + 8 < packed.size(); ++n)
        CHECK(!Inflate::gzip(packed.data(), n, out.data(), out.size()));
    for (std::size_t n = 0; n + 4 < stored.size(); n += 7)
        CHECK(!Inflate::zlib(stored.data(), n, out.data(), out.size()));
    // A gzip head with a name, a comment, an extra part and a check sum.
    Bytes rich(packed.begin(), packed.begin() + 10);
    rich[3] = 4 | 8 | 16 | 2;
    for (const char c : std::string("\x03\x00xyzmap.bin\0words\0\x01\x02", 21))
        rich.push_back(static_cast<std::uint8_t>(c));
    rich.insert(rich.end(), packed.begin() + 10, packed.end());
    CHECK(same(Inflate::gzip(rich.data(), rich.size(), out.data(), out.size())));
    rich.assign(packed.begin(), packed.begin() + 10);
    rich[3] = 4;
    rich.insert(rich.end(), {0x2c, 0x01});
    rich.resize(rich.size() + 300, 0x55);
    rich.insert(rich.end(), packed.begin() + 10, packed.end());
    CHECK(same(Inflate::gzip(rich.data(), rich.size(), out.data(), out.size())));
    // Heads that are none.
    auto bad = packed;
    bad[2] = 7;
    CHECK(!Inflate::gzip(bad.data(), bad.size(), out.data(), out.size()));
    bad = stored;
    bad[1] ^= 1;
    CHECK(!Inflate::zlib(bad.data(), bad.size(), out.data(), out.size()));
    // A kind of block that does not exist, codes that cannot be, a way back
    // beyond the beginning.
    for (const Bytes& b : {Bytes{0x07}, Bytes{0x05, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
                           Bytes{0x05, 0, 0, 0, 0, 0, 0, 0}, Bytes{0x01, 5, 0, 5, 0},
                           Bytes{0x63, 0x00, 0x42, 0x00}, Bytes{}})
        CHECK(!Inflate::raw(b.data(), b.size(), out.data(), out.size()));
    // Any damage ends inside the buffers (the memory checkers watch).
    std::mt19937 rng(5);
    for (int i = 0; i < 4000; ++i) {
        auto x = i % 2 ? packed : fixed;
        for (int k = 0; k < 3; ++k)
            x[rng() % x.size()] = static_cast<std::uint8_t>(rng());
        const auto n = i % 2 ? Inflate::gzip(x.data(), x.size(), out.data(), out.size())
                             : Inflate::raw(x.data(), x.size(), out.data(), out.size());
        CHECK(n <= out.size());
    }
}

// ---- one tile ---------------------------------------------------------------------------
struct Tile {
    std::vector<ui::Pixel> px = std::vector<ui::Pixel>(tile_px * tile_px);
    bool ok{};
    ui::Pixel at(std::size_t x, std::size_t y) const { return px[y * tile_px + x]; }
};
Tile tile_of(Bytes file) {
    Tile t;
    Bytes work(png_work);
    t.ok = Png::tile(file.data(), file.size(), work.data(), t.px.data());
    return t;
}
ui::Pixel colour(unsigned i) {
    return ui::rgb(i * 16, 255 - i * 16, i * 8);
}
void tiles() {
    const auto four = tile_of(bytes(v::tile_4bit)), one = tile_of(bytes(v::tile_1bit)),
               two = tile_of(bytes(v::tile_2bit)), rgb = tile_of(bytes(v::tile_rgb)),
               grey = tile_of(bytes(v::tile_grey_alpha)), rgba = tile_of(bytes(v::tile_rgba));
    CHECK(four.ok && one.ok && two.ok && rgb.ok && grey.ok && rgba.ok);
    unsigned wrong = 0;
    for (std::size_t y = 0; y < tile_px; ++y)
        for (std::size_t x = 0; x < tile_px; ++x) {
            const auto n = static_cast<unsigned>(x / 16 + y / 16);
            const auto a = static_cast<unsigned>(x), b = static_cast<unsigned>(y);
            const unsigned g = (a ^ b) & 224;
            wrong += four.at(x, y) != colour(n % 16);
            wrong += one.at(x, y) != (n % 2 ? ui::rgb(255, 255, 255) : ui::rgb(0, 0, 0));
            wrong += two.at(x, y) != colour(n % 4);
            wrong += rgb.at(x, y) != ui::rgb(a & 240, b & 240, 9);
            wrong += grey.at(x, y) != ui::rgb(g, g, g);
            wrong += rgba.at(x, y) != ui::rgb(255 - (a & 224), b & 224, 7);
        }
    CHECK(wrong == 0);
    // What this device cannot show is refused: another size, sixteen bits,
    // interlaced, a kind of colour that does not exist, no picture at all.
    constexpr std::size_t width = 8 + 8 + 3, bits = 8 + 8 + 8, kind = bits + 1, lace = bits + 4;
    for (const auto& change : {std::pair<std::size_t, std::uint8_t>{width - 1, 2},
                               {bits, 16},
                               {kind, 5},
                               {kind, 7},
                               {kind, 2},
                               {lace, 1},
                               {bits, 3},
                               {0, 0}}) {
        auto x = bytes(v::tile_4bit);
        x[change.first] = change.second;
        CHECK(!tile_of(x).ok);
    }
    CHECK(!tile_of({}).ok && !tile_of(Bytes(100, 0)).ok);
    for (std::size_t n = 0; n < sizeof v::tile_4bit - 12; n += 5)
        CHECK(!tile_of(Bytes(v::tile_4bit, v::tile_4bit + n)).ok);
    std::mt19937 rng(6);
    for (int i = 0; i < 600; ++i) {
        auto x = bytes(v::tile_4bit);
        for (int k = 0; k < 2; ++k)
            x[rng() % x.size()] = static_cast<std::uint8_t>(rng());
        (void)tile_of(x);
    }
}

// The five ways a line can be written, on noise, so that every tie between
// the neighbours comes up. The writing side is the specification's text.
void lines() {
    std::mt19937 rng(8);
    const auto push = [](Bytes& b, std::uint32_t n) {
        for (int s = 24; s >= 0; s -= 8)
            b.push_back(static_cast<std::uint8_t>(n >> s));
    };
    for (const unsigned channels : {1u, 2u, 3u, 4u}) {
        const std::size_t n = tile_px * channels;
        Bytes picture(n * tile_px), raw;
        // Few values, close together: equal distances are common.
        for (auto& p : picture)
            p = static_cast<std::uint8_t>(rng() % 6 * 3);
        for (std::size_t y = 0; y < tile_px; ++y) {
            const unsigned way = static_cast<unsigned>(y % 5);
            raw.push_back(static_cast<std::uint8_t>(way));
            for (std::size_t x = 0; x < n; ++x) {
                const auto px = [&](std::size_t dx, std::size_t dy) {
                    return x < dx || y < dy ? 0 : int{picture[(y - dy) * n + x - dx]};
                };
                const int a = px(channels, 0), b = px(0, 1), c = px(channels, 1);
                const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                const int paeth = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                const int guess[] = {0, a, b, (a + b) / 2, paeth};
                raw.push_back(static_cast<std::uint8_t>(px(0, 0) - guess[way]));
            }
        }
        // Not packed at all: a zlib stream of plain blocks.
        Bytes z{0x78, 0x01};
        for (std::size_t at = 0; at < raw.size();) {
            const auto part = std::min<std::size_t>(raw.size() - at, 60000);
            z.push_back(at + part == raw.size());
            for (const auto v16 : {static_cast<unsigned>(part), ~static_cast<unsigned>(part)}) {
                z.push_back(static_cast<std::uint8_t>(v16));
                z.push_back(static_cast<std::uint8_t>(v16 >> 8));
            }
            z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(at),
                     raw.begin() + static_cast<std::ptrdiff_t>(at + part));
            at += part;
        }
        z.resize(z.size() + 4);
        Bytes file{0x89, 'P', 'N', 'G', 13, 10, 26, 10};
        const auto chunk = [&](const char* kind, const Bytes& data) {
            push(file, static_cast<std::uint32_t>(data.size()));
            for (int i = 0; i < 4; ++i)
                file.push_back(static_cast<std::uint8_t>(kind[i]));
            file.insert(file.end(), data.begin(), data.end());
            push(file, 0);
        };
        Bytes head;
        push(head, tile_px);
        push(head, tile_px);
        for (const unsigned h : {8u,
                                 channels == 1   ? 0u
                                 : channels == 2 ? 4u
                                 : channels == 3 ? 2u
                                                 : 6u,
                                 0u, 0u, 0u})
            head.push_back(static_cast<std::uint8_t>(h));
        chunk("IHDR", head);
        chunk("IDAT", z);
        chunk("IEND", {});
        const auto t = tile_of(file);
        CHECK(t.ok);
        unsigned wrong = 0;
        for (std::size_t y = 0; y < tile_px; ++y)
            for (std::size_t x = 0; x < tile_px; ++x) {
                const auto* p = &picture[(y * tile_px + x) * channels];
                const bool grey = channels < 3;
                wrong += t.at(x, y) != ui::rgb(p[0], p[grey ? 0 : 1], p[grey ? 0 : 2]);
            }
        CHECK(wrong == 0);
        // A sixth way does not exist.
        auto odd = file;
        odd[8 + 25 + 8 + 2 + 5] = 5;
        CHECK(!tile_of(odd).ok);
    }
}

// ---- one-file maps ------------------------------------------------------------------------
void archives() {
    // The numbers the specification gives.
    CHECK(tile_number(0, 0, 0) == 0 && tile_number(1, 0, 0) == 1 && tile_number(1, 0, 1) == 2 &&
          tile_number(1, 1, 1) == 3 && tile_number(1, 1, 0) == 4 && tile_number(2, 0, 0) == 5 &&
          tile_number(12, 3423, 1763) == 19078479);
    // The curve visits every tile of a zoom step once.
    std::set<std::uint64_t> seen;
    for (std::uint32_t x = 0; x < 32; ++x)
        for (std::uint32_t y = 0; y < 32; ++y)
            seen.insert(tile_number(5, x, y));
    CHECK(seen.size() == 1024 && *seen.begin() == 341 && *seen.rbegin() == 341 + 1023);

    sim::MapCard card;
    card.put("few", v::archive_few);
    card.put("split", v::archive_split);
    card.put("plain", v::archive_plain);
    Archive a;
    Archive::Tile t{};
    REQUIRE(card.open("few"));
    CHECK(a.begin(card) && a.about().kind == Archive::Kind::png);
    CHECK(a.about().least == 0 && a.about().most == 2);
    CHECK(a.about().low.lat == -850000000 && a.about().low.lon == -1800000000 &&
          a.about().high.lat == 850000000 && a.about().high.lon == 1800000000);
    CHECK(a.find(card, 0, 0, 0, t) && t.size > 500);
    const auto first = t;
    CHECK(a.find(card, 1, 1, 1, t) && t.at != first.at);
    // Sixteen tiles that are one picture.
    std::set<std::uint32_t> at;
    for (std::uint32_t x = 0; x < 4; ++x)
        for (std::uint32_t y = 0; y < 4; ++y) {
            CHECK(a.find(card, 2, x, y, t));
            at.insert(t.at);
        }
    CHECK(at.size() == 1);
    CHECK(!a.find(card, 3, 0, 0, t));

    for (const char* name : {"split", "plain"}) {
        REQUIRE(card.open(name));
        CHECK(a.begin(card) && a.about().least == 9 && a.about().most == 9);
        unsigned there = 0, wrong = 0;
        for (std::uint32_t x = 115; x < 155; ++x)
            for (std::uint32_t y = 175; y < 205; ++y) {
                const bool has = x >= 120 && x < 150 && y >= 180 && y < 200 && (x + y) % 3;
                const bool found = a.find(card, 9, x, y, t);
                wrong += found != has;
                if (!found || there++ % 40) continue;
                Bytes b(t.size);
                CHECK(card.read(t.at, b.data(), b.size()));
                const auto picture = tile_of(b);
                CHECK(picture.ok && picture.at(0, 0) == colour((x * 7 + y * 3) % 5));
            }
        CHECK(there == 400 && wrong == 0);
    }
    // Not such a map, or one we cannot read: another version, packed another
    // way, pictures of another kind, larger than a card can hold.
    const auto broken = [&](std::size_t i, std::uint8_t value) {
        auto x = bytes(v::archive_few);
        x[i] = value;
        card.files["x"] = x;
        CHECK(card.open("x"));
        return !a.begin(card);
    };
    CHECK(broken(0, 'X') && broken(7, 2) && broken(97, 3) && broken(12, 1) && broken(16, 0));
    CHECK(broken(100, 9) && broken(101, 40));
    CHECK(!broken(99, 3) && a.about().kind == Archive::Kind::other);
    CHECK(!broken(98, 2) && a.about().kind == Archive::Kind::other);
    CHECK(!broken(99, 1) && a.about().kind == Archive::Kind::streets);
    card.files["x"] = Bytes(50, 1);
    CHECK(card.open("x") && !a.begin(card));
    std::mt19937 rng(7);
    for (int i = 0; i < 3000; ++i) {
        auto x = i % 2 ? bytes(v::archive_split) : bytes(v::archive_plain);
        const std::size_t head = i % 3 ? 127 : x.size() - 2500;
        for (int k = 0; k < 3; ++k)
            x[8 + rng() % (head - 8)] = static_cast<std::uint8_t>(rng());
        card.files["x"] = x;
        CHECK(card.open("x"));
        if (!a.begin(card)) continue;
        for (std::uint32_t k = 0; k < 6; ++k)
            if (a.find(card, a.about().least, 120 + 5 * k, 180 + 3 * k, t)) CHECK(t.size != 0);
    }
}

// Directories written by hand, each wrong in one place only.
constexpr std::size_t head = 127, tiles_at = 4000;
void directories() {
    sim::MapCard card;
    Archive a;
    Archive::Tile t{};
    constexpr std::size_t directory_max = Archive::directory_max;
    // Zoom 1 has the tiles 1 to 4. `size` is what the head says of the list.
    const auto map = [&](const Bytes& list, std::size_t size, std::size_t file_size = tiles_at) {
        Bytes f(file_size);
        std::memcpy(f.data(), "PMTiles", 7);
        f[7] = 3;
        const auto put = [&f](std::size_t at, std::size_t n) {
            for (int i = 0; i < 4; ++i)
                f[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(n >> 8 * i);
        };
        put(8, head);
        put(16, size);
        put(40, head + 1000);  // where the further lists begin
        put(56, tiles_at);
        f[97] = 1;
        f[98] = 1;
        f[99] = 2;
        f[100] = f[101] = 1;
        std::copy(list.begin(), list.end(), f.begin() + head);
        card.files["x"] = f;
        CHECK(card.open("x"));
        return a.begin(card);
    };
    const auto has = [&](const Bytes& list, std::uint32_t x, std::uint32_t y) {
        return map(list, list.size()) && a.find(card, 1, x, y, t);
    };
    // Two entries: number 1 for two tiles, 300 bytes at 0; number 4, 5 bytes, right behind.
    const Bytes good{2, 1, 3, 2, 1, 0xac, 2, 5, 1, 0};
    CHECK(has(good, 0, 0) && t.at == tiles_at && t.size == 300);
    CHECK(has(good, 0, 1) && t.at == tiles_at && t.size == 300);
    CHECK(!has(good, 1, 1));
    CHECK(has(good, 1, 0) && t.at == tiles_at + 300 && t.size == 5);
    // Cut off anywhere it does not answer with something made up.
    for (std::size_t n = 0; n + 1 < good.size(); ++n)
        if (has(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)), 1, 0))
            CHECK(false);
    // More entries than bytes, no entries, nothing "right behind" the first,
    // a tile of no size, a number that never ends.
    CHECK(!has({40, 1, 3, 2, 1, 5, 5, 1, 0}, 0, 0) && !has({0, 1, 1, 5, 1}, 0, 0));
    CHECK(!has({1, 1, 1, 5, 0}, 0, 0) && !has({1, 1, 1, 0, 1}, 0, 0));
    CHECK(has({1, 1, 1, 5, 1}, 0, 0) && !has({1, 1, 1, 5, 0x81}, 0, 0));
    CHECK(!has({1, 1, 1, 0x85}, 0, 0));
    // The largest place and size a card can have, and one more.
    const Bytes far{1, 1, 1, 5, 0x80, 0x80, 0x80, 0x80, 8},
        farther{1, 1, 1, 5, 0x81, 0x80, 0x80, 0x80, 8};
    CHECK(has(far, 0, 0) && t.at == tiles_at + 0x7fffffffu && !has(farther, 0, 0));
    CHECK(has({1, 1, 1, 0xff, 0xff, 0xff, 0xff, 7, 1}, 0, 0) && t.size == 0x7fffffffu);
    CHECK(!has({1, 1, 1, 0x80, 0x80, 0x80, 0x80, 8, 1}, 0, 0));
    // The list may end with the file, and be as long as we read, not longer.
    Bytes long_list(directory_max + 1);
    std::copy(good.begin(), good.end(), long_list.begin());
    CHECK(map(good, good.size(), head + good.size()) && a.find(card, 1, 0, 0, t));
    CHECK(map(good, good.size() + 1, head + good.size()) && !a.find(card, 1, 0, 0, t));
    CHECK(map(long_list, directory_max, head + directory_max + 1) && a.find(card, 1, 0, 0, t));
    CHECK(map(long_list, directory_max + 1, head + directory_max + 1) && !a.find(card, 1, 0, 0, t));
    // One further list, then one that leads nowhere but to itself.
    auto deep = Bytes{1, 1, 0, 5, 1};
    deep.resize(1005);
    std::copy_n(Bytes{1, 1, 1, 9, 1}.begin(), 5, deep.begin() + 1000);
    CHECK(map(deep, 5) && a.find(card, 1, 0, 0, t) && t.size == 9 && t.at == tiles_at);
    std::copy_n(Bytes{1, 1, 0, 5, 1}.begin(), 5, deep.begin() + 1000);
    CHECK(map(deep, 5) && !a.find(card, 1, 0, 0, t));
    std::copy_n(Bytes{1, 1, 0, 0, 1}.begin(), 5, deep.begin());
    CHECK(map(deep, 5) && !a.find(card, 1, 0, 0, t));
}

// ---- the viewer -----------------------------------------------------------------------------
// The card service's part, without its thread.
unsigned draw(Viewer& w, sim::MapCard& card, unsigned most = 200) {
    unsigned jobs = 0;
    while (jobs < most && w.take()) {
        CHECK(!w.take());  // it is with the task now
        w.work(card);
        w.done();
        CHECK(card.closed());
        ++jobs;
    }
    return jobs;
}
constexpr places::Point chicago{418781000, -876298000};

void viewer() {
    CHECK(view_of(places::Point{1, 0}, 0) == (View{0, 128, 127}) ||
          view_of(places::Point{1, 0}, 0) == (View{0, 128, 128}));
    const auto c = view_of(chicago, 14);
    CHECK(c.x / 256 == 4203 && c.y / 256 == 6089);  // the tile the web's maps use there
    const auto back = point_of(c);
    CHECK(places::distance(back, chicago) < 10);
    CHECK(std::abs(metres_per_px(c) - 7.115) < 0.01);
    CHECK(view_of(places::Point{900000000, 1800000000}, 3).x == 2047 &&
          view_of(places::Point{900000000, 0}, 3).y == 0);

    static Viewer w;
    sim::MapCard card;
    CHECK(w.maps() == Viewer::Maps::no_card && !w.take());
    w.open(320, 176);
    w.show(view_of(chicago, 9));
    CHECK(!w.take());  // no card
    w.card_in();
    CHECK(w.maps() == Viewer::Maps::looking);
    CHECK(draw(w, card) == 1 && w.maps() == Viewer::Maps::none && !w.base());
    // Found where Meshable, Meshtastic and MeshCore devices keep them.
    card.put("MESHABLE/MAPS/town.PMTiles", v::archive_split);
    card.put("maps/world/world.pmtiles", v::archive_few);
    card.put("maps/osm/9/131/190.png", v::tile_2bit);
    card.put("tiles/3/1/2.png", v::tile_4bit);
    card.put("notes.txt", v::text);
    card.files["broken.pmtiles"] = Bytes(400, 7);
    card.files["._town.pmtiles"] = Bytes(400, 7);
    w.card_in();
    w.show({9, 131 * 256 + 128, 190 * 256 + 128});
    const auto jobs = draw(w, card);
    CHECK(jobs >= 4 && w.maps() == Viewer::Maps::some && w.base() && !w.working());
    unsigned least = 99, most = 0;
    CHECK(w.range(chicago, least, most) && least == 0 && most == 9);
    // Pixel by pixel: the tile of the town, and for a gap in it (131 + 190 is a
    // multiple of three) the tile of the folder.
    const auto px = [&](int x, int y) { return w.base()[y * 320 + x]; };
    CHECK((131 + 190) % 3 == 0 && px(160, 88) == colour(((160 - 32) / 16 + (88 + 40) / 16) % 4));
    CHECK(
        px(10, 88) ==
        colour((130 * 7 + 190 * 3 + (10 + 224) / 16 + (88 + 40) / 16) % 5 == (130 * 7 + 190 * 3) % 5
                   ? 0
                   : ((130 * 7 + 190 * 3) % 5 + (10 + 224) / 16 + (88 + 40) / 16) % 16));
    // The same view again costs nothing; a small move only what comes in.
    CHECK(!w.take());
    const auto number = w.number();
    w.show({9, 131 * 256 + 160, 190 * 256 + 128});
    CHECK(w.working() && draw(w, card) == 1 && w.number() == number + 1);
    CHECK(px(128, 88) == colour(((160 - 32) / 16 + (88 + 40) / 16) % 4));
    // One step nearer than any map: the coarser tile, twice as large.
    w.show({10, 262 * 256 + 256, 380 * 256 + 256});
    CHECK(draw(w, card) >= 1 && w.shown().zoom == 10);
    CHECK(px(160, 88) == colour((8 + 8) % 4) && px(159, 88) == colour((7 + 8) % 4) &&
          px(160 - 32, 88) == colour((7 + 8) % 4) && px(160 - 33, 88) == colour((6 + 8) % 4));
    // Far north of the town nothing is but the grid, moved with the map.
    w.show({12, 1000 * 256, 1000 * 256});
    (void)draw(w, card);
    // (the whole-world maps end at zoom 2: too coarse to be stretched)
    CHECK(px(0, 0) == ui::grid_pixel(ui::night, 1000 * 256 - 160, 1000 * 256 - 88) &&
          px(32, 5) == ui::night.raised);
    // Around the world: west of the first tile comes the last one.
    w.show({1, 0, 256});
    (void)draw(w, card);
    CHECK(px(0, 0) != ui::night.surface && w.base());
    // The top and bottom of the world have an end.
    w.show({0, 128, 0});
    (void)draw(w, card);
    CHECK(px(5, 87) == ui::grid_pixel(ui::night, 128 - 160 + 5, -1));

    // The card goes: everything it gave goes, too.
    w.card_out();
    CHECK(!w.base() && w.maps() == Viewer::Maps::no_card && !w.take());
    // A card that fails while it is read: the picture still gets done.
    w.card_in();
    w.show({9, 131 * 256 + 128, 190 * 256 + 128});
    (void)draw(w, card, 1);
    card.broken = true;
    CHECK(draw(w, card) < 60 && w.base());
    card.broken = false;
    // Only maps of another kind.
    sim::MapCard other;
    auto jpeg = bytes(v::archive_few);
    jpeg[99] = 3;
    other.files["maps/x.pmtiles"] = jpeg;
    w.card_in();
    (void)draw(w, other);
    CHECK(w.maps() == Viewer::Maps::unusable);
    // Closed while the task is busy: the memory goes when it is done.
    w.card_in();
    w.show({2, 512, 512});
    (void)draw(w, card, 1);
    CHECK(w.take());
    w.close();
    w.work(card);
    w.done();
    CHECK(!w.base() && !w.take());
}

// Cards nobody planned for: more maps than are kept, folders that only look
// like zoom steps, a place on the very edge of a map.
void odd_cards() {
    static Viewer w;
    unsigned least = 77, most = 77;
    w.open(320, 176);
    w.show(view_of(chicago, 9));
    {
        sim::MapCard many;
        for (int i = 0; i < 30; ++i)
            many.put("MESHABLE/MAPS/" + std::to_string(i) + ".pmtiles", v::archive_split);
        many.put("maps/z/3/1/2.png", v::tile_2bit);
        w.card_in();
        CHECK(!w.range(chicago, least, most) && least == 77);  // not looked at yet
        (void)draw(w, many);
        CHECK(w.maps() == Viewer::Maps::some && w.base());
        CHECK(w.range(chicago, least, most) && least == 9 && most == 9);
    }
    {
        sim::MapCard folders;
        for (const char* step : {"5", "12", "7x", "x7", "23", "100000000000", "-3"})
            folders.put("maps/osm/" + std::string(step) + "/1/2.png", v::tile_2bit);
        w.card_in();
        (void)draw(w, folders);
        CHECK(w.range(chicago, least, most) && least == 5 && most == 12);
        w.card_in();
        folders.files.erase("maps/osm/5/1/2.png");
        folders.files.erase("maps/osm/12/1/2.png");
        (void)draw(w, folders);
        CHECK(w.maps() == Viewer::Maps::none && !w.range(chicago, least, most));
    }
    {
        sim::MapCard one;
        one.put("map.pmtiles", v::archive_split);
        w.card_in();
        (void)draw(w, one);
        Archive a;
        REQUIRE(one.open("map.pmtiles"));
        CHECK(a.begin(one));
        one.close();
        const auto low = a.about().low, high = a.about().high;
        const auto in = [&](std::int32_t lat, std::int32_t lon) {
            return w.range({lat, lon}, least, most);
        };
        CHECK(in(low.lat, low.lon) && in(high.lat, high.lon));
        CHECK(!in(low.lat - 1, low.lon) && !in(low.lat, low.lon - 1) &&
              !in(high.lat + 1, high.lon) && !in(high.lat, high.lon + 1));
        places::Point middle{};
        CHECK(w.somewhere(middle) && in(middle.lat, middle.lon));
    }
    w.card_out();
    w.close();
}

// ---- the page and the picture ----------------------------------------------------------------
void page() {
    static Viewer w;
    sim::MapCard card;
    card.put("maps/world/world.pmtiles", v::archive_few);
    contacts::MapPage m;
    m.open(&w, 320, 176, chicago);
    CHECK(m.is_open() && m.view().zoom == contacts::MapPage::zoom_start);
    w.card_in();
    (void)draw(w, card);
    m.service(nullptr);
    CHECK(m.view().zoom == 4);  // two steps beyond the finest tiles
    (void)draw(w, card);
    const auto middle = m.view();
    m.zoom(true);
    CHECK(m.view() == middle);
    m.zoom(false);
    CHECK(m.view().zoom == 3 && m.view().x == middle.x / 2);
    m.zoom(true);
    CHECK(std::abs(m.view().x - middle.x) <= 1);
    m.touch(160 + 100, 88);  // a spot comes to the middle
    CHECK(m.view().x == m.view().x && std::abs(m.view().x - middle.x - 100) <= 1);
    m.zoom(false);
    const auto z = m.view().zoom;
    m.touch(165, 90);  // the middle, touched: nearer
    CHECK(m.view().zoom == z + 1);
    // Over the edge in the east, not over the poles.
    m.pan(side_px(4), 0);
    CHECK(m.view().x >= 0 && m.view().x < side_px(4));
    m.pan(0, -100000);
    CHECK(m.view().y == 0);
    m.pan(0, 100000);
    CHECK(m.view().y == side_px(m.view().zoom) - 1);
    // Straight above or beside the middle is not the middle.
    for (const auto& [x, y] : {std::pair<int, int>{160, 88 - 25}, {160 - 25, 88}, {160, 88 + 80}}) {
        m.go(chicago, 4);
        const auto from = m.view();
        m.touch(x, y);
        CHECK(m.view() == (View{from.zoom, from.x + x - 160, from.y + y - 88}));
    }

    // Marks: who is there, who is outside, and the chosen one with a name.
    clocks::Fix here{};
    here.at = chicago;
    m.go(chicago, 4);
    const contacts::MapPage::Person people[] = {
        {"Alex Kim", spot_of({428781000, -876298000})},
        {"Sam", spot_of({-338688000, 1512093000})},  // Sydney
        {"Robin Longname", spot_of(chicago)}};
    (void)draw(w, card);
    const auto& p = m.picture(&here, people, 3, 2, false);
    CHECK(p.base == w.base() && p.base_x == 0 && p.credit);
    REQUIRE(p.mark_count == 4);
    CHECK(p.marks[0].kind == ui::Mark::Kind::middle && p.marks[0].x == 160 && p.marks[0].y == 88);
    CHECK(std::string(p.marks[1].text) == "AK" && p.marks[1].x == 160 && p.marks[1].y < 88);
    CHECK(std::string(p.marks[2].text) == "Robin Longn" && p.marks[2].chosen);
    CHECK(p.marks[3].kind == ui::Mark::Kind::me && p.marks[3].x == 160 && p.marks[3].y == 88);
    // The scale says what it is long.
    CHECK(std::string(p.scale) == "500 km" && p.scale_px > 60 && p.scale_px <= 96);
    CHECK(std::string(m.picture(&here, people, 3, 9, true).scale) == "200 mi" ||
          std::string(m.picture(&here, people, 3, 9, true).scale) == "500 mi");
    m.go(chicago, 4);
    // While the next one is drawn the last one moves along.
    m.pan(20, -10);
    const auto* moved = m.painted();
    CHECK(moved->base && moved->base_x == -20 && moved->base_y == 10);
    const auto before = moved->number();
    m.pan(1, 0);
    CHECK(m.painted()->number() != before);

    // Painted in strips it is the same as at once, on both devices.
    const auto& picture = m.picture(&here, people, 3, 2, false);
    for (const auto* tier : {&ui::deck, &ui::pager_legible}) {
        const std::size_t rows = tier == &ui::deck ? 13 : 8, width = tier->width;
        ui::Page page{};
        page.title.set(ui::Role::title, "Map");
        page.hint.set(ui::Role::hint, "Q: back");
        page.picture = &picture;
        ui::Screen s{};
        ui::layout(page, rows, s);
        CHECK(s.count == rows && s.rows[0].role == ui::Role::title &&
              s.rows[1].role == ui::Role::picture && s.rows[rows - 2].role == ui::Role::picture &&
              s.rows[rows - 1].role == ui::Role::hint);
        std::vector<ui::Pixel> whole(width * tier->cell_h), strips(whole.size());
        unsigned coloured = 0;
        for (std::size_t r = 1; r + 1 < rows; ++r) {
            const std::string_view text(s.rows[r].text.data());
            ui::render_row(*tier, ui::night, text, s.rows[r].role, 0, tier->cell_h, whole.data(), 0,
                           &picture);
            for (std::size_t y = 0; y < tier->cell_h; y += 4)
                ui::render_row(*tier, ui::night, text, s.rows[r].role, y,
                               std::min<std::size_t>(4, tier->cell_h - y),
                               strips.data() + y * width, 0, &picture);
            CHECK(whole == strips);
            for (const auto px : whole)
                coloured += px != ui::night.surface && px != ui::night.raised;
        }
        CHECK(coloured > 10000);
        // Without the picture the row is empty, not garbage.
        ui::render_row(*tier, ui::night, s.rows[1].text.data(), ui::Role::picture, 0, tier->cell_h,
                       whole.data());
        CHECK(std::all_of(whole.begin(), whole.end(),
                          [](ui::Pixel px) { return px == ui::night.surface; }));
        // Each row knows which it is, and changes with the picture.
        CHECK(ui::picture_row_of(s.rows[3].text.data()) == 2);
        const auto row = s.rows[3];
        auto other = picture;
        other.marks[1].x += 1;
        page.picture = &other;
        ui::layout(page, rows, s);
        CHECK(row.text != s.rows[3].text);
    }
    m.close();
    CHECK(!w.base() && !m.painted()->base);

    // Without any map: the first place that is known, at a walker's scale.
    contacts::MapPage bare;
    bare.open(nullptr, 480, 162, {});
    bare.service(nullptr);
    CHECK(bare.view().zoom == contacts::MapPage::zoom_min);
    bare.service(&here);
    CHECK(bare.view() == view_of(chicago, contacts::MapPage::zoom_start));
    const auto& plain = bare.picture(&here, people, 0, 9, false);
    CHECK(!plain.base && !plain.credit && std::string(plain.scale) == "500 m");
    // It goes along with a walker, but not for every step.
    here.at.lon += 20000;
    bare.service(&here);
    CHECK(bare.view() == view_of(chicago, contacts::MapPage::zoom_start));
    here.at.lon += 200000;
    bare.service(&here);
    CHECK(bare.view() == view_of(here.at, contacts::MapPage::zoom_start));
    // Until it is moved by hand.
    bare.pan(500, 0);
    const auto held = bare.view();
    here.at.lon += 400000;
    bare.service(&here);
    CHECK(bare.view() == held);
    for (int i = 0; i < 30; ++i)
        bare.zoom(true);
    CHECK(bare.view().zoom == zoom_max);
    for (int i = 0; i < 30; ++i)
        bare.zoom(false);
    CHECK(bare.view().zoom == contacts::MapPage::zoom_min);
}

// The scale and the marks, whatever part of the world is shown.
void marks() {
    contacts::MapPage m;
    m.open(nullptr, 320, 176, places::Point{10000, 10000});
    for (const std::int32_t lat : {10000, 418781000, -665000000, 840000000})
        for (unsigned zoom = contacts::MapPage::zoom_min; zoom <= zoom_max; ++zoom)
            for (const bool miles : {false, true}) {
                m.go({lat, 10000}, zoom);
                const auto& p = m.picture(nullptr, nullptr, 0, 0, miles);
                double n = 0;
                char unit[4]{};
                REQUIRE(std::sscanf(p.scale, "%lf %3s", &n, unit) == 2);
                const std::string u = unit;
                CHECK(u == "m" || u == "km" || u == "ft" || u == "mi");
                CHECK((u == "ft" || u == "mi") == miles);
                const double metres = n * (u == "m"    ? 1
                                           : u == "km" ? 1000
                                           : u == "ft" ? 0.3048
                                                       : 1609.344);
                // What it says is what it is long, and there is no longer round one.
                CHECK(std::abs(p.scale_px * metres_per_px(m.view()) - metres) <=
                      metres_per_px(m.view()) + metres / 50);
                CHECK(p.scale_px <= 96 && p.scale_px >= (miles ? 18 : 37));
            }
    // Over the date line: the short way round, on either side.
    const auto seen = [&](places::Point middle, places::Point at) -> int {
        m.go(middle, 10);
        const contacts::MapPage::Person who[] = {{"Ann", spot_of(at)}};
        const auto& p = m.picture(nullptr, who, 1, 9, false);
        return p.mark_count == 2 ? p.marks[1].x : -1000;
    };
    CHECK(seen({0, 1799900000}, {1, -1799900000}) > 160 &&
          seen({0, -1799900000}, {1, 1799900000}) < 160 &&
          seen({0, -1799900000}, {1, 1799900000}) >= -20);
    // A mark half outside is still drawn; one further out is not.
    const auto at = [&](int dx, int dy) {
        m.go(chicago, 14);
        auto v = m.view();
        v.x += dx;
        v.y += dy;
        const contacts::MapPage::Person who[] = {{"Far", spot_of({-338688000, 1512093000})},
                                                 {"Ann", spot_of(point_of(v))}};
        return m.picture(nullptr, who, 2, 9, false).mark_count == 2;
    };
    CHECK(at(0, 0) && at(-175, 0) && !at(-185, 0) && at(175, 0) && !at(185, 0));
    CHECK(at(0, -103) && !at(0, -113) && at(0, 123) && !at(0, 133));
    // A walker is followed once a quarter of the picture away, not before.
    clocks::Fix here{};
    const auto stays = [&](int dx, int dy) {
        m.go(chicago, 14);
        m.follow(true);
        auto v = m.view();
        v.x += dx;
        v.y += dy;
        here.at = point_of(v);
        const auto before = m.view();
        m.service(&here);
        return m.view() == before;
    };
    CHECK(stays(78, 0) && !stays(83, 0) && stays(-78, 0) && !stays(-83, 0));
    CHECK(stays(0, 42) && !stays(0, 47) && stays(0, -42) && !stays(0, -47));
}

// A file as the website makes it, for both kinds of colours.
void from_the_website() {
    for (const auto* text : {&town_map::light, &town_map::dark}) {
        sim::MapCard card;
        card.files["MESHABLE/MAPS/map_44.43_-89.12_10km.pmtiles"] = town_map::bytes(*text);
        static Viewer w;
        w.open(480, 162);
        w.card_in();
        const places::Point town{444321000, -891234000};
        w.show(view_of(town, 14));
        (void)draw(w, card);
        unsigned least = 99, most = 0;
        CHECK(w.maps() == Viewer::Maps::some && w.range(town, least, most) && least == 12 &&
              most == 14);
        REQUIRE(w.base());
        std::set<ui::Pixel> colours(w.base(), w.base() + 480 * 162);
        const bool light = text == &town_map::light;
        const auto has = [&](unsigned r, unsigned g, unsigned b) {
            return colours.count(ui::rgb(r, g, b)) != 0;
        };
        // A house, the main road and the river, in the style's own colours.
        CHECK(light ? has(0xd3, 0xcc, 0xc0) && has(0xf0, 0xb4, 0x29)
                    : has(0x2e, 0x3f, 0x4c) && has(0xf3, 0xc2, 0x5b));
        w.show(view_of(places::Point{444255000, -891355000}, 14));
        (void)draw(w, card);
        colours = {w.base(), w.base() + 480 * 162};
        CHECK(light ? has(0x8f, 0xc4, 0xe8) : has(0x1c, 0x58, 0x7a));
        CHECK(!light || !colours.count(ui::night.raised));  // the tiles leave no gap
        w.card_out();
        w.close();
    }
}
}  // namespace

int main() {
    unpacking();
    tiles();
    lines();
    archives();
    directories();
    viewer();
    odd_cards();
    page();
    marks();
    from_the_website();
    return meshable_test::summary("test_map");
}
