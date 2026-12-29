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
// Found on the card: one-file maps (*.pmtiles) of pictures or, since v0.1.259,
// of street data that is drawn here; and folders of tiles (style/zoom/x/y.png);
// at the places Meshable, Meshtastic and MeshCore devices look for them.
#include "../ui/picture.hpp"
#include "png.hpp"
#include "shelf.hpp"
#include "streets.hpp"
#include "view.hpp"

namespace meshable::map {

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
    // taken to be of OpenStreetMap, which does, and street data has the layout of
    // OpenMapTiles, which does, too.
    const char* credit() const noexcept {
        return !shown_ok_                 ? nullptr
               : shown_by_ == By::natural ? "Natural Earth"
               : shown_by_ == By::layout  ? "\xc2\xa9 OpenMapTiles \xc2\xa9 OpenStreetMap"
                                          : "(c) OpenStreetMap";
    }
    // It is written in the picture itself, small, where there is no room for a
    // plate of its own.
    bool credit_inside() const noexcept { return shown_ok_ && shown_by_ == By::layout; }
    // Street maps in light colours, for the sun, or in dark ones.
    void light(bool on) noexcept { light_wanted_ = on; }
    bool light() const noexcept { return light_wanted_; }
    // Whether a map here shows streets around a place, for so many metres.
    bool streets_at(places::Point at, double around) const noexcept {
        constexpr unsigned fine = 14;
        if (!known_) return false;
        for (std::size_t i = 0; i < found_; ++i) {
            const auto& s = sources_[i];
            if (s.folder || s.most() < fine || !s.about.low.valid()) continue;
            const auto low = places::moved(at, -around, -around),
                       high = places::moved(at, around, around);
            if (s.covers(low) && s.covers(high)) return true;
        }
        return false;
    }
    bool knows() const noexcept { return known_; }  // which maps there are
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
            least = any ? std::min(least, s.least()) : s.least();
            most = any ? std::max(most, s.most()) : s.most();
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
            work_.reset(new (std::nothrow) Work);
            if (!front_ || !back_ || !work_) {
                release();
                return false;
            }
        }
        if (light_ != light_wanted_) {  // streets are drawn anew, pictures stay
            for (auto& c : cache_)
                if (c.by == By::layout) c.used = 0;
            light_ = light_wanted_;
            steps_ = 0;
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
        shown_whole_ = whole_;
        shown_light_ = light_;
        shown_by_ = by_;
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
        Missing first{};
        for (std::int32_t ty = tile(job_.y - height_ / 2);
             ty <= tile(job_.y - height_ / 2 + height_ - 1); ++ty)
            for (std::int32_t tx = tile(job_.x - width_ / 2);
                 tx <= tile(job_.x - width_ / 2 + width_ - 1); ++tx) {
                std::uint32_t x = 0, y = 0;
                if (!on_map(tx, ty, x, y)) continue;
                for (unsigned up = 0; up <= up_max && up <= job_.zoom; ++up) {
                    const unsigned z = job_.zoom - up;
                    auto* c = cached(z, x >> up, y >> up);
                    if (!c) {
                        // The street data in memory is good for four tiles: those first.
                        const bool ready = has_raw(z, x >> up, y >> up);
                        if (!first.there || (ready && !first.ready))
                            first = {true, ready, z, x >> up, y >> up};
                    }
                    if (!c || c->drawn) break;
                }
            }
        whole_ = !first.there || steps_ >= steps_max;
        if (!whole_) {
            // Before the first of them: what is there already, larger or smaller,
            // so that nobody looks at an empty grid while streets are drawn.
            const bool glance = !steps_++ && put_together();
            if (!glance) return load(files, first.z, first.x, first.y);
            finished_ = true;
            return;
        }
        (void)put_together();
        finished_ = true;
        steps_ = 0;
    }

private:
    // A tile that no map has is taken from a coarser one, up to this many steps.
    static constexpr unsigned up_max = 4;
    static constexpr unsigned steps_max = 40;  // then the picture is shown as far as it is
    static constexpr std::size_t file_max = 256 * 1024;
    // Street data of a tile, packed and unpacked: the largest of real cities have
    // half of that. Without it a coarser tile is drawn larger.
    static constexpr std::size_t packed_max = 1024 * 1024, raw_max = 2560 * 1024;
    enum class By : std::uint8_t { natural, pictures, layout };

    struct Source {
        bool folder{};
        char path[path_max]{};
        std::uint32_t bytes{};
        Archive::About about{};
        By by{By::pictures};
        bool data() const noexcept { return about.kind == Archive::Kind::streets; }
        // Our zoom steps. A tile of street data is as large as four of ours of the
        // next step, and stays sharp for a few more.
        unsigned least() const noexcept { return about.least + (data() ? 1u : 0u); }
        unsigned most() const noexcept {
            return data() ? std::min(about.most + StreetPainter::steps_more, zoom_max) : about.most;
        }
        bool covers(places::Point p) const noexcept {
            return folder || (p.lat >= about.low.lat && p.lat <= about.high.lat &&
                              p.lon >= about.low.lon && p.lon <= about.high.lon);
        }
    };
    // A tile as it was drawn, and the names that may stand on it.
    struct Drawn {
        ui::Pixel pixels[tile_px * tile_px];
        std::array<StreetName, StreetPainter::names_max> names;
        std::size_t names_size;
    };
    struct Cached {
        std::uint8_t z{};
        std::uint32_t x{}, y{}, used{};  // used: 0 for a free place
        std::unique_ptr<Drawn> drawn{};  // null: no map has it
        By by{};
    };
    struct Missing {
        bool there{}, ready{};
        unsigned z{};
        std::uint32_t x{}, y{};
    };
    // Memory for unpacking pictures and for drawing streets: one or the other.
    struct Work {
        alignas(8) std::uint8_t room[std::max(png_work, StreetPainter::room)];
        StreetPainter painter{room};
        Names names{};
        bool used{};  // by a picture: the painter wants it clean
    };

    bool up_to_date() const noexcept {
        return shown_ok_ && shown_whole_ && shown_ == wanted_ && shown_light_ == light_wanted_;
    }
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
        auto drawn = std::move(to->drawn);
        *to = {static_cast<std::uint8_t>(z), x, y, serial_, nullptr, {}};
        if (!drawn) drawn.reset(new (std::nothrow) Drawn);
        if (!drawn) return;
        View middle{static_cast<std::uint8_t>(z),
                    static_cast<std::int32_t>(x * tile_px + tile_px / 2),
                    static_cast<std::int32_t>(y * tile_px + tile_px / 2)};
        for (std::size_t i = 0; i < found_; ++i) {
            const auto& s = sources_[i];
            if (z < s.least() || z > s.most() || !near(s, middle)) continue;
            drawn->names_size = 0;
            if (!(s.data() ? draw_streets(files, i, z, x, y, *drawn)
                           : paint(files, i, z, x, y, drawn->pixels)))
                continue;
            to->drawn = std::move(drawn);
            to->by = s.by;
            return;
        }
    }
    // Which tile of street data holds this one of ours: so many steps up.
    unsigned steps_up(const Source& s, unsigned z) const noexcept {
        return z - std::min<unsigned>(z - 1, s.about.most);
    }
    bool has_raw(unsigned z, std::uint32_t x, std::uint32_t y) const noexcept {
        if (!raw_ || !raw_of_ || raw_of_ > found_) return false;
        const auto& s = sources_[raw_of_ - 1];
        if (z < s.least() || z > s.most()) return false;
        const auto up = steps_up(s, z);
        return raw_z_ == z - up && raw_x_ == x >> up && raw_y_ == y >> up;
    }
    bool draw_streets(Files& files, std::size_t index, unsigned z, std::uint32_t x, std::uint32_t y,
                      Drawn& out) noexcept {
        const auto& s = sources_[index];
        const auto up = steps_up(s, z);
        if (raw_of_ != index + 1 || !has_raw(z, x, y)) {
            raw_.reset();
            raw_of_ = 0;
            Archive::Tile at{};
            auto packed = fetch(files, index, z - up, x >> up, y >> up, packed_max, at);
            if (!packed) return false;
            raw_size_ = Inflate::gzip_size(packed.get(), at.size);
            if (raw_size_) {
                if (raw_size_ <= raw_max) raw_.reset(new (std::nothrow) std::uint8_t[raw_size_]);
                if (!raw_ ||
                    Inflate::gzip(packed.get(), at.size, raw_.get(), raw_size_) != raw_size_) {
                    raw_.reset();
                    return false;
                }
            } else {  // as it is
                raw_ = std::move(packed);
                raw_size_ = at.size;
            }
            raw_of_ = index + 1;
            raw_z_ = z - up;
            raw_x_ = x >> up;
            raw_y_ = y >> up;
        }
        if (work_->used) {
            work_->painter.brush().clean();
            work_->used = false;
        }
        work_->painter.tile(raw_.get(), raw_size_, raw_z_, z, x, y,
                            light_ ? light_streets : dark_streets, street_size(width_), out.pixels,
                            out.names.data(), out.names_size);
        return true;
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
    // The bytes of a tile, or null: it is not there, or larger than `most`.
    std::unique_ptr<std::uint8_t[]> fetch(Files& files, std::size_t index, unsigned z,
                                          std::uint32_t x, std::uint32_t y, std::size_t most,
                                          Archive::Tile& at) noexcept {
        const auto& s = sources_[index];
        char path[path_max + 32];
        if (s.folder)
            (void)std::snprintf(path, sizeof path, "%s/%u/%lu/%lu.png", s.path, z,
                                static_cast<unsigned long>(x), static_cast<unsigned long>(y));
        else
            (void)std::snprintf(path, sizeof path, "%s", s.path);
        if (!files.open(path)) return nullptr;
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
        ok = ok && at.size && at.size <= most;
        std::unique_ptr<std::uint8_t[]> packed(ok ? new (std::nothrow) std::uint8_t[at.size]
                                                  : nullptr);
        if (packed && !files.read(at.at, packed.get(), at.size)) packed.reset();
        files.close();
        return packed;
    }
    bool paint(Files& files, std::size_t index, unsigned z, std::uint32_t x, std::uint32_t y,
               ui::Pixel* out) noexcept {
        Archive::Tile at{};
        const auto packed = fetch(files, index, z, x, y, file_max, at);
        work_->used = true;
        return packed && Png::tile(packed.get(), at.size, work_->room, out);
    }
    // The picture from the tiles there are. Where one is missing a coarser one
    // stands in for it, drawn larger, or the four finer ones, drawn smaller.
    // False: nothing at all is there.
    bool put_together() noexcept {
        by_ = By::natural;
        const std::int32_t left = job_.x - width_ / 2, top = job_.y - height_ / 2,
                           px = static_cast<std::int32_t>(tile_px);
        bool any = false, named = false;
        auto& names = work_->names;
        names.begin(back_.get(), width_, height_, street_size(width_).names);
        names.keep_free(0, height_ - (width_ > 400 ? 40 : 28), 112, height_);  // the scale
        for (std::int32_t ty = tile(top); ty <= tile(top + height_ - 1); ++ty)
            for (std::int32_t tx = tile(left); tx <= tile(left + width_ - 1); ++tx) {
                const Area on{std::max<std::int32_t>(tx * px - left, 0),
                              std::max<std::int32_t>(ty * px - top, 0),
                              std::min<std::int32_t>((tx + 1) * px - left, width_),
                              std::min<std::int32_t>((ty + 1) * px - top, height_)};
                std::uint32_t x = 0, y = 0;
                const Cached* c = nullptr;
                unsigned up = 0;
                const bool there = on_map(tx, ty, x, y);
                if (there)
                    for (; up <= up_max && up <= job_.zoom; ++up)
                        if ((c = cached(job_.zoom - up, x >> up, y >> up)) != nullptr && c->drawn)
                            break;
                if (c && c->drawn) {
                    any = true;
                    by_ = std::max(by_, c->by);
                    larger(*c->drawn, up, x, y, tx * px - left, ty * px - top, on);
                    if (!up && c->drawn->names_size) {
                        named = true;
                        names.add(c->drawn->names.data(), c->drawn->names_size, tx * px - left,
                                  ty * px - top);
                    }
                } else {
                    any = smaller(there, x, y, tx * px - left, ty * px - top, on) || any;
                }
            }
        const auto& look = light_ ? light_streets : dark_streets;
        if (by_ == By::layout)
            names.credit("\xc2\xa9 OpenMapTiles \xc2\xa9 OpenStreetMap", work_->painter.brush(),
                         look);
        if (named) names.draw(work_->painter.brush(), look);
        return any;
    }
    struct Area {
        std::int32_t left, top, right, bottom;  // one after the last
    };
    void larger(const Drawn& from, unsigned up, std::uint32_t x, std::uint32_t y, std::int32_t left,
                std::int32_t top, const Area& on) noexcept {
        // The part of the coarser tile that this one is.
        const auto part = [up](std::uint32_t t, std::int32_t in) noexcept {
            const auto sub = static_cast<std::int32_t>(t & ((1u << up) - 1));
            return static_cast<std::size_t>(sub * static_cast<std::int32_t>(tile_px) + in) >> up;
        };
        for (auto row = on.top; row < on.bottom; ++row) {
            const ui::Pixel* line = from.pixels + part(y, row - top) * tile_px;
            ui::Pixel* out = back_.get() + row * width_;
            if (up)
                for (auto at = on.left; at < on.right; ++at)
                    out[at] = line[part(x, at - left)];
            else
                std::memcpy(out + on.left, line + (on.left - left),
                            static_cast<std::size_t>(on.right - on.left) * sizeof *out);
        }
    }
    // From the four tiles of the next step, every second pixel. Where there is
    // nothing: the grid.
    bool smaller(bool there, std::uint32_t x, std::uint32_t y, std::int32_t left, std::int32_t top,
                 const Area& on) noexcept {
        constexpr auto half = static_cast<std::int32_t>(tile_px / 2);
        const Drawn* from[4]{};
        bool any = false;
        for (unsigned i = 0; i < 4 && there && job_.zoom < zoom_max; ++i)
            if (const auto* c = cached(job_.zoom + 1u, x * 2 + (i & 1), y * 2 + (i >> 1));
                c && c->drawn) {
                from[i] = c->drawn.get();
                by_ = std::max(by_, c->by);
                any = true;
            }
        for (auto row = on.top; row < on.bottom; ++row)
            for (auto at = on.left; at < on.right; ++at) {
                const auto ix = at - left, iy = row - top;
                const auto* d = from[(ix >= half ? 1 : 0) + (iy >= half ? 2 : 0)];
                back_[static_cast<std::size_t>(row * width_ + at)] =
                    d ? d->pixels[static_cast<std::size_t>((iy % half) * 2) * tile_px +
                                  static_cast<std::size_t>((ix % half) * 2)]
                      : ui::grid_pixel(ui::night, job_.x - width_ / 2 + at,
                                       job_.y - height_ / 2 + row);
            }
        return any;
    }

    // ---- which maps there are -----------------------------------------------------
    void scan(Files& files) noexcept {
        found_ = 0;
        other_ = false;
        for (const char* folder : {"MESHABLE/MAPS", "MESHABLE", "", "maps", "map", "tiles"})
            look_in(files, folder, folder[0] == 'm' && folder[3] == 's');
        files.close();
        // Streets that are drawn here before pictures of the same place.
        std::stable_partition(sources_.begin(),
                              sources_.begin() + static_cast<std::ptrdiff_t>(found_),
                              [](const Source& s) noexcept { return s.data(); });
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
        if (!ok || a.about().kind == Archive::Kind::other) {
            other_ = other_ || a.was_read();
            return;
        }
        auto& s = sources_[found_++];
        s = {};
        (void)std::snprintf(s.path, sizeof s.path, "%s", path);
        s.bytes = bytes;
        s.about = a.about();
        if (s.data()) s.by = By::layout;
        const auto title = title_of(path);
        for (const char* continent : {"North America", "South America", "Europe", "Africa", "Asia",
                                      "Oceania", "Antarctica"})
            if (!s.data() && same_words(title.data(), continent)) s.by = By::natural;
    }

    void release() noexcept {
        front_.reset();
        back_.reset();
        work_.reset();
        for (auto& c : cache_)
            c = {};
        archive_ = {};
        archive_of_ = 0;
        drop_raw();
        shown_ok_ = finished_ = false;
    }
    void drop_raw() noexcept {
        raw_.reset();
        raw_of_ = 0;
    }
    // Which maps there are, not what is on the screen; the pictures are drawn anew.
    void forget_maps() noexcept {
        known_ = scanned_ = other_ = again_ = finished_ = shown_ok_ = false;
        found_ = archive_of_ = 0;
        archive_ = {};
        drop_raw();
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
    bool open_{}, look_{}, again_{}, busy_{}, card_{}, known_{};
    bool shown_ok_{}, shown_whole_{}, shown_light_{}, light_wanted_{};
    By shown_by_{};
    View wanted_{}, shown_{};
    std::uint32_t number_{};
    char remove_[path_max]{};
    // The task's while busy_.
    char removing_[path_max]{};
    View job_{};
    bool scanned_{}, other_{}, finished_{}, whole_{}, light_{};
    By by_{};
    unsigned steps_{};
    std::uint32_t serial_{};
    std::array<Source, Shelf::capacity> sources_{};
    std::size_t found_{};
    std::array<Cached, 16> cache_{};
    Archive archive_{};
    std::size_t archive_of_{};  // which source `archive_` is of, from 1
    // The street data drawn last, unpacked, and which it is: source, from 1.
    std::unique_ptr<std::uint8_t[]> raw_{};
    std::size_t raw_size_{}, raw_of_{};
    unsigned raw_z_{};
    std::uint32_t raw_x_{}, raw_y_{};
    std::unique_ptr<ui::Pixel[]> front_{}, back_{};
    std::unique_ptr<Work> work_{};
};

}  // namespace meshable::map
