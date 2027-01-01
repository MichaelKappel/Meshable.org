#pragma once
// Keeps the way somebody walks on the memory card while they walk it (v0.1.260),
// so that a restart or an empty battery does not lose it.
//
// The file is GPX, which every map program reads: MESHABLE/ROUTES/NOW.gpx for the
// one being walked, and a file named after its day for each older one. It is
// whole after every write: the new places go over its last line, which follows
// them. One word in its head says what its owner was doing, so that the device
// goes on with that after a restart.
//
// Like the maps it has two sides. The main loop owns the way and says what to do
// next (take, done); the card's own task only moves bytes (work).
#include "meshable/base/text.hpp"
#include "../clock/calendar.hpp"
#include "../map/shelf.hpp"
#include "way.hpp"

namespace meshable::places {

using map::ways_folder, map::ways_end;
inline constexpr const char *way_now = "MESHABLE/ROUTES/NOW.gpx",
                            *way_next = "MESHABLE/ROUTES/NEXT.gpx";

using base::copy_text;

// ---- the text ------------------------------------------------------------------------
namespace gpx {
inline constexpr const char* tail = "</trkseg></trk></gpx>\n";
inline constexpr std::size_t word_size = 9;  // each as long as the others
inline const char* word(const Way& w) noexcept {
    switch (w.state()) {
        case Way::State::recording:
            return "recording";
        case Way::State::following:
            return w.guide().arrived ? "stopped  " : w.forth() ? "following" : "back home";
        case Way::State::none:
        case Way::State::stopped:
            break;
    }
    return "stopped  ";
}
// The head, and where the word is in it.
inline std::size_t head(const char* name, const char* doing, bool copy, std::uint32_t id, char* out,
                        std::size_t size, std::uint32_t& word_at) noexcept {
    int n = std::snprintf(out, size,
                          "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          "<gpx version=\"1.1\" creator=\"Meshable\" "
                          "xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><name>%s</name><cmt>",
                          name);
    word_at = static_cast<std::uint32_t>(n);
    n += std::snprintf(out + n, size - static_cast<std::size_t>(n),
                       "%s</cmt>%s<number>%lu</number><trkseg>\n", doing,
                       copy ? "<src>copy</src>" : "", static_cast<unsigned long>(id));
    return static_cast<std::size_t>(n);
}
inline std::size_t head(const Way& w, char* out, std::size_t size,
                        std::uint32_t& word_at) noexcept {
    return head(w.name(), word(w), w.copy(), w.id(), out, size, word_at);
}
inline constexpr std::size_t step_max = 128;
inline std::size_t step(Point at, std::uint32_t when, bool gap, char* out) noexcept {
    const auto part = [](std::int32_t v, char(&to)[16]) noexcept {
        const auto a = static_cast<std::uint32_t>(v < 0 ? -static_cast<std::int64_t>(v) : v);
        (void)std::snprintf(to, sizeof to, "%s%lu.%07lu", v < 0 ? "-" : "",
                            static_cast<unsigned long>(a / 10000000),
                            static_cast<unsigned long>(a % 10000000));
    };
    char lat[16], lon[16], time[48] = "";
    part(at.lat, lat);
    part(at.lon, lon);
    if (when) {
        const auto m = clocks::moment_of(when);
        (void)std::snprintf(time, sizeof time, "<time>%04d-%02u-%02uT%02u:%02u:%02uZ</time>",
                            static_cast<int>(m.date.year % 10000), m.date.month % 100,
                            m.date.day % 100, m.hour % 100, m.minute % 100, m.second % 100);
    }
    return static_cast<std::size_t>(
        std::snprintf(out, step_max, "%s<trkpt lat=\"%s\" lon=\"%s\">%s</trkpt>\n",
                      gap ? "</trkseg><trkseg>\n" : "", lat, lon, time));
}
inline std::size_t step(const Way::Step& s, char* out) noexcept {
    return step(s.at, s.when, s.gap, out);
}

// Reads such a file, and those of others, piece by piece: tracks and routes.
// Everything else in them is passed over.
class Reader {
public:
    // `add(point, when, gap)` for every place in the file.
    template <class Add>
    void feed(const char* data, std::size_t n, Add&& add) noexcept {
        for (std::size_t i = 0; i < n; ++i) {
            const char c = data[i];
            ++read_;
            if (c == '<') {
                in_tag_ = true;
                tag_size_ = 0;
            } else if (c == '>' && in_tag_) {
                in_tag_ = false;
                tag_[tag_size_] = 0;
                tag(add);
                text_size_ = 0;
            } else if (in_tag_) {
                if (tag_size_ + 1 < sizeof tag_) tag_[tag_size_++] = c;
            } else if (text_size_ + 1 < sizeof text_) {
                text_[text_size_++] = c;
            }
        }
    }
    const char* name() const noexcept { return name_; }
    std::uint32_t id() const noexcept { return id_; }
    bool copy() const noexcept { return copy_; }
    char word() const noexcept { return word_; }  // its first letter
    std::uint32_t word_at() const noexcept { return word_at_; }
    // Where new places belong, if everything after it is only the last line.
    std::uint32_t end() const noexcept { return end_; }
    bool whole() const noexcept {
        return whole_ == end_ && end_ && read_ == end_ + std::strlen(tail) && word_at_ && !depth_;
    }

private:
    bool is(const char* what) const noexcept {
        const auto n = std::strlen(what);
        return std::strncmp(tag_, what, n) == 0 &&
               (tag_[n] == 0 || tag_[n] == ' ' || tag_[n] == '/' || tag_[n] == '\n' ||
                tag_[n] == '\t' || tag_[n] == '\r');
    }
    template <class Add>
    void tag(Add&& add) noexcept {
        text_[text_size_] = 0;
        const bool closed = tag_size_ && tag_[tag_size_ - 1] == '/';
        if (tag_[0] == '/')
            --depth_;
        else if (!closed && tag_[0] != '?' && tag_[0] != '!')
            ++depth_;  // each is closed in the end, unless something is damaged
        if (is("trkpt") || is("rtept")) {
            at_ = {};
            when_ = 0;
            Point p{};
            if (degrees("lat", 900000000, p.lat) && degrees("lon", 1800000000, p.lon)) at_ = p;
            if (closed) place(add);
        } else if (is("/trkpt") || is("/rtept")) {
            place(add);
        } else if (is("/time")) {
            when_ = time(text_);
        } else if (is("trkseg") || is("rte")) {
            gap_ = any_;
            end_ = read_ + 1;
        } else if (is("/trkseg")) {
            whole_ = read_ - static_cast<std::uint32_t>(std::strlen("</trkseg>"));
        } else if (is("/name") && !any_ && !*name_) {
            copy_text(name_, text_);
        } else if (is("/cmt") && !any_ && !word_) {
            word_ = text_[0];
            if (text_size_ == word_size)
                word_at_ = read_ - static_cast<std::uint32_t>(std::strlen("</cmt>") + text_size_);
        } else if (is("/src")) {
            copy_ = copy_ || std::strcmp(text_, "copy") == 0;
        } else if (is("/number") && !any_) {
            const char* t = text_;
            id_ = static_cast<std::uint32_t>(base::read_number(t));
        }
    }
    template <class Add>
    void place(Add&& add) noexcept {
        end_ = read_ + 1;
        if (!at_.valid()) return;
        add(at_, when_, gap_);
        any_ = true;
        gap_ = false;
        at_ = {};
    }
    // The value of an attribute, in ten-millionths.
    bool degrees(const char* what, std::int32_t limit, std::int32_t& out) const noexcept {
        const auto n = std::strlen(what);
        for (const char* t = std::strchr(tag_, ' '); t && *t; ++t) {
            if (std::strncmp(t, what, n) != 0 || (t[-1] != ' ' && t[-1] != '\n' && t[-1] != '\t'))
                continue;
            t += n;
            while (*t == ' ')
                ++t;
            if (*t++ != '=') return false;
            while (*t == ' ')
                ++t;
            if (*t != '"' && *t != '\'') return false;
            ++t;
            if (*t == '+' && base::is_digit(t[1])) ++t;
            return read_degrees(t, limit, out) >= 0;
        }
        return false;
    }
    // "2026-12-28T20:05:11Z"; 0: no such time.
    static std::uint32_t time(const char* t) noexcept {
        unsigned v[6]{};
        constexpr unsigned digits[] = {4, 2, 2, 2, 2, 2};
        for (unsigned i = 0; i < 6; ++i) {
            for (unsigned k = 0; k < digits[i]; ++k, ++t) {
                if (*t < '0' || *t > '9') return 0;
                v[i] = v[i] * 10 + static_cast<unsigned>(*t - '0');
            }
            if (i < 5 && !*t++) return 0;
        }
        const auto year = static_cast<std::int32_t>(v[0]);
        if (year < 1980 || year > 2100 || !clocks::real_date(year, v[1], v[2]) || v[3] > 23 ||
            v[4] > 59 || v[5] > 60)
            return 0;
        return static_cast<std::uint32_t>(clocks::seconds_of(year, v[1], v[2], v[3], v[4], v[5]));
    }

    char tag_[192]{}, text_[48]{}, name_[Way::name_max + 1]{};
    std::size_t tag_size_{}, text_size_{};
    bool in_tag_{}, any_{}, gap_{}, copy_{};
    char word_{};
    int depth_{};
    Point at_{};
    std::uint32_t when_{}, id_{}, read_{}, end_{}, whole_{}, word_at_{};
};
}  // namespace gpx

class WayKeeper {
public:
    static constexpr std::size_t kept_max = 32;
    using Name = std::array<char, Way::name_max + 1>;
    enum class Card : std::uint8_t {
        none,     // no card: the way is known until the device is switched off
        reading,  // what an older way was
        behind,   // there is something to write
        kept,
        failed,  // it cannot be written
        other    // somebody else's card is in: nothing of this way goes onto it
    };

    // ---- the main loop --------------------------------------------------------------
    // `way` lives as long as this.
    void attach(Way* way) noexcept { way_ = way; }
    Way* way() const noexcept { return way_; }
    void card_in() noexcept {
        in_ = true;
        looked_ = false;
        fails_ = 0;
        retry_ = 0;
        reading_ = Reading::no;
        next_ = false;
        listed_ = false;
    }
    void card_out() noexcept {
        in_ = false;
        if (reading_ != Reading::no && way_) way_->forget();  // half of it is none
        reading_ = Reading::no;
        open_[0] = 0;
        kept_size_ = 0;
        listed_ = false;
        if (foreign_size_) saved_ = Kept::no;
        foreign_size_ = 0;
    }
    Card card() const noexcept {
        if (!in_) return Card::none;
        if (fails_ >= fails_max) return Card::failed;
        if (!looked_ || reading_ != Reading::no) return Card::reading;
        if (elsewhere()) return Card::other;
        return whole() ? Card::kept : Card::behind;
    }
    // The device is about to be switched off (v0.1.267): everything at once.
    void hurry() noexcept { hurry_ = true; }
    // The way is forgotten here and on the card.
    void forget() noexcept {
        if (!way_) return;
        gone_ = true;  // also when its card is out just now
        gone_id_ = way_->id();
        gone_home_ = home_id_ == way_->id() ? home_ : 0;
        gone_name_[0] = 0;
        if (way_->copy()) copy_text(gone_name_, way_->name());
        way_->forget();
    }
    // The ways kept on the card, by name; the newest first.
    void look() noexcept {
        listed_ = false;
        want_list_ = true;
    }
    bool listed() const noexcept { return listed_; }
    std::size_t kept() const noexcept { return kept_size_; }
    const char* kept(std::size_t i) const noexcept { return kept_[i].data(); }
    // Takes one of them for the way that is followed. The one before stays on the card.
    void open(const char* name) noexcept { copy_text(open_, name); }
    bool opening() const noexcept { return open_[0] != 0; }

    // Somebody else's path (v0.1.263), beside the own way: a file of its own among
    // the older ones. `each(i)` gives its places. False: one is being written, or
    // there is no card.
    static constexpr std::size_t foreign_max = 512;
    struct Foreign {
        Point at{};
        std::uint32_t when{};
        bool gap{};
    };
    template <class Each>
    bool save(const char* name, std::uint32_t id, std::size_t n, Each&& each) noexcept {
        if (!in_ || foreign_size_ || !n || n > foreign_max) return false;
        for (std::size_t i = 0; i < n; ++i)
            foreign_[i] = each(i);
        copy_text(foreign_name_, name);
        foreign_id_ = id;
        foreign_size_ = n;
        foreign_at_ = 0;
        foreign_end_ = 0;
        return true;
    }
    // Once after it: whether it is on the card.
    enum class Kept : std::uint8_t { nothing, yes, no };
    Kept take_saved() noexcept {
        const auto was = saved_;
        saved_ = Kept::nothing;
        return was;
    }
    // The way on the card as a file to give away; empty while it still changes.
    map::Item file() const noexcept {
        map::Item out{};
        if (card() != Card::kept || !way_->size() || way_->running()) return out;
        copy_text(out.path, way_now);
        copy_text(out.as, *way_->name() ? way_->name() : "Route");
        out.bytes = end_ + static_cast<std::uint32_t>(std::strlen(gpx::tail));
        return out;
    }
    // It was no way: broken, or of another kind.
    bool take_unread() noexcept {
        const bool was = unread_;
        unread_ = false;
        return was;
    }

    // Whether there is work for the card's task. Then it is called, and done() after.
    bool take(std::uint64_t now) noexcept {
        now_ms_ = now;
        if (!in_ || !way_ || job_.what != Job::none || now < retry_) return false;
        plan();
        return job_.what != Job::none;
    }
    void done() noexcept {
        const auto what = job_.what;
        const bool ok = job_.ok;
        job_.what = Job::none;
        if (!in_) return;
        switch (what) {
            case Job::none:
                return;
            case Job::first:
                return looked(ok);
            case Job::read:
                return read(ok);
            case Job::list:
                want_list_ = false;
                listed_ = true;
                return;
            case Job::gone:
                gone_ = false;
                now_there_ = false;
                listed_ = false;
                return;
            case Job::make:
            case Job::add:
                if (!ok) return failed();
                fails_ = 0;
                end_ += static_cast<std::uint32_t>(job_.size - std::strlen(gpx::tail));
                return;
            case Job::foreign:
                foreign_end_ += static_cast<std::uint32_t>(job_.size - std::strlen(gpx::tail));
                if (ok && foreign_at_ < foreign_size_) return;
                saved_ = ok ? Kept::yes : Kept::no;
                foreign_size_ = 0;
                listed_ = false;
                return;
            case Job::word:
                if (!ok) return failed();
                word_ = job_.bytes[0];
                return;
            case Job::swap:
                if (!ok) return failed();
                next_ = false;
                now_there_ = true;
                now_id_ = way_id_;
                at_home();
                listed_ = false;
                return;
        }
    }

    // ---- the card's task ------------------------------------------------------------
    void work(map::Files& files) noexcept {
        auto& j = job_;
        switch (j.what) {
            case Job::none:
                return;
            case Job::first:
                j.card = files.card();
                // Broken off while one took the other's place.
                if (files.open(way_now)) {
                    files.close();
                    (void)files.remove(way_next);
                } else {
                    files.close();
                    (void)files.rename(way_next, way_now);
                }
                [[fallthrough]];
            case Job::read:
                // One bad read is not a way that is gone.
                for (int i = 0; i < 3 && !j.ok; ++i)
                    j.ok = piece(files);
                return;
            case Job::list:
                list(files);
                return;
            case Job::gone:
                (void)files.remove(way_now);
                if (*j.path) (void)files.remove(j.path);
                return;
            case Job::make:
                j.ok = files.make(way_next, j.bytes, j.size);
                return;
            case Job::foreign:
                j.ok = j.at ? files.put(j.path, j.at, j.bytes, j.size)
                            : files.make(j.path, j.bytes, j.size);
                return;
            case Job::add:
            case Job::word:
                j.ok = files.put(j.path, j.at, j.bytes, j.size);
                return;
            case Job::swap:
                j.ok = swap(files);
                return;
        }
    }

private:
    enum class Reading : std::uint8_t { no, now, other };
    static constexpr unsigned fails_max = 5;
    struct Job {
        enum What : std::uint8_t { none, first, read, list, gone, make, add, word, swap, foreign };
        What what{none};
        bool ok{};
        char path[map::path_max]{};
        std::uint32_t at{};
        std::uint64_t card{};
        std::size_t size{};
        char bytes[4096]{};
    };

    // The way is kept on another card than the one that is in. An SD card is
    // somebody's identity: where its owner's friend walks is none of its business.
    bool elsewhere() const noexcept {
        return way_ && home_ && home_id_ == way_->id() && card_ && card_ != home_;
    }
    void at_home() noexcept {
        home_ = card_;
        home_id_ = way_->id();
    }

    bool same() const noexcept { return way_id_ == way_->id() && shape_ == way_->shape(); }
    // What the card has is what there is.
    bool whole() const noexcept {
        if (gone_) return false;
        if (!way_ || !way_->size()) return true;
        return now_there_ && now_id_ == way_->id() && !next_ && same() &&
               way_->unkept() == way_->size() && word_ == gpx::word(*way_)[0];
    }
    void begin(typename Job::What what, const char* path = "", std::uint32_t at = 0) noexcept {
        job_.ok = false;
        job_.at = at;
        job_.size = 0;
        copy_text(job_.path, path);
        job_.what = what;
    }
    static void path_of(const char* name, char (&out)[map::path_max]) noexcept {
        (void)std::snprintf(out, sizeof out, "%s/%s%s", ways_folder, name, ways_end);
    }
    // One thing at a time, the most important first.
    void plan() noexcept {
        if (!looked_) return begin(Job::first, way_now);
        if (reading_ != Reading::no) {
            // Its owner has begun another one meanwhile.
            if (way_->state() != Way::State::none || way_->id() != way_id_) {
                reading_ = Reading::no;
                open_[0] = 0;
            } else {
                return begin(Job::read, reading_path_, at_);
            }
        }
        // What the file is called when another one takes its place.
        if (now_there_ && now_id_ == way_->id()) {
            copy_text(now_name_, way_->name());
            now_copy_ = way_->copy();
        }
        const bool there = !gone_home_ || !card_ || card_ == gone_home_;
        if (gone_ && there && now_there_ && now_id_ != gone_id_) gone_ = false;
        if (gone_ && there) {
            begin(Job::gone);
            if (*gone_name_) path_of(gone_name_, job_.path);
            return;
        }
        if (way_->size() && !elsewhere()) {
            const bool now_is_it = now_there_ && now_id_ == way_->id();
            if (!same() || (!now_is_it && !next_)) {
                // From the beginning, beside what is there.
                way_id_ = way_->id();
                shape_ = way_->shape();
                way_->keep_nothing();
                next_ = true;
                end_ = 0;
                begin(Job::make);
                word_ = gpx::word(*way_)[0];
                job_.size = gpx::head(*way_, job_.bytes, sizeof job_.bytes, word_at_);
                return finish_with_tail();
            }
            const auto from = way_->unkept(), all = way_->size();
            // Some at a time, or after a while: a card is written in whole blocks.
            if (from == all) since_ = now_ms_;
            if (from < all && (next_ || hurry_ || all - from >= 8 || now_ms_ - since_ >= 20000 ||
                               way_->state() != Way::State::recording)) {
                begin(Job::add, next_ ? way_next : way_now, end_);
                auto i = from;
                for (; i < all && job_.size + gpx::step_max + 32 < sizeof job_.bytes; ++i)
                    job_.size += gpx::step((*way_)[i], job_.bytes + job_.size);
                way_->keep(from, i);  // if it fails, everything is written anew
                since_ = now_ms_;
                return finish_with_tail();
            }
            if (next_ && from == all) {
                begin(Job::swap);
                // The older way keeps its name, also one that could not be read; the
                // same one written anew does not.
                if (!now_there_ || (now_id_ != way_id_ && !now_copy_))
                    path_of(*now_name_ ? now_name_ : "Route", job_.path);
                return;
            }
            if (word_ != gpx::word(*way_)[0]) {
                begin(Job::word, way_now, word_at_);
                job_.size = gpx::word_size;
                std::memcpy(job_.bytes, gpx::word(*way_), gpx::word_size);
                return;
            }
        }
        if (foreign_size_) return plan_foreign();
        if (open_[0]) {
            path_of(open_, reading_path_);
            return begin_reading(Reading::other, now_ms_ ? static_cast<std::uint32_t>(now_ms_) : 1);
        }
        if (want_list_) begin(Job::list);
    }
    void plan_foreign() noexcept {
        begin(Job::foreign, "", foreign_end_);
        path_of(foreign_name_, job_.path);
        std::uint32_t unused = 0;
        if (!foreign_end_)
            job_.size = gpx::head(foreign_name_, "stopped  ", true, foreign_id_, job_.bytes,
                                  sizeof job_.bytes, unused);
        for (; foreign_at_ < foreign_size_ && job_.size + gpx::step_max + 32 < sizeof job_.bytes;
             ++foreign_at_) {
            const auto& f = foreign_[foreign_at_];
            job_.size += gpx::step(f.at, f.when, f.gap && foreign_at_, job_.bytes + job_.size);
        }
        finish_with_tail();
    }
    void finish_with_tail() noexcept {
        const auto n = std::strlen(gpx::tail);
        std::memcpy(job_.bytes + job_.size, gpx::tail, n);
        job_.size += n;
    }
    void failed() noexcept {
        ++fails_;
        retry_ = now_ms_ + (fails_ < fails_max ? 3000 : 60000);
        // Nobody knows what is on the card now.
        shape_ = way_->shape() - 1;
        next_ = false;
    }

    // ---- reading ----------------------------------------------------------------------
    void looked(bool ok) noexcept {
        looked_ = true;
        card_ = job_.card;
        now_there_ = ok && job_.size;
        // An old way goes with its card. One that is walked now stays, in memory.
        if (elsewhere() && !way_->running()) way_->forget();
        now_name_[0] = 0;
        now_copy_ = false;
        now_id_ = 0;
        if (!now_there_) return;
        gpx::Reader head;
        head.feed(job_.bytes, job_.size, [](Point, std::uint32_t, bool) {});
        now_id_ = head.id();
        now_copy_ = head.copy();
        copy_text(now_name_, head.name());
        if ((gone_ && now_id_ == gone_id_) || elsewhere()) return;
        if (way_->state() == Way::State::none && !way_->size()) {
            copy_text(reading_path_, way_now);
            begin_reading(Reading::now, head.id());
            return read(true);  // the first piece is here
        }
        // The card was out for a moment, or it is another one: written anew.
        shape_ = way_->shape() - 1;
    }
    void begin_reading(Reading what, std::uint32_t id) noexcept {
        reading_ = what;
        reader_ = {};
        at_ = 0;
        way_->load_begin(id, what == Reading::other);
        way_id_ = way_->id();
        if (what == Reading::other) begin(Job::read, reading_path_, 0);
    }
    void read(bool ok) noexcept {
        if (reading_ == Reading::no) return;
        if (way_->state() != Way::State::none || way_->id() != way_id_) {
            reading_ = Reading::no;  // another one was begun
            open_[0] = 0;
            return;
        }
        if (!ok) {
            reading_ = Reading::no;
            open_[0] = 0;
            way_->forget();
            unread_ = true;
            return;
        }
        reader_.feed(job_.bytes, job_.size,
                     [this](Point at, std::uint32_t when, bool gap) { way_->load(at, when, gap); });
        at_ += static_cast<std::uint32_t>(job_.size);
        if (job_.size == sizeof job_.bytes) return;  // there is more
        const bool other = reading_ == Reading::other;
        reading_ = Reading::no;
        if (other) {
            // Its file name, by which it is found again.
            way_->call(open_);
            open_[0] = 0;
            unread_ = way_->size() < 2;
            if (unread_) return way_->forget();
            at_home();
            return way_->load_end(Way::State::stopped, false, now_ms_);
        }
        way_->call(reader_.name());
        if (reader_.copy()) way_->mark_copy();
        const char w = reader_.word();
        at_home();
        way_->load_end(w == 'r'               ? Way::State::recording
                       : w == 'b' || w == 'f' ? Way::State::following
                                              : Way::State::stopped,
                       w == 'f', now_ms_);
        shape_ = way_->shape();
        word_ = w;
        word_at_ = reader_.word_at();
        end_ = reader_.end();
        next_ = false;
        // Damaged, as by a battery that ran out in the middle: made anew.
        if (!reader_.whole() && way_->size()) --shape_;
    }
    void list(map::Files& files) noexcept {
        kept_size_ = 0;
        char name[map::file_name_max + 1];
        bool folder = false;
        for (unsigned i = 0; i < 400 && files.entry(ways_folder, i, name, sizeof name, folder);
             ++i) {
            const auto n = std::strlen(name), e = std::strlen(ways_end);
            if (folder || n <= e || n - e > Way::name_max || name[0] == '.') continue;
            bool gpx_file = true;
            for (std::size_t k = 0; k < e; ++k)
                gpx_file = gpx_file && (name[n - e + k] | 0x20) == (ways_end[k] | 0x20);
            name[n - e] = 0;
            if (!gpx_file || std::strcmp(name, "NOW") == 0 || std::strcmp(name, "NEXT") == 0)
                continue;
            // By name, the last first: names begin with the day.
            std::size_t at = kept_size_;
            while (at && std::strcmp(kept_[at - 1].data(), name) < 0)
                --at;
            if (at >= kept_max) continue;
            for (auto k = std::min(kept_size_, kept_max - 1); k > at; --k)
                kept_[k] = kept_[k - 1];
            kept_[at] = {};
            std::memcpy(kept_[at].data(), name, n - e);
            kept_size_ = std::min(kept_size_ + 1, kept_max);
        }
        files.close();
    }
    bool piece(map::Files& files) noexcept {
        auto& j = job_;
        j.size = 0;
        bool ok = files.open(j.path);
        if (ok) {
            const auto all = files.size();
            j.size = std::min<std::size_t>(sizeof j.bytes, all > j.at ? all - j.at : 0);
            ok = !j.size || files.read(j.at, j.bytes, j.size);
        }
        files.close();
        return ok;
    }
    // The new file takes the old one's place, which keeps its own name (`path`).
    bool swap(map::Files& files) noexcept {
        const bool there = files.open(way_now);
        files.close();
        if (there) {
            bool moved = false;
            const auto n = std::strlen(job_.path), e = std::strlen(ways_end);
            if (n > e) {
                moved = files.rename(way_now, job_.path);
                for (unsigned i = 2; i < 100 && !moved; ++i) {
                    char path[map::path_max];
                    (void)std::snprintf(path, sizeof path, "%.*s %u%s", static_cast<int>(n - e),
                                        job_.path, i, ways_end);
                    moved = files.rename(way_now, path);
                }
                if (!moved) return false;
            } else if (!files.remove(way_now)) {
                return false;
            }
        }
        return files.rename(way_next, way_now);
    }

    Way* way_{};
    Job job_{};
    gpx::Reader reader_{};
    std::array<Name, kept_max> kept_{};
    std::size_t kept_size_{};
    char open_[Way::name_max + 1]{}, gone_name_[Way::name_max + 1]{},
        now_name_[Way::name_max + 1]{}, reading_path_[map::path_max]{};
    bool in_{}, looked_{}, listed_{}, want_list_{}, unread_{};
    bool gone_{};       // the way on the card is to be deleted
    bool next_{};       // a new file is being written beside NOW.gpx
    bool hurry_{};      // the device is about to be switched off
    bool now_there_{};  // there is a NOW.gpx
    bool now_copy_{};
    std::uint64_t card_{};  // the one that is in
    std::uint64_t home_{};  // the one the way is on, and which way that was
    std::uint32_t home_id_{};
    std::uint64_t gone_home_{};
    char word_{};
    Reading reading_{Reading::no};
    unsigned fails_{};
    std::uint32_t now_id_{}, gone_id_{}, way_id_{}, shape_{}, end_{}, word_at_{}, at_{};
    std::uint64_t now_ms_{}, retry_{}, since_{};
    std::array<Foreign, foreign_max> foreign_{};
    std::size_t foreign_size_{}, foreign_at_{};
    char foreign_name_[Way::name_max + 1]{};
    std::uint32_t foreign_id_{}, foreign_end_{};
    Kept saved_{Kept::nothing};
};

}  // namespace meshable::places
