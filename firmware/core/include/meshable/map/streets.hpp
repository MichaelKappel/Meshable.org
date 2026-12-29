#pragma once
// Draws streets (v0.1.259) from vector tiles in the OpenMapTiles layout, in the
// few clear colours of our website's maps (static/map-tiles.js draws the same
// for cards in a browser). One tile holds enough for several zoom steps, and
// lines and names stay sharp at each of them.
//
// Names are not part of a tile's picture: it only says which there could be.
// They are placed when the whole picture is put together, so that none is cut
// off where two tiles meet and none lies on another (Names, below).
#include "letters.hpp"
#include "vector.hpp"
#include <array>
#include <cstdio>
#include <initializer_list>
#include <string_view>

namespace meshable::map {

struct StreetLook {
    ui::Pixel land, town, wood, grass, field, sand, ice, water, river, building, edge, motorway,
        main, road, street, path, rail, border, text, small, wet, ink;
};
namespace detail {
constexpr ui::Pixel hex(std::uint32_t v) noexcept {
    return ui::rgb(v >> 16 & 255, v >> 8 & 255, v & 255);
}
}  // namespace detail
inline constexpr StreetLook dark_streets{
    detail::hex(0x101a22), detail::hex(0x18252f), detail::hex(0x143629), detail::hex(0x1a4433),
    detail::hex(0x17251f), detail::hex(0x3a3526), detail::hex(0x33505f), detail::hex(0x1c587a),
    detail::hex(0x2a7299), detail::hex(0x2e3f4c), detail::hex(0x0a1016), detail::hex(0xf58b5c),
    detail::hex(0xf3c25b), detail::hex(0xc4ccd2), detail::hex(0x74879a), detail::hex(0x8fae6e),
    detail::hex(0x9a8fb5), detail::hex(0xc79be0), detail::hex(0xeef4f6), detail::hex(0xa9bcc8),
    detail::hex(0x8fd0f0), detail::hex(0x0a1016)};
// For bright sunlight, where a dark screen is a mirror.
inline constexpr StreetLook light_streets{
    detail::hex(0xf7f4ec), detail::hex(0xebe7de), detail::hex(0xb9dba7), detail::hex(0xd2ebbf),
    detail::hex(0xeef0d8), detail::hex(0xf0e2b6), detail::hex(0xe2f2fa), detail::hex(0x8fc4e8),
    detail::hex(0x6aaddb), detail::hex(0xd3ccc0), detail::hex(0x9b9486), detail::hex(0xe8743b),
    detail::hex(0xf0b429), detail::hex(0xffffff), detail::hex(0xffffff), detail::hex(0x7d9a55),
    detail::hex(0x8a7aa8), detail::hex(0xa05cc0), detail::hex(0x1b242a), detail::hex(0x4d5b66),
    detail::hex(0x1f6f9f), detail::hex(0x1b242a)};

// How large things are on a screen. The Pager's pixels are half as large as those
// of the T-Deck Plus, so lines are wider there and names larger.
struct StreetSize {
    float lines{1}, names{1};
};
inline constexpr StreetSize street_size(int width) noexcept {
    return width > 400 ? StreetSize{1.3f, 1.45f} : StreetSize{1.0f, 1.15f};
}

// A name that could stand on the map.
struct StreetName {
    enum class Tone : std::uint8_t { text, small, water, help, supply, tap, station, shield };
    static constexpr std::size_t text_max = 43;
    std::int16_t x{}, y{};   // its middle, from the tile's corner
    std::int16_t room{};     // how long the straight piece is it stands along; 0: a point
    std::int8_t ux{}, uy{};  // which way, in 127ths
    std::uint8_t size{};     // pixels
    Tone tone{};
    std::uint16_t weight{};  // the more important ones come first
    char text[text_max + 1]{};
};

class StreetPainter {
public:
    static constexpr std::size_t names_max = 40, values_max = 16384;
    // Memory for the work, from outside; 4 bytes aligned.
    static constexpr std::size_t room = brush_room + values_max * sizeof(std::uint32_t);
    // A vector tile of zoom z is 512 pixels wide at our step z + 1, and good for
    // so many steps more.
    static constexpr unsigned steps_more = 4;

    explicit StreetPainter(std::uint8_t* work) noexcept
        : brush_(work), places_(reinterpret_cast<std::uint32_t*>(work + brush_room)) {}

    // Draws the tile `x`, `y` of step `zoom` from the unpacked vector tile of
    // step `from` that holds it. `out`: 256 x 256 pixels.
    void tile(const std::uint8_t* raw, std::size_t size, unsigned from, unsigned zoom,
              std::uint32_t x, std::uint32_t y, const StreetLook& look, const StreetSize& large,
              ui::Pixel* out, StreetName* names, std::size_t& names_size) noexcept {
        raw_ = {raw, raw + size};
        from_ = from;
        const unsigned steps = zoom - from;
        over_ = static_cast<float>(1u << (steps - 1));
        left_ = static_cast<float>((x & ((1u << steps) - 1)) * sheet_px);
        top_ = static_cast<float>((y & ((1u << steps) - 1)) * sheet_px);
        thick_ = (steps < 2 ? 1 : steps == 2 ? 1.5f : steps == 3 ? 2.2f : 3.2f) * large.lines;
        out_ = out;
        look_ = &look;
        for (std::size_t i = 0; i < sheet_px * sheet_px; ++i)
            out[i] = look.land;
        ground();
        waters();
        buildings();
        ways();
        borders();
        names_ = names;
        names_size_ = 0;
        if (names) find_names();
        names_size = names_size_;
    }

private:
    using Shape = Feature::Shape;
    struct Kept {
        std::uint32_t at, size_what;  // the lowest byte: what it is
    };
    struct Word {
        std::string_view word;
        ui::Pixel StreetLook::*colour;
    };
    enum class Way : std::uint8_t {
        none,
        path,
        track,
        service,
        minor,
        tertiary,
        secondary,
        primary,
        trunk,
        motorway,
        rail,
        ferry
    };
    // What one of them is: its colour, how wide it is in pixels at the finest
    // step, and from which step of the data on it is drawn.
    struct WayLook {
        std::string_view word;
        Way way;
        ui::Pixel StreetLook::*colour;
        float wide;
        std::uint8_t since;
    };
    static constexpr std::array<WayLook, 16> way_looks{{
        {"path", Way::path, &StreetLook::path, 1.4f, 13},
        {"track", Way::track, &StreetLook::path, 1.6f, 12},
        {"service", Way::service, &StreetLook::street, 1.6f, 13},
        {"pier", Way::service, &StreetLook::street, 2.0f, 12},
        {"minor", Way::minor, &StreetLook::street, 2.8f, 11},
        {"busway", Way::minor, &StreetLook::street, 2.4f, 12},
        {"raceway", Way::minor, &StreetLook::street, 2.6f, 12},
        {"tertiary", Way::tertiary, &StreetLook::road, 3.4f, 10},
        {"secondary", Way::secondary, &StreetLook::road, 4.4f, 8},
        {"primary", Way::primary, &StreetLook::main, 5.2f, 6},
        {"trunk", Way::trunk, &StreetLook::main, 5.8f, 5},
        {"motorway", Way::motorway, &StreetLook::motorway, 6.6f, 4},
        {"rail", Way::rail, &StreetLook::rail, 1.4f, 10},
        {"transit", Way::rail, &StreetLook::rail, 1.4f, 10},
        {"ferry", Way::ferry, &StreetLook::river, 1.2f, 8},
        {"cable_car", Way::rail, &StreetLook::rail, 1.0f, 12},
    }};

    bool open(std::string_view name) noexcept {
        ByteRun body;
        if (!find_layer(raw_, name, body) || !layer_.open(body, raw_.here(), places_, values_max))
            return false;
        scale_ = 2.0f * sheet_px * over_ / static_cast<float>(layer_.extent());
        kept_ = reinterpret_cast<Kept*>(places_ + layer_.values());
        kept_max_ = (values_max - layer_.values()) / 2;
        kept_size_ = 0;
        return true;
    }
    // Reading what a feature is takes as long as drawing it, and most are drawn
    // more than once: so those of a layer that count are noted first.
    void keep(const Feature& f, unsigned what) noexcept {
        if (kept_size_ < kept_max_)
            kept_[kept_size_++] = {static_cast<std::uint32_t>(f.geometry.here() - raw_.here()),
                                   static_cast<std::uint32_t>(f.geometry.left()) << 8 | what};
    }
    ByteRun geometry(const Kept& k) const noexcept {
        const auto* p = raw_.here() + k.at;
        return {p, p + (k.size_what >> 8)};
    }
    bool says(const Feature& f, Tag tag, std::string_view word) const noexcept {
        const auto v = layer_.value(f[tag]);
        return v.is_text && v.text.is(word);
    }
    template <std::size_t N>
    ui::Pixel StreetLook::*among(const Feature& f, const Word (&words)[N]) const noexcept {
        const auto v = layer_.value(f[Tag::kind]);
        if (v.is_text)
            for (const auto& w : words)
                if (v.text.is(w.word)) return w.colour;
        return nullptr;
    }

    // ---- areas ----------------------------------------------------------------------
    // Follows the edge of an area. A closed line that lies beside the tile, as
    // three in four do, is dropped as a whole before anything is reckoned, as long
    // as it is short enough to be kept until its end.
    struct AreaPen {
        static constexpr unsigned most = 96;
        struct Dot {
            std::int32_t x, y;
        };
        Brush& brush;
        float scale, left, top;
        Dot low, high;  // the tile's corners, in the data's units
        std::int32_t little;
        Dot first{}, last{}, from{}, box_low{}, box_high{}, kept[most]{};
        unsigned size{};
        bool begun{}, through{};

        void move(std::int32_t x, std::int32_t y) noexcept {
            close();
            first = last = box_low = box_high = {x, y};
            begun = true;
            through = false;
            size = 0;
        }
        void line(std::int32_t x, std::int32_t y) noexcept {
            const auto dx = x - last.x, dy = y - last.y;
            if (dx < little && dx > -little && dy < little && dy > -little) return;
            last = {x, y};
            if (x < box_low.x) box_low.x = x;
            if (x > box_high.x) box_high.x = x;
            if (y < box_low.y) box_low.y = y;
            if (y > box_high.y) box_high.y = y;
            if (size == most) flush();
            kept[size++] = last;
        }
        void close() noexcept {
            if (begun && (through || (box_high.x > low.x && box_low.x < high.x &&
                                      box_high.y > low.y && box_low.y < high.y))) {
                flush();
                const auto end = dot(first);
                brush.edge(from.x, from.y, end.x, end.y);
            }
            begun = false;
        }

    private:
        Dot dot(const Dot& d) const noexcept {
            return {
                static_cast<std::int32_t>((static_cast<float>(d.x) * scale - left) * Brush::fine),
                static_cast<std::int32_t>((static_cast<float>(d.y) * scale - top) * Brush::fine)};
        }
        void flush() noexcept {
            if (!through) from = dot(first);
            through = true;
            for (unsigned i = 0; i < size; ++i) {
                const auto to = dot(kept[i]);
                brush.edge(from.x, from.y, to.x, to.y);
                from = to;
            }
            size = 0;
        }
    };
    void area(ByteRun geometry) noexcept {
        const float each = 1 / scale_;
        const auto unit = [each](float px) noexcept {
            return static_cast<std::int32_t>(px * each);
        };
        AreaPen pen{brush_,
                    scale_,
                    left_,
                    top_,
                    {unit(left_) - 2, unit(top_) - 2},
                    {unit(left_ + sheet_px) + 2, unit(top_ + sheet_px) + 2},
                    std::max<std::int32_t>(1, unit(0.25f))};
        walk(geometry, pen);
        pen.close();
    }
    void done(ui::Pixel StreetLook::*colour) noexcept {
        brush_.fill(look_->*colour, out_, sheet_px);
    }
    // All areas of a layer, those of one colour in one go.
    template <std::size_t N>
    void areas(std::string_view name, const Word (&words)[N],
               std::initializer_list<ui::Pixel StreetLook::*> order) noexcept {
        if (!open(name)) return;
        for (Feature f; layer_.next(f);) {
            const auto colour = f.shape == Shape::areas ? among(f, words) : nullptr;
            unsigned i = 0;
            for (const auto one : order) {
                if (colour && one == colour) keep(f, i);
                ++i;
            }
        }
        unsigned i = 0;
        for (const auto colour : order) {
            bool any = false;
            for (std::size_t k = 0; k < kept_size_; ++k)
                if ((kept_[k].size_what & 255) == i) {
                    any = true;
                    area(geometry(kept_[k]));
                }
            if (any) done(colour);
            ++i;
        }
    }
    void ground() noexcept {
        static constexpr Word covers[] = {
            {"grass", &StreetLook::grass},  {"wood", &StreetLook::wood},
            {"forest", &StreetLook::wood},  {"farmland", &StreetLook::field},
            {"sand", &StreetLook::sand},    {"ice", &StreetLook::ice},
            {"wetland", &StreetLook::wood}, {"rock", &StreetLook::town}};
        static constexpr Word uses[] = {
            {"residential", &StreetLook::town},   {"commercial", &StreetLook::town},
            {"industrial", &StreetLook::town},    {"retail", &StreetLook::town},
            {"school", &StreetLook::town},        {"university", &StreetLook::town},
            {"college", &StreetLook::town},       {"hospital", &StreetLook::town},
            {"railway", &StreetLook::town},       {"military", &StreetLook::town},
            {"suburb", &StreetLook::town},        {"quarter", &StreetLook::town},
            {"neighbourhood", &StreetLook::town}, {"cemetery", &StreetLook::grass},
            {"pitch", &StreetLook::grass},        {"stadium", &StreetLook::grass},
            {"playground", &StreetLook::grass},   {"zoo", &StreetLook::grass}};
        // Where people live lies on the fields, and under the green between the houses.
        areas("landcover", covers, {&StreetLook::field});
        areas("landuse", uses, {&StreetLook::town});
        areas("landcover", covers,
              {&StreetLook::town, &StreetLook::sand, &StreetLook::wood, &StreetLook::grass,
               &StreetLook::ice});
        areas("landuse", uses, {&StreetLook::grass});
        if (open("park")) {
            for (Feature f; layer_.next(f);)
                if (f.shape == Shape::areas) area(f.geometry);
            done(&StreetLook::grass);
        }
    }
    void waters() noexcept {
        if (open("water")) {
            for (Feature f; layer_.next(f);)
                if (f.shape == Shape::areas && !says(f, Tag::tunnel, "tunnel")) area(f.geometry);
            done(&StreetLook::water);
        }
        if (open("waterway")) {
            for (Feature f; layer_.next(f);)
                if (f.shape == Shape::lines && !says(f, Tag::tunnel, "tunnel"))
                    line(f.geometry, (from_ > 12 ? 1.8f : 1.2f) * thick_);
            brush_.paint(look_->river, out_, sheet_px);
        }
        if (open("aeroway")) {
            for (Feature f; layer_.next(f);)
                if (f.shape == Shape::lines) line(f.geometry, (from_ > 12 ? 5.0f : 2.0f) * thick_);
            brush_.paint(look_->small, out_, sheet_px);
        }
    }
    void buildings() noexcept {
        if (from_ < 13 || !open("building")) return;
        for (Feature f; layer_.next(f);)
            if (f.shape == Shape::areas) area(f.geometry);
        done(&StreetLook::building);
    }

    // ---- lines ----------------------------------------------------------------------
    // Follows a line. Points that lie on the way to the next one, as good as the
    // eye can tell, are passed over: from where the piece began, a cone is kept
    // of the directions that come near enough to all of them.
    struct LinePen {
        struct Dot {
            float x, y;
        };
        static constexpr float near = 0.3f;  // pixels
        Brush& brush;
        float scale, left, top, wide;
        const float* dash;  // on, off, on ..., or null
        unsigned dashes;
        Dot from{}, last{}, low{}, high{};  // the cone: its edges as seen from `from`
        float left_over{};
        unsigned piece{};
        bool begun{}, more{}, any{};

        void move(std::int32_t x, std::int32_t y) noexcept {
            close();
            from = dot(x, y);
            begun = true;
            more = any = false;
            piece = 0;
            left_over = dash ? dash[0] : 0;
        }
        void line(std::int32_t x, std::int32_t y) noexcept {
            const auto to = dot(x, y);
            Dot way{to.x - from.x, to.y - from.y};
            if (more && any &&
                (low.x * way.y - low.y * way.x < 0 || way.x * high.y - way.y * high.x < 0 ||
                 way.x * (last.x - from.x) + way.y * (last.y - from.y) < 0)) {
                draw(last);
                any = false;
                way = {to.x - from.x, to.y - from.y};
            }
            last = to;
            more = true;
            const float ax = std::abs(way.x), ay = std::abs(way.y);
            const float length = std::max(ax, ay) + 0.4f * std::min(ax, ay);
            if (length < 2 * near) return;  // too close to say where it goes
            const float side = near / length;
            const Dot a{way.x + way.y * side, way.y - way.x * side},
                b{way.x - way.y * side, way.y + way.x * side};
            if (!any || low.x * a.y - low.y * a.x > 0) low = a;
            if (!any || b.x * high.y - b.y * high.x > 0) high = b;
            any = true;
        }
        void close() noexcept {
            if (begun && more) draw(last);
            begun = more = any = false;
        }

    private:
        Dot dot(std::int32_t x, std::int32_t y) const noexcept {
            return {static_cast<float>(x) * scale - left, static_cast<float>(y) * scale - top};
        }
        void draw(const Dot& to) noexcept {
            if (!dash)
                brush.line(from.x, from.y, to.x, to.y, wide);
            else
                draw_dashes(to);
            from = to;
        }
        void draw_dashes(const Dot& to) noexcept {
            constexpr float beside = 8, far = sheet_px + beside;
            const float dx = to.x - from.x, dy = to.y - from.y;
            // Far outside nothing is counted out dash by dash.
            if (std::max(from.x, to.x) < -beside || std::min(from.x, to.x) > far ||
                std::max(from.y, to.y) < -beside || std::min(from.y, to.y) > far)
                return;
            const float length = std::sqrt(dx * dx + dy * dy);
            if (length < 0.01f || length > 60000) return;
            const float ux = dx / length, uy = dy / length;
            for (float at = 0; at < length - 0.01f;) {
                const float end = std::min(length, at + left_over);
                if (piece % 2 == 0)
                    brush.line(from.x + ux * at, from.y + uy * at, from.x + ux * end,
                               from.y + uy * end, wide);
                left_over -= end - at;
                at = end;
                if (left_over < 0.02f) {
                    piece = (piece + 1) % dashes;
                    left_over = dash[piece];
                }
            }
        }
    };
    void line(ByteRun geometry, float wide, const float* dash = nullptr,
              unsigned dashes = 0) noexcept {
        LinePen pen{brush_, scale_, left_, top_, wide, dash, dashes};
        walk(geometry, pen);
        pen.close();
    }
    const WayLook* way_of(const Feature& f) const noexcept {
        if (f.shape != Shape::lines) return nullptr;
        const auto v = layer_.value(f[Tag::kind]);
        if (!v.is_text) return nullptr;
        for (const auto& w : way_looks) {
            if (!v.text.is(w.word)) continue;
            // The tracks of a yard hide the line that goes through it.
            const bool aside = w.way == Way::rail && f[Tag::service] >= 0 && over_ < 2;
            return from_ >= w.since && !aside && !says(f, Tag::tunnel, "tunnel") ? &w : nullptr;
        }
        return nullptr;
    }
    void ways() noexcept {
        if (!open("transportation")) return;
        const float path_dash[] = {4 * thick_, 3 * thick_}, rail_dash[] = {6 * thick_, 3 * thick_},
                    ferry_dash[] = {5 * thick_, 5 * thick_};
        constexpr unsigned ramp = 128;
        for (Feature f; layer_.next(f);)
            if (const auto* w = way_of(f))
                keep(f, static_cast<unsigned>(w - way_looks.data()) |
                            (layer_.value(f[Tag::ramp]).number == 1 ? ramp : 0));
        // Wide enough to see at every step, and never wider than the towns.
        const float less =
            from_ >= 14 ? 1 : std::pow(2.0f, (static_cast<float>(from_) - 14) * 0.45f);
        const auto look_of = [](const Kept& k) noexcept -> const WayLook& {
            return way_looks[k.size_what & (ramp - 1)];
        };
        const auto wide = [&](const Kept& k) noexcept {
            const float w = look_of(k).wide * less * (k.size_what & ramp ? 0.6f : 1);
            return std::max(1.1f, w) * thick_;
        };
        // A dark edge, so that streets side by side stay two.
        const auto edged = from_ > 12 ? Way::minor : Way::tertiary;
        if (from_ > 11) {
            for (std::size_t i = 0; i < kept_size_; ++i)
                if (const auto way = look_of(kept_[i]).way; way >= edged && way <= Way::motorway)
                    line(geometry(kept_[i]), wide(kept_[i]) + 1.6f * thick_);
            brush_.paint(look_->edge, out_, sheet_px);
        }
        const auto pass = [&](Way first, Way last, const float* dash, unsigned dashes) noexcept {
            ui::Pixel StreetLook::*colour = nullptr;
            for (std::size_t i = 0; i < kept_size_; ++i) {
                const auto& w = look_of(kept_[i]);
                if (w.way < first || w.way > last) continue;
                colour = w.colour;
                line(geometry(kept_[i]), wide(kept_[i]), dash, dashes);
            }
            if (colour) brush_.paint(look_->*colour, out_, sheet_px);
        };
        pass(Way::ferry, Way::ferry, ferry_dash, 2);
        pass(Way::rail, Way::rail, rail_dash, 2);
        pass(Way::path, Way::track, path_dash, 2);
        pass(Way::service, Way::minor, nullptr, 0);
        pass(Way::tertiary, Way::secondary, nullptr, 0);
        pass(Way::primary, Way::trunk, nullptr, 0);
        pass(Way::motorway, Way::motorway, nullptr, 0);
    }
    void borders() noexcept {
        const float dash[] = {8 * thick_, 4 * thick_, 2 * thick_, 4 * thick_};
        if (!open("boundary")) return;
        for (Feature f; layer_.next(f);) {
            const auto level = layer_.value(f[Tag::level]).number;
            if (f.shape == Shape::lines && level && level <= 4 &&
                layer_.value(f[Tag::sea]).number != 1)
                line(f.geometry, 1.4f * thick_, dash, 4);
        }
        brush_.paint(look_->border, out_, sheet_px);
    }

    // ---- names ----------------------------------------------------------------------
    using Tone = StreetName::Tone;
    struct NameLook {
        std::string_view word;
        std::uint8_t size, since;
    };
    bool called(const Feature& f, char (&out)[StreetName::text_max + 1]) const noexcept {
        auto v = layer_.value(f[Tag::latin]);
        if (!v.is_text || !v.text.more()) v = layer_.value(f[Tag::name]);
        if (!v.is_text || !v.text.more() || v.text.left() > StreetName::text_max) return false;
        std::memcpy(out, v.text.here(), v.text.left());
        out[v.text.left()] = 0;
        return can_write(out);
    }
    // Room for one more, or for a more important one instead of the least.
    void add(const StreetName& n) noexcept {
        if (names_size_ < names_max) {
            names_[names_size_++] = n;
            return;
        }
        auto* least = names_;
        for (std::size_t i = 1; i < names_max; ++i)
            if (names_[i].weight < least->weight) least = &names_[i];
        if (n.weight > least->weight) *least = n;
    }
    struct PointPen {
        std::int32_t x{}, y{};
        bool there{};
        void move(std::int32_t gx, std::int32_t gy) noexcept {
            if (there) return;
            x = gx;
            y = gy;
            there = true;
        }
        void line(std::int32_t, std::int32_t) noexcept {}
        void close() noexcept {}
    };
    // Whether the first point of a feature is on this tile, and where.
    bool spot(const Feature& f, StreetName& n) const noexcept {
        PointPen pen;
        walk(f.geometry, pen);
        const float x = static_cast<float>(pen.x) * scale_ - left_,
                    y = static_cast<float>(pen.y) * scale_ - top_;
        if (!pen.there || x < 0 || y < 0 || x >= sheet_px || y >= sheet_px) return false;
        n.x = static_cast<std::int16_t>(x);
        n.y = static_cast<std::int16_t>(y);
        return true;
    }
    void find_names() noexcept {
        static constexpr NameLook places[] = {{"city", 17, 3},      {"town", 14, 6},
                                              {"village", 13, 10},  {"island", 12, 9},
                                              {"suburb", 11, 11},   {"hamlet", 11, 12},
                                              {"quarter", 11, 12},  {"neighbourhood", 11, 13},
                                              {"locality", 11, 13}, {"isolated_dwelling", 11, 14}};
        if (open("place"))
            for (Feature f; layer_.next(f);) {
                const auto v = layer_.value(f[Tag::kind]);
                if (f.shape != Shape::points || !v.is_text) continue;
                for (const auto& p : places) {
                    StreetName n{};
                    if (!v.text.is(p.word) || from_ < p.since || !spot(f, n) || !called(f, n.text))
                        continue;
                    const auto rank = layer_.value(f[Tag::rank]).number;
                    n.size = p.size;
                    n.tone = p.size > 12 ? Tone::text : Tone::small;
                    n.weight = static_cast<std::uint16_t>(p.size * 1000 + 99 -
                                                          (rank > 0 && rank < 99 ? rank : 99));
                    add(n);
                }
            }
        struct Other {
            std::string_view layer;
            Tone tone;
            std::uint8_t since;
            std::uint16_t weight;
        };
        for (const auto& o : {Other{"water_name", Tone::water, 9, 10500},
                              Other{"mountain_peak", Tone::small, 11, 10400},
                              Other{"aerodrome_label", Tone::small, 10, 10300},
                              Other{"park", Tone::small, 12, 10200}}) {
            if (from_ < o.since || !open(o.layer)) continue;
            for (Feature f; layer_.next(f);) {
                StreetName n{};
                if (f.shape != Shape::points || !spot(f, n) || !called(f, n.text)) continue;
                n.size = 11;
                n.tone = o.tone;
                n.weight = o.weight;
                add(n);
            }
        }
        if (from_ >= 14 && over_ > 1 && open("poi"))
            for (Feature f; layer_.next(f);)
                help(f);
        if (open("transportation_name"))
            for (Feature f; layer_.next(f);)
                street_name(f);
    }
    // What somebody on the way may need: a dot, and its name or what it is.
    void help(const Feature& f) noexcept {
        struct Kind {
            std::string_view word;
            const char* called;
            Tone tone;
            std::uint16_t weight;
        };
        static constexpr Kind kinds[] = {
            {"hospital", "Hospital", Tone::help, 10900},
            {"police", "Police", Tone::help, 10800},
            {"fire_station", "Fire station", Tone::help, 10700},
            {"drinking_water", "Water", Tone::tap, 10650},
            {"shelter", "Shelter", Tone::supply, 10640},
            {"campsite", "Camp site", Tone::supply, 10630},
            {"fuel", "Fuel", Tone::supply, 10620},
            {"railway", "Station", Tone::station, 10610},
            {"ferry_terminal", "Ferry", Tone::station, 10600},
        };
        const auto v = layer_.value(f[Tag::kind]);
        if (f.shape != Shape::points || !v.is_text) return;
        for (const auto& k : kinds) {
            StreetName n{};
            if (!v.text.is(k.word) || !spot(f, n)) continue;
            if (k.word == "railway" && !says(f, Tag::subkind, "station") &&
                !says(f, Tag::subkind, "halt"))
                return;
            // A long name says less on a small screen than what the place is.
            if (!called(f, n.text) || std::strlen(n.text) > 22)
                (void)std::snprintf(n.text, sizeof n.text, "%s", k.called);
            n.size = 11;
            n.tone = k.tone;
            n.weight = k.weight;
            return add(n);
        }
    }

    // The longest piece of a street that is as good as straight.
    struct StraightPen {
        float scale, left, top;
        float sx{}, sy{}, x{}, y{};  // where the piece began, and where it is
        float best{}, bx{}, by{}, ux{1}, uy{};
        bool begun{};

        void move(std::int32_t gx, std::int32_t gy) noexcept {
            close();
            x = sx = static_cast<float>(gx) * scale - left;
            y = sy = static_cast<float>(gy) * scale - top;
            begun = true;
        }
        void line(std::int32_t gx, std::int32_t gy) noexcept {
            if (!begun) return;
            const float nx = static_cast<float>(gx) * scale - left,
                        ny = static_cast<float>(gy) * scale - top;
            const float ax = x - sx, ay = y - sy, cx = nx - x, cy = ny - y;
            const float a = std::sqrt(ax * ax + ay * ay), c = std::sqrt(cx * cx + cy * cy);
            // It bends by more than about ten degrees: a new piece begins.
            if (a > 2 && c > 1 && ax * cx + ay * cy < 0.984f * a * c) end();
            x = nx;
            y = ny;
        }
        void close() noexcept {
            if (begun) end();
            begun = false;
        }

    private:
        void end() noexcept {
            // As much of it as lies on this tile or close to it.
            float from = 0, to = 1;
            const float dx = x - sx, dy = y - sy;
            const auto cut = [&](float start, float way) noexcept {
                constexpr float low = -20, high = sheet_px + 20;
                if (std::abs(way) < 0.01f) {
                    if (start < low || start > high) to = -1;
                    return;
                }
                const float p = (low - start) / way, q = (high - start) / way;
                from = std::max(from, std::min(p, q));
                to = std::min(to, std::max(p, q));
            };
            cut(sx, dx);
            cut(sy, dy);
            const float all = std::sqrt(dx * dx + dy * dy), length = (to - from) * all;
            if (to > from && length > best) {
                const float mid = (from + to) * 0.5f;
                best = length;
                bx = sx + dx * mid;
                by = sy + dy * mid;
                ux = dx / all;
                uy = dy / all;
            }
            sx = x;
            sy = y;
        }
    };
    void street_name(const Feature& f) noexcept {
        if (f.shape != Shape::lines || says(f, Tag::tunnel, "tunnel")) return;
        const auto kind = layer_.value(f[Tag::kind]);
        const WayLook* w = nullptr;
        for (const auto& one : way_looks)
            if (kind.is_text && kind.text.is(one.word)) w = &one;
        if (!w || w->way == Way::rail || w->way == Way::ferry) return;
        const auto rank = static_cast<unsigned>(w->way);
        const bool main = w->way >= Way::secondary, street = from_ >= 14;
        const auto ref = layer_.value(f[Tag::ref]);
        const bool numbered =
            w->way >= Way::primary && ref.is_text && ref.text.more() && ref.text.left() < 8;
        if (!numbered && !street && !(main && from_ >= 13)) return;
        StraightPen pen{scale_, left_, top_};
        walk(f.geometry, pen);
        pen.close();
        if (pen.best < 18 || pen.bx < 0 || pen.by < 0 || pen.bx >= sheet_px || pen.by >= sheet_px)
            return;
        StreetName n{};
        n.x = static_cast<std::int16_t>(pen.bx);
        n.y = static_cast<std::int16_t>(pen.by);
        n.size = 11;
        if (numbered) {
            std::memcpy(n.text, ref.text.here(), ref.text.left());
            n.tone = Tone::shield;
            n.weight = static_cast<std::uint16_t>(9000 + rank * 10);
            if (can_write(n.text)) add(n);
        }
        if ((!street && !main) || !called(f, n.text)) return;
        // Read from left to right.
        const float way = pen.ux < -0.02f || (pen.ux < 0.02f && pen.uy > 0) ? -127.0f : 127.0f;
        n.ux = static_cast<std::int8_t>(pen.ux * way);
        n.uy = static_cast<std::int8_t>(pen.uy * way);
        n.room = static_cast<std::int16_t>(std::min(pen.best, 1000.0f));
        n.tone = Tone::text;
        n.weight =
            static_cast<std::uint16_t>(rank * 700 + std::min(static_cast<unsigned>(n.room), 699u));
        add(n);
    }

    Brush brush_;
    std::uint32_t* places_;
    ByteRun raw_{};
    Layer layer_{};
    Kept* kept_{};
    std::size_t kept_size_{}, kept_max_{};
    unsigned from_{};
    float over_{1}, left_{}, top_{}, thick_{1}, scale_{1};
    ui::Pixel* out_{};
    const StreetLook* look_{};
    StreetName* names_{};
    std::size_t names_size_{};

public:
    Brush& brush() noexcept { return brush_; }
};

// Puts names on a finished picture: the important ones first, and none on
// another one or half outside.
class Names {
public:
    static constexpr int cell = 4, across = 128, down = 72;  // pictures up to 512 x 288

    void begin(ui::Pixel* picture, int width, int height, float larger) noexcept {
        larger_ = larger;
        picture_ = picture;
        width_ = width;
        height_ = height;
        size_ = 0;
        placed_size_ = 0;
        taken_ = {};
    }
    // Those of one tile, whose corner is at left, top of the picture.
    void add(const StreetName* names, std::size_t n, int left, int top) noexcept {
        for (std::size_t i = 0; i < n && size_ < all_.size(); ++i) {
            const int x = left + names[i].x, y = top + names[i].y;
            if (x < 0 || y < 0 || x >= width_ || y >= height_) continue;
            all_[size_++] = {&names[i], static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
        }
    }
    // No name goes there: something else will stand on it.
    void keep_free(int left, int top, int right, int bottom) noexcept {
        take({nullptr, static_cast<std::int16_t>((left + right) / 2),
              static_cast<std::int16_t>((top + bottom) / 2)},
             1, 0, static_cast<float>(right - left) / 2 - 1,
             static_cast<float>(bottom - top) / 2 - 1);
    }
    // Who made the map, small in the lower right corner; before the names.
    void credit(const char* text, Brush& brush, const StreetLook& look) noexcept {
        const float size = 8.5f * larger_, wide = text_width(text, size);
        const Candidate at{nullptr,
                           static_cast<std::int16_t>(width_ - static_cast<int>(wide / 2) - 5),
                           static_cast<std::int16_t>(height_ - static_cast<int>(size / 2) - 3)};
        if (wide + 16 > sheet_px || at.x < wide / 2) return;
        take(at, 1, 0, wide / 2 + 3, size / 2);
        const Brush::Window w{picture_, width_, height_, at.x - sheet_px / 2, at.y - sheet_px / 2};
        write_text(brush, text, size, sheet_px / 2.0f, sheet_px / 2.0f, 1, 0);
        brush.to_mask();
        brush.halo(look.land, w);
        brush.paint_in(look.small, w);
    }
    void draw(Brush& brush, const StreetLook& look) noexcept {
        std::sort(all_.begin(), all_.begin() + static_cast<std::ptrdiff_t>(size_),
                  [](const Candidate& a, const Candidate& b) noexcept {
                      if (a.name->weight != b.name->weight) return a.name->weight > b.name->weight;
                      return a.y != b.y ? a.y < b.y : a.x < b.x;
                  });
        for (std::size_t i = 0; i < size_ && placed_size_ < placed_.size(); ++i)
            place(all_[i], brush, look);
    }

private:
    struct Candidate {
        const StreetName* name;
        std::int16_t x, y;
    };
    void place(Candidate c, Brush& brush, const StreetLook& look) noexcept {
        const auto& n = *c.name;
        char text[StreetName::text_max + 1];
        std::memcpy(text, n.text, sizeof text);
        const float size = static_cast<float>(n.size) * larger_;
        float wide = text_width(text, size);
        // A street goes on a little beyond its straight piece.
        const float room = static_cast<float>(n.room) * 1.12f;
        if (n.room && wide > room) {
            shorten(text);
            wide = text_width(text, size);
            if (wide > room) return;
        }
        if (wide + 16 > sheet_px) return;
        const float ux = n.room ? n.ux / 127.0f : 1, uy = n.room ? n.uy / 127.0f : 0;
        const float half = wide / 2 + 2, tall = size / 2 + 1;
        using Tone = StreetName::Tone;
        const bool plate = n.tone == Tone::shield;
        // A place somebody may need: a dot on the spot, its name below.
        const bool dot = n.tone == Tone::help || n.tone == Tone::supply || n.tone == Tone::tap ||
                         n.tone == Tone::station;
        const Candidate spot = c;
        const float round = 5 * larger_;
        if (dot) {
            if (!free(spot, 1, 0, round, round)) return;
            c.y = static_cast<std::int16_t>(c.y + static_cast<int>(size * 0.55f + round));
        }
        if (!n.room) {  // a point near the edge: its name moves in
            const int side = static_cast<int>(half) + 2, up = static_cast<int>(tall) + 2;
            c.x = static_cast<std::int16_t>(std::max(side, std::min(width_ - side, +c.x)));
            c.y = static_cast<std::int16_t>(std::max(up, std::min(height_ - up, +c.y)));
        }
        // Twice the same street close together says nothing new.
        for (std::size_t i = 0; i < placed_size_; ++i) {
            const auto& p = placed_[i];
            if (std::abs(p.x - c.x) < 260 && std::abs(p.y - c.y) < 160 &&
                std::strcmp(p.name->text, n.text) == 0)
                return;
        }
        const bool there = free(c, ux, uy, half, tall);
        if (!there && !dot) return;
        placed_[placed_size_++] = c;
        if (there) take(c, ux, uy, half, tall);
        if (dot) {
            take(spot, 1, 0, round, round);
            mark(spot, round, n.tone, brush, look);
        }
        if (!there) return;
        const Brush::Window w{picture_, width_, height_, c.x - sheet_px / 2, c.y - sheet_px / 2};
        if (plate) return shield(text, wide, size, w, brush, look);
        write_text(brush, text, size, sheet_px / 2.0f, sheet_px / 2.0f, ux, uy);
        brush.to_mask();
        brush.halo(look.land, w);
        brush.paint_in(n.tone == Tone::small || dot ? look.small
                       : n.tone == Tone::water      ? look.wet
                                                    : look.text,
                       w);
    }
    void mark(const Candidate& c, float round, StreetName::Tone tone, Brush& brush,
              const StreetLook& look) noexcept {
        const Brush::Window w{picture_, width_, height_, c.x - sheet_px / 2, c.y - sheet_px / 2};
        const float mid = sheet_px / 2.0f;
        brush.line(mid, mid, mid, mid, round * 2 + 2);
        brush.paint_in(look.land, w);
        brush.line(mid, mid, mid, mid, round * 2 - 1);
        brush.paint_in(tone == StreetName::Tone::help     ? detail::hex(0xff7a6b)
                       : tone == StreetName::Tone::supply ? detail::hex(0x5fd08c)
                       : tone == StreetName::Tone::tap    ? look.river
                                                          : look.rail,
                       w);
    }
    // The number of a road on a small plate.
    void shield(const char* text, float wide, float size, const Brush::Window& w, Brush& brush,
                const StreetLook& look) noexcept {
        const float mid = sheet_px / 2.0f;
        brush.line(mid - wide / 2, mid, mid + wide / 2, mid, size + 4);
        brush.paint_in(look.ink, w);
        brush.line(mid - wide / 2, mid, mid + wide / 2, mid, size + 2);
        brush.paint_in(look.main, w);
        write_text(brush, text, size - 1, mid, mid, 1, 0);
        brush.to_mask();
        brush.paint_in(look.ink, w);
    }
    // Goes over the cells a name covers, turned as it is, until `visit` says no.
    template <class Visit>
    bool cells(const Candidate& c, float ux, float uy, float half, float tall,
               Visit&& visit) noexcept {
        if (width_ > across * cell || height_ > down * cell) return false;
        for (float a = -half;; a = std::min(half, a + 3)) {
            for (float b = -tall;; b = std::min(tall, b + 3)) {
                const float x = static_cast<float>(c.x) + a * ux - b * uy,
                            y = static_cast<float>(c.y) + a * uy + b * ux;
                if (x < 0 || y < 0 || x >= static_cast<float>(width_) ||
                    y >= static_cast<float>(height_))
                    return false;
                if (!visit(taken_[static_cast<std::size_t>(y) / cell]
                                 [static_cast<std::size_t>(x) / cell / 32],
                           1u << (static_cast<unsigned>(x) / cell % 32)))
                    return false;
                if (b >= tall) break;
            }
            if (a >= half) return true;
        }
    }
    bool free(const Candidate& c, float ux, float uy, float half, float tall) noexcept {
        return cells(c, ux, uy, half, tall,
                     [](std::uint32_t& bits, std::uint32_t bit) noexcept { return !(bits & bit); });
    }
    void take(const Candidate& c, float ux, float uy, float half, float tall) noexcept {
        (void)cells(c, ux, uy, half, tall, [](std::uint32_t& bits, std::uint32_t bit) noexcept {
            bits |= bit;
            return true;
        });
    }
    // "North Main Street" where there is only room for "N Main St".
    static void shorten(char* text) noexcept {
        struct Pair {
            const char *whole, *less;
        };
        static constexpr Pair ends[] = {{"Street", "St"},       {"Avenue", "Ave"},
                                        {"Road", "Rd"},         {"Drive", "Dr"},
                                        {"Boulevard", "Blvd"},  {"Lane", "Ln"},
                                        {"Court", "Ct"},        {"Place", "Pl"},
                                        {"Highway", "Hwy"},     {"Parkway", "Pkwy"},
                                        {"Circle", "Cir"},      {"Terrace", "Ter"},
                                        {"Square", "Sq"},       {"Trail", "Trl"},
                                        {"Expressway", "Expy"}, {"Freeway", "Fwy"}},
                              starts[] = {{"North ", "N "},      {"South ", "S "},
                                          {"East ", "E "},       {"West ", "W "},
                                          {"Northeast ", "NE "}, {"Northwest ", "NW "},
                                          {"Southeast ", "SE "}, {"Southwest ", "SW "},
                                          {"Saint ", "St "},     {"Mount ", "Mt "}};
        const auto n = std::strlen(text);
        for (const auto& e : ends) {
            const auto k = std::strlen(e.whole);
            if (n > k + 1 && text[n - k - 1] == ' ' && std::strcmp(text + n - k, e.whole) == 0) {
                std::strcpy(text + n - k, e.less);
                break;
            }
        }
        for (const auto& s : starts) {
            const auto k = std::strlen(s.whole), less = std::strlen(s.less);
            if (std::strncmp(text, s.whole, k) == 0) {
                std::memmove(text + less, text + k, std::strlen(text + k) + 1);
                std::memcpy(text, s.less, less);
                break;
            }
        }
    }

    ui::Pixel* picture_{};
    int width_{}, height_{};
    float larger_{1};
    std::array<Candidate, 360> all_{};
    std::array<Candidate, 90> placed_{};
    std::size_t size_{}, placed_size_{};
    std::array<std::array<std::uint32_t, across / 32>, down> taken_{};
};

}  // namespace meshable::map
