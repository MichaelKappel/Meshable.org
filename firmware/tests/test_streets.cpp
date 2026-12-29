// Streets that the device draws itself (v0.1.259): areas and lines with soft
// edges against the plainest way to reckon them, letters at any angle, the reader
// of street data against damage of every kind, whole tiles against the pictures
// our website draws of the same data, and the viewer that shows them.
#include "check.hpp"
#include "map_card.hpp"
#include "meshable/map/viewer.hpp"
#include "street_town.hpp"
#include "town_map.hpp"
#include <functional>
#include <memory>
#include <random>
#include <set>

namespace {
using namespace meshable;
using namespace meshable::map;
using Bytes = std::vector<std::uint8_t>;

struct Rgb {
    int r, g, b;
};
Rgb rgb_of(ui::Pixel p) {
    return {(p >> 11) * 255 / 31, (p >> 5 & 63) * 255 / 63, (p & 31) * 255 / 31};
}
int apart(ui::Pixel a, ui::Pixel b) {
    const auto x = rgb_of(a), y = rgb_of(b);
    return std::abs(x.r - y.r) + std::abs(x.g - y.g) + std::abs(x.b - y.b);
}

// A sheet with walls around its memory, black, and white to paint with.
struct Sheet {
    static constexpr std::size_t wall = 64;
    std::vector<std::uint32_t> memory =
        std::vector<std::uint32_t>(brush_room / 4 + 2 * wall, 0xa5a5a5a5u);
    std::vector<ui::Pixel> pixels = std::vector<ui::Pixel>(sheet_px * sheet_px);
    std::unique_ptr<Brush> brush =
        std::make_unique<Brush>(reinterpret_cast<std::uint8_t*>(memory.data() + wall));
    static constexpr ui::Pixel white = 0xffff;
    // 0 to 1, by the red of it.
    double at(int x, int y) const {
        return (pixels[static_cast<std::size_t>(y * sheet_px + x)] >> 11) / 31.0;
    }
    void fill() { brush->fill(white, pixels.data(), sheet_px); }
    void paint() { brush->paint(white, pixels.data(), sheet_px); }
    double all() const {
        double n = 0;
        for (int y = 0; y < sheet_px; ++y)
            for (int x = 0; x < sheet_px; ++x)
                n += at(x, y);
        return n;
    }
    void clear() { std::fill(pixels.begin(), pixels.end(), ui::Pixel{0}); }
    bool walls() const {
        for (std::size_t i = 0; i < wall; ++i)
            if (memory[i] != 0xa5a5a5a5u || memory[memory.size() - 1 - i] != 0xa5a5a5a5u)
                return false;
        return true;
    }
};
struct Dot {
    double x, y;
};
void shape(Brush& b, const std::vector<Dot>& dots) {
    const auto fine = [](double v) { return static_cast<int>(std::lround(v * Brush::fine)); };
    for (std::size_t i = 0; i < dots.size(); ++i) {
        const auto &a = dots[i], &c = dots[(i + 1) % dots.size()];
        b.edge(fine(a.x), fine(a.y), fine(c.x), fine(c.y));
    }
}
bool inside(const std::vector<Dot>& dots, double x, double y) {
    bool in = false;
    for (std::size_t i = 0, j = dots.size() - 1; i < dots.size(); j = i++)
        if ((dots[i].y > y) != (dots[j].y > y) &&
            x < (dots[j].x - dots[i].x) * (y - dots[i].y) / (dots[j].y - dots[i].y) + dots[i].x)
            in = !in;
    return in;
}
// The largest and the mean difference to counting 8 x 8 points in every pixel.
struct Off {
    double most, mean;
};
Off against(const Sheet& s, const std::function<bool(double, double)>& in) {
    Off off{};
    for (int y = 0; y < sheet_px; ++y)
        for (int x = 0; x < sheet_px; ++x) {
            int n = 0;
            for (int i = 0; i < 64; ++i)
                n += in(x + (i % 8 + 0.5) / 8, y + (i / 8 + 0.5) / 8);
            const double d = std::abs(s.at(x, y) - n / 64.0);
            off.most = std::max(off.most, d);
            off.mean += d / (sheet_px * sheet_px);
        }
    return off;
}

void areas() {
    Sheet s;
    // Whole pixels are whole, half ones half.
    shape(*s.brush, {{10, 20}, {30, 20}, {30, 40.5}, {10, 40.5}});
    s.fill();
    CHECK(s.at(10, 20) == 1 && s.at(29, 39) == 1 && s.at(9, 20) == 0 && s.at(30, 20) == 0);
    CHECK(s.at(10, 19) == 0 && std::abs(s.at(20, 40) - 0.5) < 0.05 && s.at(20, 41) == 0);
    CHECK(std::abs(s.all() - 20 * 20.5) < 1);
    // Nothing is left over for the next one.
    const auto before = s.pixels;
    s.fill();
    CHECK(s.pixels == before);
    // A hole, whichever way round the lines go; two on top of each other are one.
    for (const bool turned : {false, true}) {
        s.clear();
        std::vector<Dot> outer{{50, 50}, {90, 50}, {90, 90}, {50, 90}},
            hole{{60, 60}, {60, 80}, {80, 80}, {80, 60}};
        if (turned) {
            std::reverse(outer.begin(), outer.end());
            std::reverse(hole.begin(), hole.end());
        }
        shape(*s.brush, outer);
        shape(*s.brush, hole);
        shape(*s.brush, outer.front().x == 50 && !turned
                            ? std::vector<Dot>{{85, 85}, {95, 85}, {95, 95}, {85, 95}}
                            : std::vector<Dot>{{85, 95}, {95, 95}, {95, 85}, {85, 85}});
        s.fill();
        CHECK(s.at(55, 55) == 1 && s.at(70, 70) == 0 && s.at(87, 87) == 1 && s.at(92, 92) == 1);
        CHECK(std::abs(s.all() - (1600 - 400 + 100 - 25)) < 2);
    }
    // Everything beyond the sheet: no trace of what lies beside it, and what
    // reaches over its edges is cut there.
    s.clear();
    for (const Dot by : {Dot{-300, 0}, Dot{300, 0}, Dot{0, -300}, Dot{0, 300}, Dot{-300, -300}})
        shape(*s.brush, {{10 + by.x, 10 + by.y}, {200 + by.x, 30 + by.y}, {90 + by.x, 220 + by.y}});
    s.fill();
    CHECK(s.all() == 0);
    shape(*s.brush, {{-500, -500}, {900, -500}, {900, 900}, {-500, 900}});
    s.fill();
    CHECK(s.all() == sheet_px * sheet_px);
    // Any shape at all, larger than the sheet and smaller.
    std::mt19937 rng(11);
    const auto some = [&rng](double a, double b) {
        return std::uniform_real_distribution<double>(a, b)(rng);
    };
    for (int round = 0; round < 60; ++round) {
        s.clear();
        const Dot mid{some(-40, 300), some(-40, 300)};
        const double wide = some(3, round % 3 ? 80 : 400);
        std::vector<Dot> dots;
        const int n = 3 + static_cast<int>(rng() % 20);
        for (int i = 0; i < n; ++i) {
            const double turn = 6.283185307 * (i + some(0, 0.9)) / n, far = wide * some(0.3, 1);
            dots.push_back({mid.x + std::cos(turn) * far, mid.y + std::sin(turn) * far});
        }
        shape(*s.brush, dots);
        s.fill();
        const auto off = against(s, [&](double x, double y) { return inside(dots, x, y); });
        if (off.most >= 0.17 || off.mean >= 0.0035)
            std::printf("  area %.3f %.5f\n", off.most, off.mean);
        CHECK(off.most < 0.17 && off.mean < 0.0035);
    }
    CHECK(s.walls());
}

double to_piece(Dot p, Dot a, Dot b) {
    const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    double t = l > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l : 0;
    t = std::max(0.0, std::min(1.0, t));
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}
void lines() {
    Sheet s;
    const auto line = [&s](Dot a, Dot b, double wide) {
        s.brush->line(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(b.x),
                      static_cast<float>(b.y), static_cast<float>(wide));
    };
    std::mt19937 rng(5);
    const auto some = [&rng](double a, double b) {
        return std::uniform_real_distribution<double>(a, b)(rng);
    };
    for (int round = 0; round < 80; ++round) {
        s.clear();
        Dot a{some(-60, 316), some(-60, 316)}, b{some(-60, 316), some(-60, 316)};
        if (round % 4 == 0) b = {a.x + some(-3, 3), a.y + some(-3, 3)};
        if (round % 10 == 1) b.y = a.y;
        if (round % 10 == 2) b.x = a.x;
        if (round % 20 == 3) b = a;
        const double wide = some(1, 12);
        line(a, b, wide);
        s.paint();
        const auto off =
            against(s, [&](double x, double y) { return to_piece({x, y}, a, b) <= wide / 2; });
        CHECK(off.most < 0.24 && off.mean < 0.0025);
    }
    // Two that cross are one shape: no seam, no darker spot.
    s.clear();
    line({20, 128}, {236, 128}, 5);
    line({128, 20}, {128, 236}, 5);
    s.brush->paint(blend(0, Sheet::white, 16), s.pixels.data(), sheet_px);
    CHECK(s.at(128, 128) == s.at(60, 128) && s.at(60, 128) == s.at(128, 200));
    // Thinner than a pixel: fainter, not broken.
    s.clear();
    line({10.5, 10}, {10.5, 200}, 0.5);
    s.paint();
    for (int y = 12; y < 198; ++y)
        CHECK(s.at(10, y) > 0.3 && s.at(10, y) < 0.65);
    s.paint();
    CHECK(s.walls());
}

void lettering() {
    CHECK(can_write("Main Street") && can_write("\xc3\x89glise \xc5\x81\xc3\xb3"
                                                "d\xc5\xba"));
    CHECK(can_write("\xc4\x90\xc3\xa0 N\xe1\xba\xb5ng"));  // Đà Nẵng
    CHECK(!can_write("") && !can_write("\xe6\x9d\xb1\xe4\xba\xac") &&
          !can_write("\xf0\x9f\x9a\x80"));
    // Broken text ends, and is not taken for a name that can be written.
    for (const char* broken : {"\xc3", "\xe1\xba", "\xff\xff", "a\x80"}) {
        const char* t = broken;
        int n = 0;
        while (next_sign(t))
            ++n;
        CHECK(n > 0 && n < 4 && *t == 0);
    }
    CHECK(text_width("WW", 20) > 1.8f * text_width("il", 20));
    CHECK(std::abs(text_width("Oakhollow", 20) - 2 * text_width("Oakhollow", 10)) < 0.01f);
    // An L has ink at its foot, not at its upper right; turned by a quarter it
    // lies on its side.
    Sheet s;
    const auto ink = [&s](int x0, int y0, int x1, int y1) {
        double n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                n += s.at(x, y);
        return n;
    };
    write_text(*s.brush, "L", 100, 128, 128, 1, 0);
    s.fill();
    CHECK(ink(80, 60, 128, 128) > 300 && ink(128, 60, 180, 120) < 5 &&
          ink(128, 128, 180, 180) > 100);
    const double upright = s.all();
    s.clear();
    write_text(*s.brush, "L", 100, 128, 128, 0, 1);  // read from top to bottom
    s.fill();
    CHECK(std::abs(s.all() - upright) < upright * 0.02);
    CHECK(ink(128, 80, 200, 128) > 300 && ink(140, 130, 200, 180) < 5 &&
          ink(60, 128, 128, 180) > 100);
    // A letter is not filled in: the hole of an O.
    s.clear();
    write_text(*s.brush, "O", 100, 128, 128, 1, 0);
    s.fill();
    CHECK(s.at(128, 128) == 0 && s.all() > 1000);
    CHECK(s.walls());
    // A halo makes a pale word readable on a pale street.
    Sheet page;
    std::fill(page.pixels.begin(), page.pixels.end(), ui::Pixel{0xffff});
    write_text(*page.brush, "Mill End", 14, 128, 128, 1, 0);
    page.brush->to_mask();
    const Brush::Window w{page.pixels.data(), sheet_px, sheet_px, 0, 0};
    page.brush->halo(0, w);
    page.brush->paint_in(0xffff, w);
    int dark = 0, light = 0;
    for (int y = 118; y < 140; ++y)
        for (int x = 90; x < 166; ++x)
            (page.at(x, y) < 0.3 ? dark : page.at(x, y) > 0.7 ? light : light) += 1;
    CHECK(dark > 300 && light > 150);
    // On the edge of the picture it is cut, and nothing is written beside it.
    std::vector<ui::Pixel> small(60 * 20 + 40, 0x1234);
    for (const int left : {-240, -130, -100, 0, 50})
        for (const int top : {-250, -130, -110, 0, 15}) {
            write_text(*page.brush, "Mill End", 14, 128, 128, 0.8f, 0.6f);
            page.brush->to_mask();
            const Brush::Window at{small.data() + 20, 60, 20, left, top};
            page.brush->halo(0, at);
            page.brush->paint_in(0xffff, at);
        }
    for (std::size_t i = 0; i < 20; ++i)
        CHECK(small[i] == 0x1234 && small[small.size() - 1 - i] == 0x1234);
    CHECK(page.walls());
}

// ---- the data ----------------------------------------------------------------------------
struct Tile {
    std::vector<std::uint32_t> room =
        std::vector<std::uint32_t>(StreetPainter::room / 4 + 2, 0x5a5a5a5au);
    std::unique_ptr<StreetPainter> painter =
        std::make_unique<StreetPainter>(reinterpret_cast<std::uint8_t*>(room.data() + 1));
    std::vector<ui::Pixel> pixels = std::vector<ui::Pixel>(sheet_px * sheet_px);
    std::array<StreetName, StreetPainter::names_max> names{};
    std::size_t names_size{};
    void draw(const Bytes& raw, unsigned from, unsigned zoom, std::uint32_t x, std::uint32_t y,
              const StreetLook& look = light_streets, StreetSize large = {}) {
        // In memory of exactly its size, so that a read beyond it is noticed.
        const std::unique_ptr<std::uint8_t[]> data(new std::uint8_t[raw.size()]);
        std::copy(raw.begin(), raw.end(), data.get());
        painter->tile(data.get(), raw.size(), from, zoom, x, y, look, large, pixels.data(),
                      names.data(), names_size);
        CHECK(room.front() == 0x5a5a5a5au && room.back() == 0x5a5a5a5au);
        CHECK(names_size <= names.size());
    }
    bool has(ui::Pixel p) const {
        return std::find(pixels.begin(), pixels.end(), p) != pixels.end();
    }
    const StreetName* called(const char* text) const {
        for (std::size_t i = 0; i < names_size; ++i)
            if (std::strcmp(names[i].text, text) == 0) return &names[i];
        return nullptr;
    }
};
View at_middle(unsigned zoom) {
    return view_of(town::middle, zoom);
}

void reading() {
    // Numbers of every length, and one that never ends.
    const std::uint8_t numbers[] = {5,    0xac, 2,    0xff, 0xff, 0xff, 0xff, 0x0f, 0x80, 0x80,
                                    0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01, 7};
    map::ByteRun b{numbers, numbers + sizeof numbers};
    CHECK(b.number() == 5 && b.number() == 300 && b.number() == 0xffffffffu && b.number() == 0);
    CHECK(b.number() == 7 && !b.more());
    const std::vector<std::uint8_t> endless(12, 0x80);
    map::ByteRun e{endless.data(), endless.data() + endless.size()};
    CHECK(e.number() == 0 && !e.more());
    const std::uint8_t cut[] = {0x80};
    map::ByteRun c{cut, cut + 1};
    CHECK(c.number() == 0 && !c.more());
    // What a layer says of itself and of its features.
    const auto mid = at_middle(14);
    const auto raw = town::tile(14, static_cast<unsigned>(mid.x >> 8),
                                static_cast<unsigned>(mid.y >> 8), town::full_world());
    map::ByteRun layer;
    CHECK(!find_layer({raw.data(), raw.data() + raw.size()}, "nowhere", layer));
    REQUIRE(find_layer({raw.data(), raw.data() + raw.size()}, "transportation", layer));
    std::vector<std::uint32_t> places(100);
    Layer l;
    CHECK(l.open(layer, raw.data(), places.data(), places.size()) && l.extent() == 4096);
    std::map<std::string, int> kinds;
    for (Feature f; l.next(f);) {
        const auto v = l.value(f[map::Tag::kind]);
        REQUIRE(v.is_text && f.shape == Feature::Shape::lines && f.geometry.more());
        ++kinds[std::string(reinterpret_cast<const char*>(v.text.here()), v.text.left())];
        CHECK(f[map::Tag::name] == -1 && !l.value(f[map::Tag::name]).is_text);
    }
    CHECK(kinds["primary"] == 1 && kinds["secondary"] == 1 && kinds["minor"] > 8);
    // With room for one value only: the others are not known, nothing is overrun.
    places.assign(3, 7);
    CHECK(l.open(layer, raw.data(), places.data(), 1) && places[1] == 7 && l.values() == 1);
}

// Tiles that were damaged on their way, in every place and in many ways: the
// drawing ends, stays on its sheet and reads nothing beyond them.
void damage() {
    const auto mid = at_middle(14);
    const auto x = static_cast<unsigned>(mid.x >> 8), y = static_cast<unsigned>(mid.y >> 8);
    const auto whole = town::tile(14, x, y, town::full_world());
    Tile t;
    for (std::size_t n = 0; n < whole.size(); n += 1 + n / 200)
        t.draw(Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n)), 14, 15, x * 2,
               y * 2 + 1);
    std::mt19937 rng(3);
    for (int i = 0; i < 1500; ++i) {
        auto bad = whole;
        for (int k = 1 + static_cast<int>(rng() % 8); k; --k)
            bad[rng() % bad.size()] = static_cast<std::uint8_t>(i % 3 ? rng() : i % 2 ? 0xff : 0);
        if (i % 5 == 0) bad.erase(bad.begin() + static_cast<std::ptrdiff_t>(rng() % bad.size()));
        const auto more = static_cast<unsigned>(1 + i % 4);
        t.draw(bad, 14, 14 + more, (x << more) + (rng() & 1), y << more);
    }
    Bytes noise(5000);
    for (int i = 0; i < 300; ++i) {
        for (auto& b : noise)
            b = static_cast<std::uint8_t>(rng());
        noise[0] = 0x1a;
        t.draw(noise, 14, 15, x * 2, y * 2);
    }
    // Points thrown millions of pixels away by a grid one step wide, or by none.
    for (const auto low : {std::uint8_t{0x81}, std::uint8_t{0x90}}) {
        auto wild = whole;
        const std::uint8_t grid[] = {0x28, 0x80, 0x20};  // 4096 steps
        unsigned layers = 0;
        for (auto at = wild.begin();
             (at = std::search(at, wild.end(), grid, grid + 3)) != wild.end(); ++layers) {
            at[1] = low;
            at[2] = 0;
        }
        CHECK(layers >= 8);
        t.draw(wild, 14, 18, x * 16 + 7, y * 16 + 7);
        CHECK(t.names_size == 0 && std::count(t.pixels.begin(), t.pixels.end(),
                                              light_streets.land) == sheet_px * sheet_px);
    }
    t.draw({}, 14, 15, 0, 0);
    CHECK(t.names_size == 0 && t.pixels[0] == light_streets.land &&
          t.pixels[65535] == light_streets.land);
}

// The website's own drawing of the same data. Its letters come from another
// font and stand elsewhere, so a few pixels may differ; the map itself may not.
void as_the_website() {
    for (const auto* text : {&town_map::light, &town_map::dark}) {
        const auto& look = text == &town_map::light ? light_streets : dark_streets;
        sim::MapCard card;
        card.files["x"] = town_map::bytes(*text);
        Archive a;
        REQUIRE(card.open("x") && a.begin(card));
        Tile t;
        auto work = std::make_unique<std::array<std::uint8_t, png_work>>();
        std::vector<ui::Pixel> theirs(tile_px * tile_px);
        unsigned compared = 0;
        for (const unsigned zoom : {12u, 14u}) {
            const auto mid = at_middle(zoom);
            const auto x0 = static_cast<std::uint32_t>(mid.x >> 8) - 3,
                       y0 = static_cast<std::uint32_t>(mid.y >> 8) - 3;
            for (auto y = y0; y < y0 + 7; ++y)
                for (auto x = x0; x < x0 + 7; ++x) {
                    Archive::Tile at{};
                    if (!a.find(card, zoom, x, y, at)) continue;
                    Bytes png(at.size);
                    REQUIRE(card.read(at.at, png.data(), png.size()));
                    REQUIRE(Png::tile(png.data(), png.size(), work->data(), theirs.data()));
                    t.draw(town::tile(zoom - 1, x / 2, y / 2), zoom - 1, zoom, x, y, look);
                    std::size_t far = 0;
                    double sum = 0;
                    for (std::size_t i = 0; i < theirs.size(); ++i) {
                        const int d = apart(theirs[i], t.pixels[i]);
                        sum += d;
                        far += d > 90;
                    }
                    const double share =
                        static_cast<double>(far) / static_cast<double>(theirs.size());
                    CHECK(share < 0.045 && sum / static_cast<double>(theirs.size()) < 11);
                    if (share >= 0.045 || sum / 65536 >= 11)
                        std::printf("  tile %u/%u/%u: %.3f far, %.1f mean\n", zoom, x, y, share,
                                    sum / 65536);
                    ++compared;
                }
        }
        CHECK(compared >= 20);
    }
}

void names_of_a_tile() {
    const auto mid = at_middle(16);
    const auto x = static_cast<unsigned>(mid.x >> 8), y = static_cast<unsigned>(mid.y >> 8);
    Tile t;
    std::set<std::string> all;
    for (unsigned dy = 0; dy < 12; ++dy)
        for (unsigned dx = 0; dx < 12; ++dx) {
            const auto tx = x - 6 + dx, ty = y - 7 + dy;
            t.draw(town::tile(14, tx / 4, ty / 4, town::full_world()), 14, 16, tx, ty);
            for (std::size_t i = 0; i < t.names_size; ++i) {
                const auto& n = t.names[i];
                all.insert(n.text);
                CHECK(n.x >= 0 && n.y >= 0 && n.x < 256 && n.y < 256 && n.size >= 11);
                // Streets are read from left to right, or from top to bottom.
                CHECK(!n.room || n.ux > 0 || (n.ux >= -3 && n.uy > 0) || (n.ux >= -3 && n.uy < 0));
            }
        }
    for (const char* name :
         {"Ferrybank", "Main Street", "Station Hill", "39", "10", "Hospital", "Fuel"})
        CHECK(all.count(name) == 1);
    CHECK(!all.count("Never on the map"));
    // A name in another writing is left out, one in Latin letters is taken.
    const auto one = [](std::vector<town::Tag> tags) {
        return std::vector<town::Thing>{{"place", 1, std::move(tags), {{{0.01, 0.01}}}}};
    };
    const auto own = at_middle(14);
    const auto px = static_cast<unsigned>(own.x >> 8), py = static_cast<unsigned>(own.y >> 8);
    const auto tile = [&](const std::vector<town::Thing>& w) {
        t.names_size = 0;
        for (unsigned i = 0; i < 4 && !t.names_size; ++i)
            t.draw(town::tile(14, px, py, w), 14, 15, px * 2 + (i & 1), py * 2 + (i >> 1));
    };
    tile(one({{"class", "town"}, {"name", "\xe6\x9d\xb1\xe4\xba\xac"}, {"name:latin", "Tokyo"}}));
    CHECK(t.names_size == 1 && t.called("Tokyo"));
    tile(one({{"class", "town"}, {"name", "\xe6\x9d\xb1\xe4\xba\xac"}}));
    CHECK(t.names_size == 0);
    tile(one({{"class", "town"}, {"name", std::string(60, 'a')}}));
    CHECK(t.names_size == 0);
    // More than there is room for: the important ones stay.
    std::vector<town::Thing> many;
    for (int i = 0; i < 200; ++i)
        many.push_back({"place",
                        1,
                        {{"class", i == 150 ? "city"
                                   : i % 2  ? "hamlet"
                                            : "suburb"},
                         {"name", "Place " + std::to_string(i)}},
                        {{{0.01 + i * 0.0004, 0.01}}}});
    tile(many);
    CHECK(t.names_size == StreetPainter::names_max && t.called("Place 150"));
    unsigned hamlets = 0;
    for (std::size_t i = 0; i < t.names_size; ++i)
        hamlets += (t.names[i].text[std::strlen(t.names[i].text) - 1] - '0') % 2 ? 1u : 0u;
    CHECK(hamlets < t.names_size);
}

// ---- names on a picture ------------------------------------------------------------------------
void placing() {
    Sheet s;
    std::vector<ui::Pixel> picture(480 * 200, 0);
    auto names = std::make_unique<Names>();
    const auto look = dark_streets;
    const auto name = [](const char* text, int x, int y, unsigned weight, int room = 0,
                         double turn = 0) {
        StreetName n{};
        n.x = static_cast<std::int16_t>(x);
        n.y = static_cast<std::int16_t>(y);
        n.size = 12;
        n.weight = static_cast<std::uint16_t>(weight);
        n.room = static_cast<std::int16_t>(room);
        n.ux = static_cast<std::int8_t>(127 * std::cos(turn));
        n.uy = static_cast<std::int8_t>(127 * std::sin(turn));
        std::snprintf(n.text, sizeof n.text, "%s", text);
        return n;
    };
    const auto ink = [&](int x0, int y0, int x1, int y1) {
        int n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                n += picture[static_cast<std::size_t>(y * 480 + x)] == look.text;
        return n;
    };
    const auto draw = [&](const std::vector<StreetName>& all) {
        std::fill(picture.begin(), picture.end(), ui::Pixel{0});
        names->begin(picture.data(), 480, 200, 1);
        names->add(all.data(), all.size(), 0, 0);
        names->draw(*s.brush, look);
    };
    // The more important one gets the room.
    draw({name("Little", 200, 100, 5), name("Important", 205, 103, 50)});
    CHECK(ink(150, 80, 260, 120) > 60);
    const int alone = ink(0, 0, 480, 200);
    draw({name("Important", 205, 103, 50)});
    CHECK(ink(0, 0, 480, 200) == alone);
    // One at the edge moves in.
    draw({name("Edgewater", 2, 2, 50)});
    CHECK(ink(0, 0, 80, 20) > 40 && ink(0, 0, 1, 200) == 0);
    // A street that has no room for its whole name gets a shorter one, or none.
    draw({name("North Main Street", 200, 100, 5, 75)});
    CHECK(ink(150, 80, 260, 120) > 40);
    draw({name("North Main Street", 200, 100, 5, 40)});
    CHECK(ink(0, 0, 480, 200) == 0);
    // The same street on the next tile is not named twice next to each other.
    draw({name("Elm Street", 100, 100, 5, 200), name("Elm Street", 220, 100, 5, 200)});
    CHECK((ink(60, 90, 140, 110) > 20) != (ink(180, 90, 260, 110) > 20));
    // At any angle, many of them: none is cut off, and none on another.
    std::mt19937 rng(9);
    std::vector<StreetName> all;
    for (int i = 0; i < 300; ++i)
        all.push_back(name(("Way " + std::to_string(i)).c_str(), static_cast<int>(rng() % 480),
                           static_cast<int>(rng() % 200), static_cast<unsigned>(rng() % 1000), 100,
                           (static_cast<int>(rng() % 314) - 157) / 100.0));
    draw(all);
    CHECK(ink(0, 0, 480, 200) > 1000);
    names->begin(picture.data(), 480, 200, 1);
    names->draw(*s.brush, look);
    // What is kept free stays free; and a picture larger than any screen has no
    // names rather than some beside it.
    std::fill(picture.begin(), picture.end(), ui::Pixel{0});
    names->begin(picture.data(), 480, 200, 1);
    names->keep_free(0, 160, 112, 200);
    const auto hidden = name("Under the scale", 50, 185, 50);
    names->add(&hidden, 1, 0, 0);
    names->credit("\xc2\xa9 Somebody", *s.brush, look);
    names->draw(*s.brush, look);
    CHECK(ink(0, 150, 200, 200) == 0);
    CHECK(std::count(picture.begin(), picture.end(), ui::Pixel{0}) < 480 * 200 - 200);
    std::vector<ui::Pixel> wall(600 * 400, 0);
    names->begin(wall.data(), 600, 400, 1);
    names->add(&hidden, 1, 0, 0);
    names->draw(*s.brush, look);
    CHECK(std::count(wall.begin(), wall.end(), ui::Pixel{0}) == 600 * 400);
    CHECK(s.walls());
}

// ---- the viewer
// ----------------------------------------------------------------------------------
unsigned draw(Viewer& w, sim::MapCard& card, unsigned most = 200) {
    unsigned jobs = 0;
    while (jobs < most && w.take()) {
        w.work(card);
        w.done();
        CHECK(card.closed());
        ++jobs;
    }
    return jobs;
}
void viewer() {
    sim::MapCard card;
    card.files["MESHABLE/MAPS/Ferrybank.pmtiles"] = town::streets();
    static Viewer w;
    w.open(480, 162);
    w.card_in();
    w.show(at_middle(15));
    CHECK(!w.streets_at(town::middle, 1000));
    CHECK(draw(w, card) > 6 && w.maps() == Viewer::Maps::some && w.base() && !w.working());
    CHECK(std::strstr(w.credit(), "OpenMapTiles") && std::strstr(w.credit(), "OpenStreetMap"));
    unsigned least = 0, most = 0;
    CHECK(w.range(town::middle, least, most) && least == 9 && most == zoom_max);
    CHECK(w.streets_at(town::middle, 2000) && !w.streets_at(town::middle, 9000));
    CHECK(!w.streets_at(places::moved(town::middle, 0, 5500), 2000));
    const auto count = [&](ui::Pixel p) { return std::count(w.base(), w.base() + 480 * 162, p); };
    // More of it than soft edges between other colours make by chance.
    const auto has = [&](ui::Pixel p) { return count(p) > 40; };
    CHECK(has(dark_streets.building) && has(dark_streets.main) && has(dark_streets.text));
    // In the sun: the same in light colours, and back.
    const auto number = w.number();
    w.light(true);
    CHECK(w.working());
    (void)draw(w, card);
    CHECK(!w.working() && w.number() != number && has(light_streets.building) &&
          !has(dark_streets.building));
    w.light(false);
    (void)draw(w, card);
    CHECK(has(dark_streets.building) && !has(light_streets.building));

    // The next step: first what there is, larger; then as it should be.
    w.show(at_middle(16));
    CHECK(w.take());
    w.work(card);
    w.done();
    CHECK(w.shown() == at_middle(16) && w.working() && has(dark_streets.building));
    const std::vector<ui::Pixel> glance(w.base(), w.base() + 480 * 162);
    (void)draw(w, card);
    CHECK(!w.working() && !std::equal(glance.begin(), glance.end(), w.base()));
    // And back out: the four finer tiles stand in for one.
    w.show(at_middle(14));
    CHECK(w.take());
    w.work(card);
    w.done();
    CHECK(w.shown() == at_middle(14) && w.working() && has(dark_streets.building));
    (void)draw(w, card);
    CHECK(!w.working());

    // Street data is unpacked once for the tiles that need the same.
    w.close();
    w.open(480, 162);
    card.read_paths.clear();
    w.show(at_middle(17));
    (void)draw(w, card);
    CHECK(w.base() && card.read_paths.size() <= 5);
    // Every step there is, also the ones between the tiles of the data.
    for (unsigned z = 2; z <= zoom_max; ++z) {
        w.show(at_middle(z));
        (void)draw(w, card);
        CHECK(!w.working() && w.base() && w.shown() == at_middle(z));
        CHECK(z == 18 || (z >= 9) == has(z > 13 ? dark_streets.building : dark_streets.field));
    }
    // Beyond the map: the grid, and no names from elsewhere.
    w.show(view_of(places::moved(town::middle, 40000, 0), 15));
    (void)draw(w, card);
    CHECK(w.base() && has(ui::night.surface) && !has(dark_streets.text));

    // Streets drawn here go before pictures of the same place.
    card.files["A/first.pmtiles"] = {};
    card.files["MESHABLE/MAPS/A picture.pmtiles"] = town_map::bytes(town_map::light);
    w.card_in();
    w.show(at_middle(14));
    (void)draw(w, card);
    CHECK(has(dark_streets.building) && !has(light_streets.building));
    Shelf shelf;
    w.shelf(shelf);
    CHECK(shelf.size == 2);
    // Data the painter does not understand, or that does not unpack: a coarser
    // tile, or the picture; never a crash and never a tile full of nonsense.
    auto torn = card.files["MESHABLE/MAPS/Ferrybank.pmtiles"];
    std::mt19937 rng(2);
    for (std::size_t i = 6000; i < torn.size(); i += 1 + rng() % 400)
        torn[i] = static_cast<std::uint8_t>(rng());
    card.files["MESHABLE/MAPS/Ferrybank.pmtiles"] = torn;
    for (unsigned z = 9; z <= zoom_max; ++z) {
        w.card_in();
        w.show(at_middle(z));
        CHECK(draw(w, card) < 90 && w.base());
    }
    w.card_out();
    w.close();
}

// A picture drawn after streets, and streets after a picture, use the same memory.
void one_after_the_other() {
    sim::MapCard card;
    card.files["MESHABLE/MAPS/Ferrybank.pmtiles"] = town::streets(3, 14);
    card.files["MESHABLE/MAPS/World.pmtiles"] = town_map::bytes(town_map::light);
    static Viewer w;
    w.open(320, 208);
    w.card_in();
    for (int i = 0; i < 3; ++i) {
        for (const unsigned z : {12u, 15u, 14u, 16u}) {
            w.show(at_middle(z));
            (void)draw(w, card);
            REQUIRE(w.base());
            const std::set<ui::Pixel> colours(w.base(), w.base() + 320 * 208);
            CHECK(colours.count(z > 14 ? dark_streets.main : light_streets.main) == 1);
        }
        w.card_in();
    }
    w.close();
}
}  // namespace

int main() {
    areas();
    lines();
    lettering();
    reading();
    damage();
    as_the_website();
    names_of_a_tile();
    placing();
    viewer();
    one_after_the_other();
    return meshable_test::summary("test_streets");
}
