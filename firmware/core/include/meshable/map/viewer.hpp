#pragma once
// Draws the part of a map a screen shows, from the maps on the card (v0.1.255).
//
// Two sides use it. The main loop says what it wants to see (show) and gets a
// finished picture (base). The card's own task does the slow part, one tile
// for each job (work), so that saving messages is never kept waiting and the
// screen, the keys and the radio go on. The card service hands the object over
// with take() and gets it back with done(); in between only the task touches
// it.
//
// Found on the card: one-file maps (*.pmtiles) and folders of tiles
// (style/zoom/x/y.png), at the places Meshable, Meshtastic and MeshCore devices
// look for them.
#include "../ui/picture.hpp"
#include "png.hpp"
#include "shelf.hpp"

namespace meshable::map {

inline constexpr unsigned zoom_max = 18;

// What is in the middle of the picture, in pixels of the whole map at `zoom`.
struct View {
    std::uint8_t zoom{};
    std::int32_t x{}, y{};
    bool operator==(const View& o) const noexcept { return zoom == o.zoom && x == o.x && y == o.y; }
    bool operator!=(const View& o) const noexcept { return !(*this == o); }
};
constexpr std::int32_t side_px(unsigned zoom) noexcept {
    return static_cast<std::int32_t>(tile_px << zoom);
}
// A place on the web's map projection, which ends at 85 degrees north and
// south, as parts of the whole: the slow half of the arithmetic.
struct Spot {
    std::uint32_t x{}, y{};
};
inline Spot spot_of(places::Point p) noexcept {
    const double limit = 85.0511, whole = 4294967296.0;
    double lat = p.lat * 1e-7;
    lat = lat > limit ? limit : lat < -limit ? -limit : lat;
    const double s = std::sin(lat * places::pi / 180);
    const auto in = [whole](double v) noexcept {
        v *= whole;
        return static_cast<std::uint32_t>(v < 0 ? 0 : v >= whole ? whole - 1 : v);
    };
    return {in((p.lon * 1e-7 + 180) / 360),
            in(0.5 - std::log((1 + s) / (1 - s)) / (4 * places::pi))};
}
inline View view_of(Spot s, unsigned zoom) noexcept {
    const auto side = static_cast<std::uint64_t>(side_px(zoom));
    return {static_cast<std::uint8_t>(zoom), static_cast<std::int32_t>(s.x * side >> 32),
            static_cast<std::int32_t>(s.y * side >> 32)};
}
inline View view_of(places::Point p, unsigned zoom) noexcept {
    return view_of(spot_of(p), zoom);
}
inline places::Point point_of(const View& v) noexcept {
    const double side = side_px(v.zoom);
    const double lon = v.x / side * 360 - 180,
                 lat =
                     std::atan(std::exp(places::pi * (1 - 2 * v.y / side))) * 360 / places::pi - 90;
    return {static_cast<std::int32_t>(std::lround(lat * 1e7)),
            static_cast<std::int32_t>(std::lround(lon * 1e7))};
}
inline double metres_per_px(const View& v) noexcept {
    const double side = side_px(v.zoom), e = std::exp(places::pi * (1 - 2 * v.y / side));
    return 4 * places::pi * places::earth_m / side / (e + 1 / e);
}

class Viewer {
public:
    enum class Maps : std::uint8_t {
        no_card,  // or one not looked at yet
        looking,
        none,      // no map on it
        unusable,  // only maps whose pictures this device cannot show
        some
    };

    // ---- the main loop ----------------------------------------------------------
    void open(std::uint16_t width, std::uint16_t height) noexcept {
        width_ = width;
        height_ = height;
        open_ = true;
        // Nothing found, perhaps because the card did not answer: look again.
        if (known_ && !found_ && !busy_) known_ = scanned_ = other_ = false;
    }
    // Gives the memory back; the maps found stay known.
    void close() noexcept {
        open_ = false;
        if (!busy_) release();
    }
    // The list of maps is wanted, without looking at one (v0.1.258).
    void look() noexcept {
        look_ = true;
        if (known_ && !found_ && !busy_) known_ = scanned_ = other_ = false;
    }
    // Something was put on the card or taken from it: look again.
    void changed() noexcept {
        look_ = true;
        if (busy_)
            again_ = true;
        else
            forget_maps();
    }
    // Deletes one of them; the list is made anew afterwards.
    void remove(const char* path) noexcept {
        if (!card_) return;
        (void)std::snprintf(remove_, sizeof remove_, "%s", path);
        changed();
    }
    // The maps in one file each, as things to pass on.
    void shelf(Shelf& out) const noexcept {
        out = {};
        if (!known_) return;
        for (std::size_t i = 0; i < found_; ++i)
            if (!sources_[i].folder) {
                auto& to = out.at[out.size++];
                (void)std::snprintf(to.path, sizeof to.path, "%s", sources_[i].path);
                to.bytes = sources_[i].bytes;
                to.about = sources_[i].about;
            }
    }
    // Who made what is on the screen. The website's continents are drawn from
    // Natural Earth, which asks for no credit but gets it; every other map is
    // taken to be of OpenStreetMap, which does.
    const char* credit() const noexcept {
        return !shown_ok_ ? nullptr : shown_street_ ? "(c) OpenStreetMap" : "Natural Earth";
    }
    void show(const View& v) noexcept { wanted_ = v; }
    // The finished picture, null before the first, and what it shows.
    const ui::Pixel* base() const noexcept { return shown_ok_ ? front_.get() : nullptr; }
    const View& shown() const noexcept { return shown_; }
    std::uint32_t number() const noexcept { return number_; }
    bool working() const noexcept { return open_ && maps() == Maps::some && !up_to_date(); }
    Maps maps() const noexcept {
        return !card_    ? Maps::no_card
               : !known_ ? Maps::looking
               : found_  ? Maps::some
               : other_  ? Maps::unusable
                         : Maps::none;
    }
    // The zoom steps the maps on the card have for this place.
    bool range(places::Point at, unsigned& least, unsigned& most) const noexcept {
        if (!known_) return false;
        bool any = false;
        for (std::size_t i = 0; i < found_; ++i) {
            const auto& s = sources_[i];
            if (!s.covers(at)) continue;
            least = any ? std::min<unsigned>(least, s.about.least) : s.about.least;
            most = any ? std::max<unsigned>(most, s.about.most) : s.about.most;
            any = true;
        }
        return any;
    }
    // The middle of a map on the card, for a device that knows no place yet.
    bool somewhere(places::Point& out) const noexcept {
        if (!known_) return false;
        for (std::size_t i = 0; i < found_; ++i)
            if (!sources_[i].folder) {
                const auto &a = sources_[i].about.low, &b = sources_[i].about.high;
                out = {a.lat / 2 + b.lat / 2, a.lon / 2 + b.lon / 2};
                return out.valid();
            }
        return false;
    }

    // ---- the card service, in the main loop -------------------------------------
    void card_in() noexcept {
        forget();
        card_ = true;
    }
    void card_out() noexcept { forget(); }
    // Something to do: the object is the task's until done().
    bool take() noexcept {
        if (busy_ || !card_ || !(open_ || look_)) return false;
        if (*remove_) {
            std::memcpy(removing_, remove_, sizeof removing_);
            remove_[0] = 0;
        }
        if (known_ && (!open_ || !found_ || up_to_date())) return false;
        if (known_ && !(back_ && front_ && work_)) {
            const std::size_t n = std::size_t{width_} * height_;
            front_.reset(new (std::nothrow) ui::Pixel[n]);
            back_.reset(new (std::nothrow) ui::Pixel[n]);
            work_.reset(new (std::nothrow) std::uint8_t[png_work]);
            if (!front_ || !back_ || !work_) {
                release();
                return false;
            }
        }
        if (job_ != wanted_) steps_ = 0;
        job_ = wanted_;
        busy_ = true;
        return true;
    }
    void done() noexcept {
        busy_ = false;
        if (again_) forget_maps();
        known_ = scanned_;
        if (known_) look_ = false;
        if (!open_) return release();
        if (!finished_) return;
        finished_ = false;
        std::swap(front_, back_);
        shown_ = job_;
        shown_ok_ = true;
        shown_street_ = street_;
        ++number_;
    }

    // ---- the card's task ----------------------------------------------------------
    // One step: the list of maps, one tile, or putting the picture together.
    void work(Files& files) noexcept {
        if (*removing_) {
            (void)files.remove(removing_);  // the list shows what came of it
            removing_[0] = 0;
        }
        if (!scanned_) return scan(files);
        ++serial_;
        for (std::int32_t ty = tile(job_.y - height_ / 2);
             ty <= tile(job_.y - height_ / 2 + height_ - 1); ++ty)
            for (std::int32_t tx = tile(job_.x - width_ / 2);
                 tx <= tile(job_.x - width_ / 2 + width_ - 1); ++tx) {
                std::uint32_t x = 0, y = 0;
                if (!on_map(tx, ty, x, y)) continue;
                for (unsigned up = 0; up <= up_max && up <= job_.zoom; ++up) {
                    const unsigned z = job_.zoom - up;
                    auto* c = cached(z, x >> up, y >> up);
                    if (!c && steps_ < steps_max) {
                        ++steps_;
                        return load(files, z, x >> up, y >> up);
                    }
                    if (c && c->pixels) break;
                }
            }
        put_together();
        finished_ = true;
        steps_ = 0;
    }

private:
    // A tile that no map has is taken from a coarser one, up to this many steps.
    static constexpr unsigned up_max = 4;
    static constexpr unsigned steps_max = 40;  // then the picture is shown as far as it is
    static constexpr std::size_t file_max = 256 * 1024;

    struct Source {
        bool folder{};
        char path[path_max]{};
        std::uint32_t bytes{};
        Archive::About about{};
        bool street{true};
        bool covers(places::Point p) const noexcept {
            return folder || (p.lat >= about.low.lat && p.lat <= about.high.lat &&
                              p.lon >= about.low.lon && p.lon <= about.high.lon);
        }
    };
    struct Cached {
        std::uint8_t z{};
        std::uint32_t x{}, y{}, used{};         // used: 0 for a free place
        std::unique_ptr<ui::Pixel[]> pixels{};  // null: no map has it
        bool street{};                          // of OpenStreetMap
    };

    bool up_to_date() const noexcept { return shown_ok_ && shown_ == wanted_; }
    static std::int32_t tile(std::int32_t px) noexcept {
        return px >= 0 ? px / static_cast<std::int32_t>(tile_px)
                       : -((-px - 1) / static_cast<std::int32_t>(tile_px)) - 1;
    }
    // East of the last tile comes the first one again.
    bool on_map(std::int32_t tx, std::int32_t ty, std::uint32_t& x,
                std::uint32_t& y) const noexcept {
        const std::int32_t n = 1 << job_.zoom;
        if (ty < 0 || ty >= n) return false;
        x = static_cast<std::uint32_t>((tx % n + n) % n);
        y = static_cast<std::uint32_t>(ty);
        return true;
    }
    Cached* cached(unsigned z, std::uint32_t x, std::uint32_t y) noexcept {
        for (auto& c : cache_)
            if (c.used && c.z == z && c.x == x && c.y == y) {
                c.used = serial_;
                return &c;
            }
        return nullptr;
    }
    void load(Files& files, unsigned z, std::uint32_t x, std::uint32_t y) noexcept {
        auto* to = &cache_[0];
        for (auto& c : cache_)
            if (c.used < to->used) to = &c;
        auto pixels = std::move(to->pixels);
        *to = {static_cast<std::uint8_t>(z), x, y, serial_, nullptr, false};
        if (!pixels) pixels.reset(new (std::nothrow) ui::Pixel[tile_px * tile_px]);
        if (!pixels) return;
        View middle{static_cast<std::uint8_t>(z),
                    static_cast<std::int32_t>(x * tile_px + tile_px / 2),
                    static_cast<std::int32_t>(y * tile_px + tile_px / 2)};
        for (std::size_t i = 0; i < found_; ++i) {
            const auto& s = sources_[i];
            if (z < s.about.least || z > s.about.most || !near(s, middle)) continue;
            if (!paint(files, i, z, x, y, pixels.get())) continue;
            to->pixels = std::move(pixels);
            to->street = s.street;
            return;
        }
    }
    // Whether any of the tile is inside the map: its middle, or a corner of the
    // map inside the tile.
    static bool near(const Source& s, const View& middle) noexcept {
        if (s.folder) return true;
        const auto low = view_of(s.about.low, middle.zoom),
                   high = view_of(s.about.high, middle.zoom);
        const auto half = static_cast<std::int32_t>(tile_px / 2);
        return middle.x + half >= low.x && middle.x - half <= high.x && middle.y - half <= low.y &&
               middle.y + half >= high.y;
    }
    bool paint(Files& files, std::size_t index, unsigned z, std::uint32_t x, std::uint32_t y,
               ui::Pixel* out) noexcept {
        const auto& s = sources_[index];
        char path[path_max + 32];
        Archive::Tile at{};
        if (s.folder)
            (void)std::snprintf(path, sizeof path, "%s/%u/%lu/%lu.png", s.path, z,
                                static_cast<unsigned long>(x), static_cast<unsigned long>(y));
        else
            (void)std::snprintf(path, sizeof path, "%s", s.path);
        if (!files.open(path)) return false;
        bool ok = true;
        if (s.folder) {
            at.size = files.size();
        } else {
            if (archive_of_ != index + 1) {
                ok = archive_.begin(files);
                archive_of_ = ok ? index + 1 : 0;
            }
            ok = ok && archive_.find(files, z, x, y, at);
        }
        ok = ok && at.size && at.size <= file_max;
        std::unique_ptr<std::uint8_t[]> packed(ok ? new (std::nothrow) std::uint8_t[at.size]
                                                  : nullptr);
        ok = packed && files.read(at.at, packed.get(), at.size);
        files.close();
        return ok && Png::tile(packed.get(), at.size, work_.get(), out);
    }
    void put_together() noexcept {
        street_ = false;
        const std::int32_t left = job_.x - width_ / 2, top = job_.y - height_ / 2,
                           px = static_cast<std::int32_t>(tile_px);
        for (std::int32_t row = 0; row < height_; ++row) {
            const std::int32_t wy = top + row, ty = tile(wy);
            for (std::int32_t at = 0; at < width_;) {
                const std::int32_t wx = left + at, tx = tile(wx),
                                   n = std::min<std::int32_t>((tx + 1) * px - wx, width_ - at);
                ui::Pixel* out = back_.get() + row * width_ + at;
                at += n;
                std::uint32_t x = 0, y = 0;
                const Cached* c = nullptr;
                unsigned up = 0;
                if (on_map(tx, ty, x, y))
                    for (; up <= up_max && up <= job_.zoom; ++up)
                        if ((c = cached(job_.zoom - up, x >> up, y >> up)) != nullptr && c->pixels)
                            break;
                if (!c || !c->pixels) {
                    for (std::int32_t i = 0; i < n; ++i)
                        out[i] = ui::grid_pixel(ui::night, wx + i, wy);
                    continue;
                }
                street_ = street_ || c->street;
                // The part of the coarser tile that this one is.
                const auto part = [up](std::uint32_t t, std::int32_t in) noexcept {
                    const auto sub = static_cast<std::int32_t>(t & ((1u << up) - 1));
                    return (sub * px + in) >> up;
                };
                const ui::Pixel* line = c->pixels.get() + part(y, wy - ty * px) * px;
                for (std::int32_t i = 0; i < n; ++i)
                    out[i] = line[part(x, wx - tx * px + i)];
            }
        }
    }

    // ---- which maps there are -----------------------------------------------------
    void scan(Files& files) noexcept {
        found_ = 0;
        other_ = false;
        for (const char* folder : {"MESHABLE/MAPS", "MESHABLE", "", "maps", "map", "tiles"})
            look_in(files, folder, folder[0] == 'm' && folder[3] == 's');
        files.close();
        scanned_ = true;
    }
    // A folder named by a number is a zoom step.
    static int zoom_folder(const char* name) noexcept {
        int v = 0;
        const char* t = name;
        for (; *t >= '0' && *t <= '9' && v < 100; ++t)
            v = v * 10 + (*t - '0');
        return t == name || *t || v > 22 ? -1 : v;
    }
    void look_in(Files& files, const char* folder, bool deeper) noexcept {
        int least = -1, most = -1;
        char name[file_name_max];
        bool is_folder = false;
        for (unsigned i = 0; i < 300 && files.entry(folder, i, name, sizeof name, is_folder); ++i) {
            char path[path_max];
            const int n =
                std::snprintf(path, sizeof path, "%s%s%s", folder, *folder ? "/" : "", name);
            if (n <= 0 || n >= static_cast<int>(sizeof path) || name[0] == '.') continue;
            if (is_folder) {
                const int z = zoom_folder(name);
                if (z >= 0) {
                    least = least < 0 || z < least ? z : least;
                    most = z > most ? z : most;
                } else if (deeper) {
                    look_in(files, path, false);
                }
            } else if (ends_so(name, maps_end) && found_ < sources_.size()) {
                keep_archive(files, path);
            }
        }
        // Zoom folders in the top folder of a card are something else.
        if (least < 0 || !*folder || found_ == sources_.size()) return;
        auto& s = sources_[found_++];
        s = {};
        s.folder = true;
        (void)std::snprintf(s.path, sizeof s.path, "%s", folder);
        s.about.least = static_cast<std::uint8_t>(least);
        s.about.most = static_cast<std::uint8_t>(most);
    }
    void keep_archive(Files& files, const char* path) noexcept {
        if (!files.open(path)) return;
        Archive a{};
        const auto bytes = files.size();
        const bool ok = a.begin(files);
        files.close();
        if (!ok || a.about().kind != Archive::Kind::png) {
            other_ = other_ || a.was_read();
            return;
        }
        auto& s = sources_[found_++];
        s = {};
        (void)std::snprintf(s.path, sizeof s.path, "%s", path);
        s.bytes = bytes;
        s.about = a.about();
        const auto title = title_of(path);
        for (const char* continent : {"North America", "South America", "Europe", "Africa", "Asia",
                                      "Oceania", "Antarctica"})
            if (same_words(title.data(), continent)) s.street = false;
    }

    void release() noexcept {
        front_.reset();
        back_.reset();
        work_.reset();
        for (auto& c : cache_)
            c = {};
        archive_ = {};
        archive_of_ = 0;
        shown_ok_ = finished_ = false;
    }
    // Which maps there are, not what is on the screen; the pictures are drawn anew.
    void forget_maps() noexcept {
        known_ = scanned_ = other_ = again_ = finished_ = shown_ok_ = false;
        found_ = archive_of_ = 0;
        archive_ = {};
        for (auto& c : cache_)
            c.used = 0;
    }
    void forget() noexcept {
        busy_ = again_ = false;
        release();
        card_ = known_ = scanned_ = other_ = false;
        found_ = 0;
        remove_[0] = removing_[0] = 0;
    }

    std::uint16_t width_{}, height_{};
    bool open_{}, look_{}, again_{}, busy_{}, card_{}, known_{}, shown_ok_{}, shown_street_{};
    View wanted_{}, shown_{};
    std::uint32_t number_{};
    char remove_[path_max]{};
    // The task's while busy_.
    char removing_[path_max]{};
    View job_{};
    bool scanned_{}, other_{}, finished_{}, street_{};
    unsigned steps_{};
    std::uint32_t serial_{};
    std::array<Source, 8> sources_{};
    std::size_t found_{};
    std::array<Cached, 16> cache_{};
    Archive archive_{};
    std::size_t archive_of_{};  // which source `archive_` is of, from 1
    std::unique_ptr<ui::Pixel[]> front_{}, back_{};
    std::unique_ptr<std::uint8_t[]> work_{};
};

}  // namespace meshable::map
