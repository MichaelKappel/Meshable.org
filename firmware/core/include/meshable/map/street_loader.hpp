#pragma once
// Fetches the streets around places from OpenFreeMap (v0.1.259), a free map
// service, and puts them on the card: one file for each place, with the name of
// the town, that another device can be given like any other map.
//
// The service's terms (openfreemap.org/tos, December 19, 2026) allow this for
// areas for offline use: each download started by the user, at most 3,000 tiles
// and 50 MB, at most four requests at once, sent with a name that tells which app
// asks. This keeps to them: one request at a time, and an end when it is enough.
//
// Two sides use it, as with Share: the main loop says what is wanted and reads
// how far it is; the card's task does the work, a short round for each job.
#include "answer.hpp"
#include "lanes.hpp"
#include "letters.hpp"
#include "vector.hpp"
#include "viewer.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace meshable::map {

// What is fetched around a place: the tile of step 12 it is on and the eight
// around it, about 20 km across in Europe and the United States. Whoever sees such
// a map cannot tell from it where in the middle one somebody lives.
class StreetArea {
public:
    static constexpr unsigned least = 8, most = 14, step = 12;
    static constexpr std::size_t tiles_max = 220;

    explicit StreetArea(places::Point p) noexcept {
        const auto v = view_of(p, step);
        const auto side = std::int32_t{1} << step;
        x_ = v.x / static_cast<std::int32_t>(tile_px);
        y_ = v.y / static_cast<std::int32_t>(tile_px);
        // At the date line and at the poles it ends.
        left_ = std::max<std::int32_t>(0, x_ - 1);
        top_ = std::max<std::int32_t>(0, y_ - 1);
        right_ = std::min(side - 1, x_ + 1);
        bottom_ = std::min(side - 1, y_ + 1);
    }
    bool same(const StreetArea& o) const noexcept { return x_ == o.x_ && y_ == o.y_; }
    // The tiles of one step, from the first to the last.
    struct Range {
        std::uint32_t left, top, right, bottom;
        std::size_t size() const noexcept {
            return std::size_t{right - left + 1} * (bottom - top + 1);
        }
    };
    Range range(unsigned z) const noexcept {
        const auto one = [z](std::int32_t v, bool last) noexcept {
            const auto u = static_cast<std::uint32_t>(v);
            return z < step ? u >> (step - z)
                            : ((u + (last ? 1 : 0)) << (z - step)) - (last ? 1 : 0);
        };
        return {one(left_, false), one(top_, false), one(right_, true), one(bottom_, true)};
    }
    std::size_t size() const noexcept {
        std::size_t n = 0;
        for (unsigned z = least; z <= most; ++z)
            n += range(z).size();
        return n;
    }
    // Its corners, south-west and north-east.
    void corners(places::Point& low, places::Point& high) const noexcept {
        const auto px = static_cast<std::int32_t>(tile_px);
        low = point_of({step, left_ * px, (bottom_ + 1) * px});
        high = point_of({step, (right_ + 1) * px, top_ * px});
    }

    // Whether a place lies in it, with so many metres around.
    bool covers(places::Point p, double around) const noexcept {
        places::Point low{}, high{};
        corners(low, high);
        const auto a = places::moved(p, -around, -around), b = places::moved(p, around, around);
        return a.lat >= low.lat && b.lat <= high.lat && a.lon >= low.lon && b.lon <= high.lon;
    }

private:
    std::int32_t x_, y_, left_, top_, right_, bottom_;
};

class StreetLoader {
public:
    static constexpr const char *host = "tiles.openfreemap.org", *front = "/planet";
    static constexpr std::size_t places_max = 8;
    static constexpr unsigned pieces_max = 3000;
    static constexpr std::uint32_t bytes_max = 50000000;

    enum class Phase : std::uint8_t { idle, waiting, going, done, failed };
    struct Report {
        Phase phase{};
        Trouble trouble{};
        Title name{};           // of the map that was put on the card last
        unsigned at{}, of{};    // pieces, of all places
        std::uint32_t bytes{};  // that came
        unsigned maps{};        // that are whole and on the card
        bool more{};            // the terms ended it before everything was there
        unsigned answer{};      // the number of the service's last answer: 200 is good
        std::uint64_t moved{};  // when the last byte came, or it began
    };

    // ---- the main loop ----------------------------------------------------------
    // `agent`: how this app is called, for the service.
    void load(Lanes& web, const places::Point* places, std::size_t n, const char* agent) noexcept {
        wish_ = {};
        wish_.lanes = &web;
        for (std::size_t i = 0; i < n && wish_.size < places_max; ++i)
            wish_.places[wish_.size++] = places[i];
        agent_ = agent;
        wished_ = true;
        shown_ = {};
        shown_.phase = Phase::waiting;
        for (std::size_t i = 0; i < wish_.size; ++i)
            shown_.of += static_cast<unsigned>(StreetArea{wish_.places[i]}.size());
    }
    void stop() noexcept {
        wish_ = {};
        wished_ = true;
        shown_ = {};
    }
    const Report& report() const noexcept { return shown_; }
    bool active() const noexcept { return lanes_ || (wished_ && wish_.lanes); }
    // Once after each: the maps on the card have changed.
    bool take_change() noexcept {
        const bool changed = changed_;
        changed_ = false;
        return changed;
    }

    // ---- the card service, in the main loop -------------------------------------
    void card_in() noexcept { card_ = true; }
    void card_out() noexcept {
        card_ = busy_ = false;
        if (!active()) return;
        lanes_ = nullptr;
        wished_ = false;
        work_.reset();
        shown_.phase = Phase::failed;
        shown_.trouble = Trouble::no_card;
    }
    bool take(std::uint64_t now) noexcept {
        if (busy_ || !card_) return false;
        if (wished_) start_over();
        now_ = now;
        if (!drop_ && (!lanes_ || shown_.phase == Phase::failed || shown_.phase == Phase::done ||
                       now < pause_))
            return false;
        busy_ = true;
        return true;
    }
    void done() noexcept {
        busy_ = false;
        if (wished_) return;  // what came of it is not wanted any more
        shown_ = state_;
        changed_ = changed_ || change_;
        change_ = false;
    }

    // ---- the card's task ----------------------------------------------------------
    void work(Files& files) noexcept {
        if (drop_) {
            drop_ = false;
            files.drop_part();
        }
        if (!lanes_) return;
        if (!work_ || !write_) return fail(files, Trouble::no_memory);
        if (!state_.moved) state_.moved = now_;
        bool waited = false;
        for (unsigned round = 0; round < rounds && !over() && now_ >= pause_; ++round) {
            lanes_->attend();
            if (go_on(files)) {
                state_.moved = now_;
                continue;
            }
            if (waited || over()) break;
            waited = true;
            lanes_->wait(wait_ms);
        }
        if (!over() && now_ >= pause_ && now_ - state_.moved > quiet_ms) again(files);
        files.close();
    }

private:
    static constexpr unsigned rounds = 8, wait_ms = 20, tries_max = 6;
    static constexpr std::uint64_t quiet_ms = 15000;
    // As in Share: a piece the card can be written from directly.
    static constexpr std::size_t piece = 12 * 1024;
    static constexpr std::size_t body_max = 1024 * 1024, about_max = 256 * 1024;
    // The front of the file is kept free for the list of its tiles.
    static constexpr std::uint32_t front_size = 16384;

    struct Wish {
        Lanes* lanes{};
        std::array<places::Point, places_max> places{};
        std::size_t size{};
    };
    struct Tile {
        std::uint32_t id;  // its number on the curve
        std::uint32_t x, y;
        std::uint32_t size;  // bytes in the file; 0: the service has nothing there
        std::uint8_t z;
    };
    // The town that gives a map its name.
    struct Town {
        char name[StreetName::text_max + 1]{};
        double off{};  // smaller is better
    };
    struct Work {
        std::array<Tile, StreetArea::tiles_max> tiles{};
        std::array<char, 4096> in{};
        Town town{};
        std::uint32_t values[4096];
        char request[320];
    };
    enum class Step : std::uint8_t { dial, reach, ask, hear };

    void start_over() noexcept {
        wished_ = false;
        lanes_ = wish_.lanes;
        state_ = {};
        state_.phase = lanes_ ? Phase::waiting : Phase::idle;
        places_ = wish_.places;
        places_size_ = wish_.size;
        drop_ = part_;
        part_ = change_ = false;
        step_ = Step::dial;
        tries_ = 0;
        pause_ = 0;
        area_ = 0;
        way_[0] = 0;
        in_at_ = in_size_ = write_size_ = body_size_ = body_room_ = 0;
        body_.reset();
        work_.reset();
        write_.reset();
        if (!lanes_) return;
        work_.reset(new (std::nothrow) Work);
        write_.reset(new (std::nothrow) std::uint8_t[piece]);
        for (std::size_t i = 0; i < places_size_; ++i)
            state_.of += static_cast<unsigned>(StreetArea{places_[i]}.size());
    }
    bool over() const noexcept {
        return state_.phase == Phase::failed || state_.phase == Phase::done;
    }
    void fail(Files& files, Trouble why) noexcept {
        state_.phase = Phase::failed;
        state_.trouble = why;
        end(files);
    }
    void end(Files& files) noexcept {
        if (part_) files.drop_part();
        part_ = false;
        if (lanes_) lanes_->close(0);
        body_.reset();
    }
    // The connection anew, for the piece that is due.
    bool again(Files& files) noexcept {
        lanes_->close(0);
        step_ = Step::dial;
        state_.moved = now_;
        if (++tries_ >= tries_max) fail(files, Trouble::lost);
        return false;
    }

    // ---- one step ------------------------------------------------------------------
    bool go_on(Files& files) noexcept {
        switch (step_) {
            case Step::dial:
                in_at_ = in_size_ = 0;
                if (!lanes_->dial()) return false;
                step_ = Step::reach;
                return true;
            case Step::reach:
                if (!lanes_->open(0)) return false;
                ask();
                return true;
            case Step::ask: {
                const int n =
                    lanes_->write(0, work_->request + request_at_, request_size_ - request_at_);
                if (n < 0) return again(files);
                request_at_ += static_cast<std::size_t>(n);
                if (request_at_ == request_size_) step_ = Step::hear;
                return n > 0;
            }
            case Step::hear:
                return hear(files);
        }
        return false;
    }
    // The next question: where the tiles are, or for one of them.
    void ask() noexcept {
        auto& w = *work_;
        char path[path_room + 24];
        if (!*way_)
            (void)std::snprintf(path, sizeof path, "%s", front);
        else
            way_to(w.tiles[at_], path, sizeof path);
        // The service keeps its tiles packed, but what stands in front of it unpacks
        // them, to half as much again, for those who do not say this.
        const int n = std::snprintf(w.request, sizeof w.request,
                                    "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\n"
                                    "Accept: */*\r\n%sConnection: keep-alive\r\n\r\n",
                                    path, host, agent_, *way_ ? "Accept-Encoding: gzip\r\n" : "");
        request_size_ =
            n > 0 ? std::min<std::size_t>(static_cast<std::size_t>(n), sizeof w.request - 1) : 0;
        request_at_ = 0;
        answer_.begin();
        body_size_ = 0;
        too_much_ = false;
        step_ = Step::ask;
    }
    void way_to(const Tile& t, char* out, std::size_t room) const noexcept {
        std::size_t n = 0;
        for (const char* p = way_; *p && n + 12 < room;) {
            if (*p != '{') {
                out[n++] = *p++;
                continue;
            }
            const auto v = p[1] == 'z' ? t.z : p[1] == 'x' ? t.x : t.y;
            n += static_cast<std::size_t>(
                std::snprintf(out + n, room - n, "%lu", static_cast<unsigned long>(v)));
            p += 3;
        }
        out[n] = 0;
    }
    bool hear(Files& files) noexcept {
        auto& w = *work_;
        if (in_at_ == in_size_) {
            const int n = lanes_->read(0, w.in.data(), w.in.size());
            if (n < 0) return again(files);
            if (n == 0) return false;
            in_at_ = 0;
            in_size_ = static_cast<std::size_t>(n);
        }
        in_at_ += answer_.take(w.in.data() + in_at_, in_size_ - in_at_,
                               [this](const char* data, std::size_t n) noexcept { keep(data, n); });
        if (answer_.at() == Answer::At::bad) {
            fail(files, Trouble::refused);
            return true;
        }
        if (too_much_) {  // larger than any tile of a city: this one is left out
            if (!*way_) {
                fail(files, Trouble::refused);
                return true;
            }
            lanes_->close(0);
            step_ = Step::dial;
            body_size_ = 0;
            return tile_done(files);
        }
        if (!answer_.whole()) return true;
        const auto status = state_.answer = answer_.status();
        if (status == 429 || status >= 500) {
            // Busy: later, as late as it says.
            const auto tried = tries_;
            (void)again(files);
            pause_ = now_ + 1000ull * std::max(1u, std::min(60u, answer_.wait() ? answer_.wait()
                                                                                : 1u << tried));
            return true;
        }
        const bool nothing = status == 204 || status == 404;
        if (status != 200 && !(nothing && *way_)) {
            fail(files, Trouble::refused);
            return true;
        }
        if (nothing) body_size_ = 0;
        tries_ = 0;
        const bool last = answer_.last();
        if (last) lanes_->close(0);
        const bool ok = *way_ ? tile_done(files) : found_way(files);
        if (!ok || over()) return true;
        if (last)
            step_ = Step::dial;
        else
            ask();
        return true;
    }
    void keep(const char* data, std::size_t n) noexcept {
        const auto most = *way_ ? body_max : about_max;
        if (too_much_ || body_size_ + n > most || answer_.length() > most) {
            too_much_ = true;
            return;
        }
        if (body_size_ + n > body_room_) {
            const auto room = std::max<std::size_t>({answer_.length(), body_size_ + n,
                                                     std::min<std::size_t>(body_room_ * 2, most),
                                                     std::size_t{16384}});
            std::unique_ptr<std::uint8_t[]> larger(new (std::nothrow) std::uint8_t[room]);
            if (!larger) {
                too_much_ = true;
                return;
            }
            if (body_size_) std::memcpy(larger.get(), body_.get(), body_size_);
            body_ = std::move(larger);
            body_room_ = room;
        }
        std::memcpy(body_.get() + body_size_, data, n);
        body_size_ += n;
        state_.bytes += static_cast<std::uint32_t>(n);
    }

    // ---- where the tiles are ---------------------------------------------------------
    // The service says it in a list of facts: "tiles":["https://.../{z}/{x}/{y}.pbf"].
    // Only an address of its own counts, and only with signs an address has.
    bool found_way(Files& files) noexcept {
        unpack_facts();
        const char *text = reinterpret_cast<const char*>(body_.get()), *end = text + body_size_;
        const auto find = [end](const char* from, const char* word) noexcept -> const char* {
            const auto n = std::strlen(word);
            for (; from && from + n <= end; ++from)
                if (std::memcmp(from, word, n) == 0) return from + n;
            return nullptr;
        };
        // Slashes may be written as "\/".
        char all[path_room + 48];
        std::size_t n = 0;
        const char* t = find(find(text, "\"tiles\""), "\"");
        for (; t && t < end && *t != '"' && n + 1 < sizeof all; ++t)
            if (*t != '\\') all[n++] = *t;
        all[n] = 0;
        char start[64];
        const auto from =
            static_cast<std::size_t>(std::snprintf(start, sizeof start, "https://%s/", host) - 1);
        bool ok = t && t < end && *t == '"' && std::strncmp(all, start, from + 1) == 0 &&
                  n - from < sizeof way_;
        for (std::size_t i = from; ok && i < n; ++i) {
            const char c = lower(all[i]);
            ok =
                (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c && std::strchr("/._-{}", c));
        }
        if (ok) std::memcpy(way_, all + from, n - from + 1);
        ok = ok && std::strstr(way_, "{z}") && std::strstr(way_, "{x}") && std::strstr(way_, "{y}");
        // Nothing in curly brackets but these three.
        for (const char* p = way_; ok && *p; ++p)
            if (*p == '{') ok = std::strchr("zxy", p[1]) && p[1] && p[2] == '}';
        state_.bytes = 0;
        if (!ok) {
            way_[0] = 0;
            fail(files, Trouble::refused);
            return false;
        }
        return begin_area(files);
    }

    // Packed, though nobody asked for that.
    void unpack_facts() noexcept {
        const auto size = Inflate::gzip_size(body_.get(), body_size_);
        if (!size || size > about_max) return;
        std::unique_ptr<std::uint8_t[]> plain(new (std::nothrow) std::uint8_t[size]);
        if (!plain || !Inflate::gzip(body_.get(), body_size_, plain.get(), size)) return;
        body_ = std::move(plain);
        body_room_ = body_size_ = size;
    }

    // ---- one place ---------------------------------------------------------------------
    bool begin_area(Files& files) noexcept {
        if (area_ == places_size_) {
            if (!state_.maps) {
                fail(files, Trouble::refused);
                return false;
            }
            state_.phase = Phase::done;
            end(files);
            return true;
        }
        auto& w = *work_;
        const StreetArea area{places_[area_]};
        if (state_.at + area.size() > pieces_max || state_.bytes >= bytes_max) {
            state_.more = true;
            state_.phase = Phase::done;
            end(files);
            return true;
        }
        size_ = 0;
        for (unsigned z = StreetArea::least; z <= StreetArea::most; ++z) {
            const auto r = area.range(z);
            const auto from = size_;
            for (auto y = r.top; y <= r.bottom; ++y)
                for (auto x = r.left; x <= r.right && size_ < w.tiles.size(); ++x)
                    w.tiles[size_++] = {static_cast<std::uint32_t>(tile_number(z, x, y)), x, y, 0,
                                        static_cast<std::uint8_t>(z)};
            // Along the curve: so they lie in the file, too, in the order they are
            // looked for.
            std::sort(w.tiles.begin() + static_cast<std::ptrdiff_t>(from),
                      w.tiles.begin() + static_cast<std::ptrdiff_t>(size_),
                      [](const Tile& a, const Tile& b) noexcept { return a.id < b.id; });
        }
        at_ = 0;
        written_ = 0;
        w.town = {};
        state_.phase = Phase::going;
        part_ = files.begin_part();
        std::memset(write_.get(), 0, piece);
        for (std::uint32_t left = front_size; part_ && left;) {
            const auto n = std::min<std::uint32_t>(left, piece);
            if (!files.append(write_.get(), n)) return no_card(files);
            left -= n;
        }
        return part_ || no_card(files);
    }
    bool no_card(Files& files) noexcept {
        std::uint64_t free = 0;
        const bool full = files.room(free) && free < 1024 * 1024;
        fail(files, full ? Trouble::no_room : Trouble::card_error);
        return false;
    }
    bool tile_done(Files& files) noexcept {
        auto& w = *work_;
        auto& t = w.tiles[at_];
        ++state_.at;
        const auto* b = body_.get();
        // Nothing, packed.
        if (body_size_ > 1 && b[0] == 0x1f && b[1] == 0x8b && !Inflate::gzip_size(b, body_size_))
            body_size_ = 0;
        if (body_size_) {
            const bool packed = Inflate::gzip_size(b, body_size_) != 0;
            // A page to sign in on instead of a map: some networks do that.
            if (!packed && b[0] != 0x1a) {
                fail(files, Trouble::refused);
                return false;
            }
            if (t.z >= 10 && t.z <= StreetArea::step) look_for_town(t, packed);
            if (!(packed ? put(files, b, body_size_) : put_packed(files, b, body_size_)))
                return no_card(files);
            t.size = static_cast<std::uint32_t>(packed ? body_size_ : packed_size(body_size_));
            written_ += t.size;
        }
        body_size_ = 0;
        const bool enough = state_.bytes > bytes_max;
        if (enough) state_.more = true;
        // What there is by then is a map, too: from the coarse to the fine.
        if (++at_ < size_ && !enough) return true;
        return finish_area(files);
    }
    bool put(Files& files, const std::uint8_t* data, std::size_t n) noexcept {
        while (n) {
            const auto part = std::min(n, piece - write_size_);
            std::memcpy(write_.get() + write_size_, data, part);
            write_size_ += part;
            data += part;
            n -= part;
            if (write_size_ == piece && !flush(files)) return false;
        }
        return true;
    }
    bool flush(Files& files) noexcept {
        const bool ok = !write_size_ || files.append(write_.get(), write_size_);
        write_size_ = 0;
        return ok;
    }
    // All tiles of a file are packed the same way. One that came as it is gets the
    // wrapping without being made smaller.
    static constexpr std::size_t block = 65535;
    static std::size_t packed_size(std::size_t n) noexcept {
        return 18 + n + 5 * ((n + block - 1) / block);
    }
    bool put_packed(Files& files, const std::uint8_t* data, std::size_t n) noexcept {
        const std::uint8_t head[] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255};
        if (!put(files, head, sizeof head)) return false;
        for (std::size_t at = 0; at < n; at += block) {
            const auto part = std::min(n - at, block);
            const auto low = static_cast<std::uint8_t>(part),
                       high = static_cast<std::uint8_t>(part >> 8);
            const std::uint8_t before[] = {static_cast<std::uint8_t>(at + part == n), low, high,
                                           static_cast<std::uint8_t>(~low),
                                           static_cast<std::uint8_t>(~high)};
            if (!put(files, before, sizeof before) || !put(files, data + at, part)) return false;
        }
        std::uint32_t crc = 0xffffffffu;
        for (std::size_t i = 0; i < n; ++i) {
            crc ^= data[i];
            for (int k = 0; k < 8; ++k)
                crc = crc & 1 ? 0xedb88320u ^ crc >> 1 : crc >> 1;
        }
        std::uint8_t tail[8];
        le32(tail, ~crc);
        le32(tail + 4, static_cast<std::uint32_t>(n));
        return put(files, tail, sizeof tail);
    }
    static void le32(std::uint8_t* out, std::uint32_t v) noexcept {
        for (int i = 0; i < 4; ++i)
            out[i] = static_cast<std::uint8_t>(v >> (8 * i));
    }

    // ---- its name ------------------------------------------------------------------------
    struct Finder {  // the first point of a place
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
    // The nearest town, where a large one may be farther away than a small one.
    void look_for_town(const Tile& t, bool packed) noexcept {
        auto& w = *work_;
        const auto* raw = body_.get();
        auto size = body_size_;
        std::unique_ptr<std::uint8_t[]> room;
        if (packed) {
            size = Inflate::gzip_size(raw, body_size_);
            if (size > body_max) return;
            room.reset(new (std::nothrow) std::uint8_t[size]);
            if (!room || Inflate::gzip(raw, body_size_, room.get(), size) != size) return;
            raw = room.get();
        }
        ByteRun body;
        if (!find_layer({raw, raw + size}, "place", body)) return;
        Layer& layer = layer_;
        if (!layer.open(body, raw, w.values, sizeof w.values / sizeof *w.values)) return;
        const auto here = view_of(places_[area_], t.z);
        const double each = metres_per_px(here), side = tile_px;
        for (Feature f; layer.next(f);) {
            const auto kind = layer.value(f[Tag::kind]);
            const double large = kind.text.is("city")      ? 5
                                 : kind.text.is("town")    ? 2.5
                                 : kind.text.is("village") ? 1
                                 : kind.text.is("hamlet")  ? 0.4
                                                           : 0;
            auto name = layer.value(f[Tag::latin]);
            if (!name.is_text || !name.text.more()) name = layer.value(f[Tag::name]);
            if (large <= 0 || !name.is_text || !name.text.more() ||
                name.text.left() > StreetName::text_max)
                continue;
            Finder at;
            walk(f.geometry, at);
            if (!at.there) continue;
            const double unit = side / layer.extent();
            const double dx = (t.x * side + at.x * unit) - here.x,
                         dy = (t.y * side + at.y * unit) - here.y;
            const double off = std::sqrt(dx * dx + dy * dy) * each / large;
            char text[sizeof w.town.name];
            std::memcpy(text, name.text.here(), name.text.left());
            text[name.text.left()] = 0;
            if ((*w.town.name && off >= w.town.off) || !can_write(text)) continue;
            std::memcpy(w.town.name, text, sizeof text);
            w.town.off = off;
        }
    }
    Title title() const noexcept {
        char text[2 * StreetName::text_max + 4];
        const auto& p = places_[area_];
        if (*work_->town.name)
            plain_name(work_->town.name, text, sizeof text);
        else
            (void)std::snprintf(text, sizeof text, "Map %.2f %.2f", p.lat * 1e-7, p.lon * 1e-7);
        return harmless(text);
    }

    // ---- its list of tiles, in front -------------------------------------------------------
    bool finish_area(Files& files) noexcept {
        auto& w = *work_;
        if (!flush(files)) return no_card(files);
        std::uint8_t* out = write_.get();
        std::memset(out, 0, Archive::head_size);
        std::size_t n = Archive::head_size, tiles = 0;
        const auto number = [out, &n](std::uint32_t v) noexcept {
            for (; v > 127; v >>= 7)
                out[n++] = static_cast<std::uint8_t>(v | 128);
            out[n++] = static_cast<std::uint8_t>(v);
        };
        for (std::size_t i = 0; i < size_; ++i)
            tiles += w.tiles[i].size != 0;
        if (!tiles) {  // the service has nothing there at all
            files.drop_part();
            part_ = false;
            return next_area(files);
        }
        number(static_cast<std::uint32_t>(tiles));
        std::uint32_t last = 0, least = 99, most = 0;
        for (std::size_t i = 0; i < size_; ++i)
            if (const auto& t = w.tiles[i]; t.size) {
                number(t.id - last);
                last = t.id;
                least = std::min<std::uint32_t>(least, t.z);
                most = std::max<std::uint32_t>(most, t.z);
            }
        for (std::size_t i = 0; i < tiles; ++i)
            number(1);
        for (std::size_t i = 0; i < size_; ++i)
            if (w.tiles[i].size) number(w.tiles[i].size);
        for (std::size_t i = 0; i < tiles; ++i)
            number(i ? 0 : 1);  // each right behind the one before
        constexpr auto head = static_cast<std::uint32_t>(Archive::head_size);
        const auto root = static_cast<std::uint32_t>(n) - head;
        const auto name = title();
        n += static_cast<std::size_t>(std::snprintf(
            reinterpret_cast<char*>(out) + n, piece - n,
            "{\"name\":\"%s\",\"type\":\"baselayer\",\"format\":\"pbf\",\"attribution\":"
            "\"OpenFreeMap "
            "(c) OpenMapTiles Data from OpenStreetMap\",\"source\":\"%s\",\"vector_layers\":["
            "{\"id\":\"landcover\",\"fields\":{}},{\"id\":\"landuse\",\"fields\":{}},"
            "{\"id\":\"park\",\"fields\":{}},{\"id\":\"water\",\"fields\":{}},"
            "{\"id\":\"waterway\",\"fields\":{}},{\"id\":\"building\",\"fields\":{}},"
            "{\"id\":\"transportation\",\"fields\":{}},{\"id\":\"boundary\",\"fields\":{}},"
            "{\"id\":\"place\",\"fields\":{}},{\"id\":\"transportation_name\",\"fields\":{}},"
            "{\"id\":\"poi\",\"fields\":{}}]}",
            name.data(), way_));
        const auto about = static_cast<std::uint32_t>(n) - head - root;
        std::memcpy(out, "PMTiles\3", 8);
        const std::uint32_t numbers[] = {head,
                                         root,
                                         head + root,
                                         about,
                                         front_size,  // more lists: none
                                         0,
                                         front_size,
                                         written_,
                                         static_cast<std::uint32_t>(tiles),
                                         static_cast<std::uint32_t>(tiles),
                                         static_cast<std::uint32_t>(tiles)};
        for (std::size_t i = 0; i < 11; ++i)
            le32(out + 8 + 8 * i, numbers[i]);
        // In the order of the curve; the lists as they are, tiles with gzip.
        const std::uint8_t kinds[] = {
            1, 1, 2, 1, static_cast<std::uint8_t>(least), static_cast<std::uint8_t>(most)};
        std::memcpy(out + 96, kinds, sizeof kinds);
        places::Point low{}, high{};
        StreetArea{places_[area_]}.corners(low, high);
        std::size_t at = 102;
        for (const auto v : {low.lon, low.lat, high.lon, high.lat}) {
            le32(out + at, static_cast<std::uint32_t>(v));
            at += 4;
        }
        out[118] = StreetArea::step;
        le32(out + 119, static_cast<std::uint32_t>(low.lon / 2 + high.lon / 2));
        le32(out + 123, static_cast<std::uint32_t>(low.lat / 2 + high.lat / 2));
        if (n > front_size || !files.patch(0, out, n)) return no_card(files);
        part_ = false;
        if (const auto why = settle(files, name, front_size + written_); why != Trouble::none) {
            fail(files, why);
            return false;
        }
        state_.name = name;
        ++state_.maps;
        change_ = true;
        return next_area(files);
    }
    bool next_area(Files& files) noexcept {
        state_.at += static_cast<unsigned>(size_ - at_);  // what the terms left out
        ++area_;
        return begin_area(files);
    }

    static constexpr std::size_t path_room = 120;

    // The main loop's.
    Report shown_{};
    Wish wish_{};
    const char* agent_ = "Meshable";
    bool wished_{}, busy_{}, card_{}, changed_{};
    // The task's while busy_.
    Lanes* lanes_{};
    std::array<places::Point, places_max> places_{};
    std::size_t places_size_{};
    bool part_{}, drop_{}, change_{}, too_much_{};
    std::uint64_t now_{}, pause_{};
    Report state_{};
    Step step_{};
    unsigned tries_{};
    char way_[path_room]{};
    std::size_t area_{}, size_{}, at_{};
    std::uint32_t written_{};
    std::size_t request_size_{}, request_at_{}, in_at_{}, in_size_{}, write_size_{};
    Answer answer_{};
    Layer layer_{};
    std::unique_ptr<Work> work_{};
    std::unique_ptr<std::uint8_t[]> write_{}, body_{};
    std::size_t body_size_{}, body_room_{};
};

}  // namespace meshable::map
