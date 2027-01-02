#pragma once
// Passing maps on between devices (v0.1.258), without the internet.
//
// One device serves the maps on its card, another one fetches. They talk the
// simplest part of HTTP, so a phone or a computer can do the same with its
// browser. Whether the bytes go over Wi-Fi or Bluetooth is not known here
// (lanes.hpp).
//
// Two sides use it, as with the Viewer: the main loop says what is wanted and
// reads how far it is; the card's task does the work, a short round for each
// job, so that saving messages is never kept waiting.
//
// What a visitor gets to see: the maps the owner gives, by number. Never a
// path, never another file; the keys of an identity are on the same card.
#include "meshable/base/text.hpp"
#include "lanes.hpp"
#include "share_page.hpp"
#include "shelf.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace meshable::map {

class Share {
public:
    enum class Role : std::uint8_t { none, give, ask, fetch };
    enum class Phase : std::uint8_t {
        idle,
        waiting,  // for a visitor, or for the other device
        going,
        done,
        failed
    };
    struct Report {
        Phase phase{};
        Trouble trouble{};
        Title name{};
        std::uint32_t at{}, of{};  // bytes of the map on its way
        unsigned given{}, came{};  // maps that went out and came in
        std::uint64_t moved{};     // when the last byte went, or it began
        unsigned answer{};         // the number of the last answer: 200 and 206 are good
    };
    // One of the maps the other device gives.
    struct Offer {
        unsigned number{};
        std::uint32_t bytes{};
        Title name{};
    };
    // Whom to talk to: a device nearby, or the website, where the same words
    // are understood below a path of its own.
    struct Source {
        Lanes* lanes{};
        const char* host = "map";
        const char* path = "";
        // Far away and large: a break is waited out, and what is there is kept
        // (v0.1.269; the first real one broke off and began anew each time).
        bool patient{};
    };
    static constexpr std::uint64_t quiet_ms = 15000;
    static constexpr unsigned tries_max = 6;

    // ---- the main loop ----------------------------------------------------------
    // Gives these maps to whoever comes. `uploads`: takes new ones, too.
    void give(Lanes& lanes, const Shelf& maps, bool uploads) noexcept {
        wish_ = {};
        wish_.role = Role::give;
        wish_.from.lanes = &lanes;
        wish_.uploads = uploads;
        maps_next_ = maps;
        wished_ = true;
        shown_ = {};
        shown_.phase = Phase::waiting;
    }
    // What does the other device give? Then offers().
    void ask(const Source& from) noexcept { wish(Role::ask, from, {}); }
    void ask(Lanes& lanes) noexcept { ask(Source{&lanes}); }
    void fetch(Lanes& lanes, const Offer& what) noexcept { fetch(Source{&lanes}, what); }
    void fetch(const Source& from, const Offer& what) noexcept {
        wish(Role::fetch, from, what);
        shown_.name = what.name;
        shown_.of = what.bytes;
    }
    // Another map is on the card, or one is gone, while giving.
    void maps(const Shelf& maps) noexcept {
        maps_next_ = maps;
        maps_new_ = true;
    }
    void stop() noexcept {
        wish_ = {};
        wished_ = true;
        shown_ = {};
        if (!busy_) (void)start_over();
    }
    const Report& report() const noexcept { return shown_; }
    bool active() const noexcept { return role_ != Role::none || (wished_ && wish_.from.lanes); }
    const std::array<Offer, Shelf::capacity>& offers() const noexcept { return offers_shown_; }
    std::size_t offers_size() const noexcept { return offers_shown_size_; }
    // Once after each: the maps on the card have changed.
    bool take_change() noexcept {
        const bool changed = changed_;
        changed_ = false;
        return changed;
    }

    // ---- the card service, in the main loop -------------------------------------
    void card_in() noexcept { card_ = sweep_ = true; }
    void card_out() noexcept {
        card_ = busy_ = false;
        if (role_ == Role::none && !wished_) return;
        role_ = Role::none;
        wished_ = false;
        work_.reset();
        shown_.phase = Phase::failed;
        shown_.trouble = Trouble::no_card;
    }
    bool take(std::uint64_t now) noexcept {
        if (busy_ || !card_) return false;
        if (wished_ && !start_over()) return false;
        if (maps_new_ && role_ == Role::give) maps_ = maps_next_;
        maps_new_ = false;
        now_ = now;
        if (role_ == Role::none || !lanes_) {
            if (!sweep_) return false;
        } else {
            const bool over = shown_.phase == Phase::failed ||
                              (role_ != Role::give && shown_.phase == Phase::done);
            if ((over || now < pause_) && !sweep_) return false;
        }
        busy_ = true;
        return true;
    }
    void done() noexcept {
        busy_ = false;
        if (wished_) return;  // what came of it is not wanted any more
        shown_ = state_;
        changed_ = changed_ || change_;
        change_ = false;
        if (role_ == Role::ask) {
            offers_shown_ = offers_;
            offers_shown_size_ = offers_size_;
        }
    }

    // ---- the card's task ----------------------------------------------------------
    void work(Files& files) noexcept {
        if (sweep_) {  // what a pulled card or an empty battery left
            sweep_ = false;
            put_aside(files);
        }
        if (role_ == Role::none || !lanes_ || over() || now_ < pause_) return;
        if (!work_) return fail(Trouble::no_memory);
        if (!state_.moved) state_.moved = now_;
        open_lane_ = none;  // the map on the screen may have had the file since
        // A map that comes from far away comes in small parts with pauses between.
        const unsigned most = from_.patient ? 2 * rounds : rounds, waits = from_.patient ? 3 : 1;
        unsigned waited = 0;
        for (unsigned round = 0; round < most; ++round) {
            lanes_->attend();
            bool went = false;
            if (role_ == Role::give)
                for (unsigned i = 0; i < Lanes::most; ++i)
                    went = talk(files, i) || went;
            else
                went = get(files);
            if (went) {
                state_.moved = now_;
                continue;
            }
            if (waited == waits || over() || now_ < pause_) break;
            ++waited;
            lanes_->wait(wait_ms);
        }
        // The other side is quiet for too long: try anew, then give up.
        if (role_ != Role::give && !over() && now_ - state_.moved > quiet_ms) again();
        files.close();
        if (state_.phase != Phase::failed) return;
        if (state_.trouble == Trouble::lost)
            put_aside(files);
        else
            drop(files);
    }

private:
    static constexpr unsigned rounds = 8, wait_ms = 20;
    // Small enough to come from the memory that a card can be read into directly.
    // A tracker gives one route at a time and has no outer memory (v0.1.264).
    static constexpr bool small = Lanes::most == 1;
    static constexpr std::size_t piece = (small ? 2 : 12) * 1024, out_room = small ? 1024 : 3584,
                                 answer_room = small ? 512 : 8 * 1024,
                                 text_room = small ? 512 : 3200;
    static constexpr std::uint64_t head_ms = 8000;  // a visitor who says nothing

    struct Wish {
        Role role{};
        Source from{};
        bool uploads{};
        Offer what{};
    };
    // One visitor.
    struct Talk {
        enum class At : std::uint8_t { nobody, head, text, file, coming };
        At at{};
        bool only_head{};
        std::uint64_t since{};
        std::size_t in_size{}, out_size{}, out_at{}, tail_size{}, tail_at{};
        const char* tail{};
        Item what{};  // as it was when it was asked for
        std::uint32_t pos{}, end{};
        char in[1024];
        char out[out_room];
    };
    // From the outer memory of a device: it is large, and few bytes of it are
    // touched often.
    struct Work {
        std::array<Talk, Lanes::most> talks{};
        char answer[answer_room]{};  // what the other device says before a map
        char text[text_room]{};      // the list of maps, being written
        std::size_t answer_size{};
    };
    static_assert(!small || sizeof(Work) + 2 * piece <= 8 * 1024);

    void wish(Role role, const Source& from, const Offer& what) noexcept {
        wish_ = {role, from, false, what};
        wished_ = true;
        offers_shown_size_ = 0;
        shown_ = {};
        shown_.phase = Phase::waiting;
    }
    // In the main loop, while the task has nothing.
    bool start_over() noexcept {
        wished_ = false;
        role_ = wish_.role;
        from_ = wish_.from;
        lanes_ = from_.lanes;
        uploads_ = wish_.uploads;
        what_ = wish_.what;
        maps_ = maps_next_;
        state_ = {};
        state_.phase = role_ == Role::none ? Phase::idle : Phase::waiting;
        state_.name = what_.name;
        state_.of = what_.bytes;
        offers_size_ = 0;
        step_ = Step::dial;
        tries_ = 0;
        pause_ = went_ = 0;
        heard_ = false;
        taker_ = cached_lane_ = none;
        part_ = false;
        sweep_ = true;  // a map that was coming is not wanted any more
        if (role_ == Role::none) {
            work_.reset();
            read_.reset();
            write_.reset();
            return card_;
        }
        work_.reset(new (std::nothrow) Work);
        read_.reset(new (std::nothrow) std::uint8_t[piece]);
        write_.reset(new (std::nothrow) std::uint8_t[piece]);
        write_size_ = 0;
        if (!read_ || !write_) work_.reset();
        return true;
    }
    bool over() const noexcept {
        return state_.phase == Phase::failed ||
               (role_ != Role::give && state_.phase == Phase::done);
    }
    void fail(Trouble why) noexcept {
        state_.phase = Phase::failed;
        state_.trouble = why;
        if (lanes_ && role_ != Role::give) lanes_->close(0);
        part_ = false;
    }

    // ---- words of HTTP -----------------------------------------------------------
    // The value of a line of the head, or null.
    static const char* field(const char* head, const char* name) noexcept {
        for (const char* line = std::strstr(head, "\r\n"); line; line = std::strstr(line, "\r\n")) {
            line += 2;
            const char *a = line, *b = name;
            while (*b && lower(*a) == *b)
                ++a, ++b;
            if (*b || *a != ':') continue;
            for (++a; *a == ' ';)
                ++a;
            return a;
        }
        return nullptr;
    }
    template <class Text>
    static bool number(Text*& t, std::uint32_t& out) noexcept {
        const Text* from = t;
        const auto v = base::read_number(t);
        if (v < base::too_large) out = static_cast<std::uint32_t>(v);
        return t != from && v < base::too_large;
    }
    static bool starts(const char* text, const char* with) noexcept {
        return std::strncmp(text, with, std::strlen(with)) == 0;
    }

    // ---- giving --------------------------------------------------------------------
    // One step with one visitor. True: something went on.
    bool talk(Files& files, unsigned lane) noexcept {
        auto& t = work_->talks[lane];
        using At = typename Talk::At;
        if (!lanes_->open(lane)) {
            if (t.at == At::nobody) return false;
            gone(files, lane);
            return true;
        }
        if (t.at == At::nobody) {
            t.at = At::head;
            t.in_size = 0;
            t.since = now_;
        }
        switch (t.at) {
            case At::head:
                return listen(files, lane, t);
            case At::text:
                return speak(files, lane, t);
            case At::file:
                return send(files, lane, t);
            case At::coming:
                return receive(files, lane, t);
            case At::nobody:
                break;
        }
        return false;
    }
    void gone(Files& files, unsigned lane) noexcept {
        auto& t = work_->talks[lane];
        if (cached_lane_ == lane) cached_lane_ = none;
        if (open_lane_ == lane) open_lane_ = none;
        if (taker_ == lane) {
            taker_ = none;
            files.drop_part();
            state_.phase = Phase::waiting;
        } else if (t.at == Talk::At::file && taker_ == none) {
            state_.phase = Phase::waiting;
        }
        t.at = Talk::At::nobody;
    }
    void leave(Files& files, unsigned lane) noexcept {
        lanes_->close(lane);
        gone(files, lane);
    }
    bool listen(Files& files, unsigned lane, Talk& t) noexcept {
        const int n = lanes_->read(lane, t.in + t.in_size, sizeof t.in - 1 - t.in_size);
        if (n < 0) {
            leave(files, lane);
            return true;
        }
        if (n == 0) {
            if (now_ - t.since <= head_ms) return false;
            leave(files, lane);
            return true;
        }
        t.in_size += static_cast<std::size_t>(n);
        t.in[t.in_size] = 0;
        char* end = std::strstr(t.in, "\r\n\r\n");
        if (!end) {
            if (t.in_size + 1 == sizeof t.in || std::strlen(t.in) != t.in_size)
                say(t, "400 Bad Request", "Not understood.");
            return true;
        }
        const auto body = static_cast<std::size_t>(end + 4 - t.in);
        end[2] = 0;
        answer(files, lane, t, body);
        return true;
    }
    // Head and a short body in one go.
    void say(Talk& t, const char* status, const char* words, const char* type = "text/plain",
             const char* tail = nullptr, std::size_t tail_size = 0) noexcept {
        const int n = std::snprintf(
            t.out, sizeof t.out,
            "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %lu\r\n"
            "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
            "Connection: close\r\n\r\n%s",
            status, type, static_cast<unsigned long>(tail ? tail_size : std::strlen(words)),
            tail || t.only_head ? "" : words);
        t.out_size =
            std::min<std::size_t>(n > 0 ? static_cast<std::size_t>(n) : 0, sizeof t.out - 1);
        t.tail = t.only_head ? nullptr : tail;
        t.tail_size = t.tail ? tail_size : 0;
        t.out_at = t.tail_at = 0;
        t.pos = t.end = 0;
        t.at = Talk::At::text;
    }
    void answer(Files& files, unsigned lane, Talk& t, std::size_t body) noexcept {
        t.only_head = starts(t.in, "HEAD ");
        if (starts(t.in, "PUT /new/")) return take_in(files, lane, t, body);
        if (!t.only_head && !starts(t.in, "GET "))
            return say(t, "405 Method Not Allowed", "Not here.");
        char* what = t.in + (t.only_head ? 5 : 4);
        if (starts(what, "/map/")) {
            what += 5;
            std::uint32_t i = 0;
            if (number(what, i) && i < maps_.size && is_name(what, maps_.at[i]))
                return begin_file(t, maps_.at[i]);
        } else if (starts(what, "/list ")) {
            return list(t);
        } else if (starts(what, "/maps.json ")) {
            return json(t);
        } else if (starts(what, "/ ")) {
            return say(t, "200 OK", "", "text/html", share_page, sizeof share_page - 1);
        }
        say(t, "404 Not Found", "There is nothing here. Open http://192.168.4.1");
    }
    // " " or "/Name.pmtiles ": a number alone may mean another map by now.
    static bool is_name(char* rest, const Item& m) noexcept {
        if (*rest == ' ') return true;
        if (*rest++ != '/') return false;
        if (char* blank = std::strchr(rest, ' ')) *blank = 0;
        const bool same = same_words(name_for(rest, true).data(), title_of(m).data());
        rest[std::strlen(rest)] = ' ';  // the lines after it are read next
        return same;
    }
    // For another device: number, bytes, name.
    void list(Talk& t) noexcept {
        auto& text = work_->text;
        std::size_t n = put(text, sizeof text, 0, "MESHABLE-MAPS 1\n");
        for (std::size_t i = 0; i < maps_.size; ++i) {
            char line[80];
            (void)std::snprintf(line, sizeof line, "%u %lu %s\n", static_cast<unsigned>(i),
                                static_cast<unsigned long>(maps_.at[i].bytes),
                                title_of(maps_.at[i]).data());
            n = put(text, sizeof text, n, line);
        }
        say(t, "200 OK", text);
    }
    void json(Talk& t) noexcept {
        auto& text = work_->text;
        std::size_t n = put(text, sizeof text, 0, uploads_ ? "{\"add\":true" : "{\"add\":false");
        n = put(text, sizeof text, n, ",\"maps\":[");
        for (std::size_t i = 0; i < maps_.size; ++i) {
            const auto& m = maps_.at[i];
            char line[120];
            // The name holds no sign that means something here (harmless).
            (void)std::snprintf(
                line, sizeof line, "%s{\"name\":\"%s\",\"bytes\":%lu,\"zoom\":[%u,%u]}",
                i ? "," : "", title_of(m).data(), static_cast<unsigned long>(m.bytes),
                static_cast<unsigned>(m.about.least), static_cast<unsigned>(m.about.most));
            n = put(text, sizeof text, n, line);
        }
        (void)put(text, sizeof text, n, "]}");
        say(t, "200 OK", text, "application/json");
    }
    static std::size_t put(char* out, std::size_t size, std::size_t at, const char* text) noexcept {
        const int n = std::snprintf(out + at, size - at, "%s", text);
        return std::min(size - 1, at + (n > 0 ? static_cast<std::size_t>(n) : 0));
    }
    void begin_file(Talk& t, const Item& m) noexcept {
        std::uint32_t from = 0, to = m.bytes;  // one after the last
        bool part = false;
        if (const char* r = field(t.in, "range"); r && starts(r, "bytes=")) {
            r += 6;
            std::uint32_t a = 0, b = 0;
            part = number(r, a) && *r == '-';
            if (part) {
                ++r;
                from = a;
                if (base::is_digit(*r) && number(r, b) && b >= a && b < to) to = b + 1;
            }
        }
        if (from >= m.bytes) return say(t, "416 Range Not Satisfiable", "Not that much there.");
        char range[64]{};
        if (part)
            (void)std::snprintf(range, sizeof range, "Content-Range: bytes %lu-%lu/%lu\r\n",
                                static_cast<unsigned long>(from),
                                static_cast<unsigned long>(to - 1),
                                static_cast<unsigned long>(m.bytes));
        const int n = std::snprintf(
            t.out, sizeof t.out,
            "HTTP/1.1 %s\r\nContent-Type: application/octet-stream\r\nContent-Length: %lu\r\n%s"
            "Content-Disposition: attachment; filename=\"%s%s\"\r\nAccept-Ranges: bytes\r\n"
            "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
            part ? "206 Partial Content" : "200 OK", static_cast<unsigned long>(to - from), range,
            title_of(m).data(), is_route(m.path) ? "" : maps_end);
        t.out_size = n > 0 ? static_cast<std::size_t>(n) : 0;
        t.out_at = t.tail_at = t.tail_size = 0;
        t.tail = nullptr;
        t.what = m;
        t.pos = from;
        t.end = t.only_head ? from : to;
        t.at = Talk::At::text;
    }
    // What is ready to be said, then the file if there is one.
    bool speak(Files& files, unsigned lane, Talk& t) noexcept {
        const bool head = t.out_at < t.out_size;
        const char* from = head ? t.out + t.out_at : t.tail + t.tail_at;
        const std::size_t left = head ? t.out_size - t.out_at : t.tail_size - t.tail_at;
        if (left) {
            const int n = lanes_->write(lane, from, std::min<std::size_t>(left, piece));
            if (n < 0) leave(files, lane);
            if (n > 0) (head ? t.out_at : t.tail_at) += static_cast<std::size_t>(n);
            return n != 0;
        }
        if (t.pos < t.end) {
            t.at = Talk::At::file;
            show(t.what, t.pos);
        } else {
            leave(files, lane);
        }
        return true;
    }
    // Of several maps on their way the one that is coming is shown.
    void show(const Item& m, std::uint32_t at) noexcept {
        if (taker_ != none) return;
        state_.phase = Phase::going;
        state_.name = title_of(m);
        state_.of = m.bytes;
        state_.at = at;
    }
    bool send(Files& files, unsigned lane, Talk& t) noexcept {
        const auto& m = t.what;
        // What is left of the piece read last, if it was for this one.
        if (cached_lane_ != lane || t.pos < cached_at_ || t.pos >= cached_at_ + cached_) {
            const auto n = std::min<std::size_t>(piece, m.bytes - t.pos);
            if (open_lane_ != lane) open_lane_ = files.open(m.path) ? lane : none;
            if (open_lane_ != lane || files.size() != m.bytes ||
                !files.read(t.pos, read_.get(), n)) {
                leave(files, lane);
                return true;
            }
            cached_lane_ = lane;
            cached_at_ = t.pos;
            cached_ = n;
        }
        const auto have = std::min<std::size_t>(cached_at_ + cached_, t.end) - t.pos;
        const int n = lanes_->write(lane, read_.get() + (t.pos - cached_at_), have);
        if (n < 0) {
            leave(files, lane);
            return true;
        }
        t.pos += static_cast<std::uint32_t>(n);
        if (n > 0) show(m, t.pos);
        if (t.pos < t.end) return n > 0;
        if (t.end == m.bytes) ++state_.given;
        leave(files, lane);
        return true;
    }

    // ---- taking a map from a browser ----------------------------------------------
    void take_in(Files& files, unsigned lane, Talk& t, std::size_t body) noexcept {
        std::uint32_t bytes = 0;
        const char* size = field(t.in, "content-length");
        if (!uploads_) return say(t, "403 Forbidden", "This device only gives maps now.");
        if (!size || !number(size, bytes) || bytes < Archive::head_size)
            return say(t, "411 Length Required", "This is no map.");
        if (taker_ != none) return say(t, "503 Service Unavailable", "One map after the other.");
        if (maps_.size == Shelf::capacity)
            return say(t, "507 Insufficient Storage", "There are too many maps on the card.");
        std::uint64_t free = 0;
        if (files.room(free) && free < std::uint64_t{bytes} + spare)
            return say(t, "507 Insufficient Storage", "The card has no room for it.");
        if (!files.begin_part())
            return say(t, "500 Internal Server Error", "The card cannot be written.");
        char* name = t.in + std::strlen("PUT /new/");
        if (char* blank = std::strchr(name, ' ')) *blank = 0;
        taker_ = lane;
        state_.phase = Phase::going;
        state_.name = name_for(name, true);
        state_.of = bytes;
        t.at = Talk::At::coming;
        t.end = bytes;
        const auto early = std::min<std::size_t>(t.in_size - body, bytes);
        std::memcpy(write_.get(), t.in + body, early);
        write_size_ = early;
        state_.at = t.pos = static_cast<std::uint32_t>(early);
    }
    bool receive(Files& files, unsigned lane, Talk& t) noexcept {
        if (t.pos < t.end) {
            const auto n = fill(lane, t.pos, t.end);
            state_.at = t.pos;
            if (n < 0) {
                leave(files, lane);
                return true;
            }
            if (n == 0) {
                if (now_ - state_.moved > quiet_ms) leave(files, lane);
                return false;
            }
        }
        const bool all = t.pos == t.end;
        auto why = Trouble::none;
        if ((write_size_ == piece || all) && !flush(files)) why = Trouble::card_error;
        if (why == Trouble::none && !all) return true;
        if (why == Trouble::none)
            why = settle(files, state_.name, t.end);
        else
            files.drop_part();
        taker_ = none;
        state_.phase = Phase::waiting;
        t.only_head = false;
        if (why == Trouble::none) {
            ++state_.came;
            change_ = true;
            say(t, "201 Created", "It is on the card.");
        } else {
            say(t,
                why == Trouble::unsuited ? "415 Unsupported Media Type"
                                         : "500 Internal Server Error",
                why == Trouble::unsuited ? "This is no map the device can show, and no route."
                                         : "The card could not be written.");
        }
        return true;
    }
    // More of the map that is coming. As Lanes::read.
    int fill(unsigned lane, std::uint32_t& at, std::uint32_t of) noexcept {
        const auto want = std::min<std::size_t>(piece - write_size_, of - at);
        const int n = want ? lanes_->read(lane, write_.get() + write_size_, want) : 0;
        if (n > 0) {
            write_size_ += static_cast<std::size_t>(n);
            at += static_cast<std::uint32_t>(n);
        }
        return n;
    }
    bool flush(Files& files) noexcept {
        const bool ok = !write_size_ || files.append(write_.get(), write_size_);
        write_size_ = 0;
        return ok;
    }

    // ---- getting -------------------------------------------------------------------
    enum class Step : std::uint8_t { dial, reach, ask, head, body };
    bool get(Files& files) noexcept {
        if (over()) return false;
        switch (step_) {
            case Step::dial:
                if (role_ == Role::fetch && !part_) {
                    std::uint64_t free = 0;
                    const bool more = take_up(files);
                    const bool room =
                        !files.room(free) || free >= std::uint64_t{what_.bytes - state_.at} + spare;
                    if ((room || more) && from_.patient) note(files);
                    if (!room) {
                        put_aside(files);
                        fail(Trouble::no_room);
                        return false;
                    }
                    if (!more && !files.begin_part()) {
                        fail(Trouble::card_error);
                        return false;
                    }
                    part_ = true;
                }
                if (!lanes_->dial()) return false;
                step_ = Step::reach;
                return true;
            case Step::reach: {
                if (!lanes_->open(0)) return false;
                auto& w = *work_;
                w.answer_size = 0;
                request_size_ = static_cast<std::size_t>(
                    role_ == Role::ask
                        ? std::snprintf(request_, sizeof request_,
                                        "GET %s/list HTTP/1.1\r\nHost: %s\r\n"
                                        "Connection: close\r\n\r\n",
                                        from_.path, from_.host)
                        : std::snprintf(request_, sizeof request_,
                                        "GET %s/map/%u/%s HTTP/1.1\r\nHost: %s\r\n"
                                        "Connection: close\r\nRange: bytes=%lu-\r\n\r\n",
                                        from_.path, what_.number, web_name(what_.name).data(),
                                        from_.host, static_cast<unsigned long>(state_.at)));
                request_at_ = 0;
                step_ = Step::ask;
                return true;
            }
            case Step::ask: {
                const int n = lanes_->write(0, request_ + request_at_, request_size_ - request_at_);
                if (n < 0) return again();
                request_at_ += static_cast<std::size_t>(n);
                if (request_at_ == request_size_) step_ = Step::head;
                return n > 0;
            }
            case Step::head:
                return read_answer();
            case Step::body:
                return role_ == Role::ask ? read_list() : read_map(files);
        }
        return false;
    }
    // Blanks are the only thing in a harmless name that a line cannot hold.
    static std::array<char, 3 * title_max + 1> web_name(const Title& name) noexcept {
        std::array<char, 3 * title_max + 1> out{};
        std::size_t n = 0;
        for (const char* t = name.data(); *t; ++t)
            if (*t == ' ')
                for (const char c : {'%', '2', '0'})
                    out[n++] = c;
            else
                out[n++] = *t;
        return out;
    }
    // From the start, as far as it is not on the card yet.
    bool again() noexcept {
        lanes_->close(0);
        step_ = Step::dial;
        state_.moved = now_;
        ++tries_;
        if (from_.patient) {
            if (!went_) went_ = now_;
            pause_ = now_ + pause_after(tries_);
        }
        if (from_.patient ? now_ - went_ > (heard_ ? patient_ms : unheard_ms) : tries_ >= tries_max)
            fail(Trouble::lost);
        return false;
    }
    bool read_answer() noexcept {
        auto& w = *work_;
        const int n =
            lanes_->read(0, w.answer + w.answer_size, sizeof w.answer - 1 - w.answer_size);
        if (n < 0) return again();
        if (n == 0) return false;
        went_ = now_;
        heard_ = true;
        w.answer_size += static_cast<std::size_t>(n);
        w.answer[w.answer_size] = 0;
        char* end = std::strstr(w.answer, "\r\n\r\n");
        if (!end) {
            if (w.answer_size + 1 == sizeof w.answer) fail(Trouble::refused);
            return true;
        }
        end[2] = 0;
        const auto body = static_cast<std::size_t>(end + 4 - w.answer);
        // "HTTP/1.1 206 ..."; a server between may say 1.0.
        const char* s = w.answer + 9;
        std::uint32_t status = 0;
        if (!starts(w.answer, "HTTP/1.") || w.answer[8] != ' ' || !number(s, status)) status = 0;
        state_.answer = static_cast<unsigned>(status);
        const char* length = field(w.answer, "content-length");
        std::uint32_t left = 0;
        const bool known = length && number(length, left);
        if (role_ == Role::ask) {
            if (!known || status != 200 || left > sizeof w.answer - 1) {
                fail(Trouble::refused);
                return true;
            }
            left_ = left;
        } else {
            // Exactly the rest of the map that was offered, or nothing at all.
            const bool rest = status == 206 || (status == 200 && state_.at == 0);
            if (!known || !rest || left != state_.of - state_.at) {
                fail(Trouble::refused);
                return true;
            }
            state_.phase = Phase::going;
        }
        // What came with it is the beginning of the body.
        w.answer_size -= body;
        std::memmove(w.answer, w.answer + body, w.answer_size);
        early_ = 0;
        step_ = Step::body;
        return true;
    }
    bool read_list() noexcept {
        auto& w = *work_;
        if (w.answer_size < left_) {
            const int n = lanes_->read(0, w.answer + w.answer_size, left_ - w.answer_size);
            if (n < 0) return again();
            w.answer_size += static_cast<std::size_t>(n);
            if (w.answer_size < left_) return n > 0;
        }
        w.answer[left_] = 0;
        const char* t = w.answer;
        if (!starts(t, "MESHABLE-MAPS 1\n")) {
            fail(Trouble::refused);
            return true;
        }
        for (t = std::strchr(t, '\n') + 1; *t && offers_size_ < offers_.size();) {
            Offer o{};
            std::uint32_t index = 0;
            const char* end = std::strchr(t, '\n');
            if (!end || !number(t, index) || *t++ != ' ' || !number(t, o.bytes) || *t++ != ' ')
                break;
            char name[file_name_max]{};
            std::memcpy(name, t,
                        std::min<std::size_t>(sizeof name - 1, static_cast<std::size_t>(end - t)));
            o.number = index;
            o.name = name_for(name);
            offers_[offers_size_++] = o;
            t = end + 1;
        }
        lanes_->close(0);
        state_.phase = Phase::done;
        return true;
    }
    bool read_map(Files& files) noexcept {
        auto& w = *work_;
        if (early_ < w.answer_size) {
            const auto n = std::min<std::size_t>(
                {w.answer_size - early_, piece - write_size_, state_.of - state_.at});
            std::memcpy(write_.get() + write_size_, w.answer + early_, n);
            write_size_ += n;
            state_.at += static_cast<std::uint32_t>(n);
            early_ = n ? early_ + n : w.answer_size;
        } else if (state_.at < state_.of) {
            const int n = fill(0, state_.at, state_.of);
            if (n < 0) return again();  // what is in write_ stays and is written later
            if (n == 0) return false;
            tries_ = 0;
            went_ = now_;
        }
        const bool all = state_.at == state_.of;
        if (write_size_ == piece || all) {
            if (!flush(files) || !(all || make_sure(files))) {
                fail(Trouble::card_error);
                return true;
            }
        }
        if (!all) return true;
        part_ = false;
        lanes_->close(0);
        const auto why = settle(files, what_.name, what_.bytes);
        if (from_.patient) (void)files.remove(note_file);
        if (why != Trouble::none) {
            fail(why);
            return true;
        }
        change_ = true;
        ++state_.came;
        state_.phase = Phase::done;
        return true;
    }

    // ---- what is there of a map that did not come whole (v0.1.269) -------------------
    // While it comes, a note beside the part says what it will be. When that ends, or
    // the card comes back after the power went, the part is put aside under a name of
    // its own, and the same map goes on from there, days later, too. It always ends at
    // a whole piece.
    static constexpr const char *note_file = "MESHABLE/MAPS/COMING.TXT", *rest_start = "REST ";
    static constexpr std::uint32_t sure = (small ? 1 : 64) * piece;
    static void rest_path(const Offer& o, char (&out)[path_max]) noexcept {
        (void)std::snprintf(out, sizeof out, "%s/%s%lu %s.PRT", maps_folder, rest_start,
                            static_cast<unsigned long>(o.bytes), o.name.data());
    }
    static std::uint32_t length_of(Files& files, const char* path) noexcept {
        const auto n = files.open(path) ? files.size() : 0;
        files.close();
        return n;
    }
    void note(Files& files) noexcept {
        char line[sizeof(Title) + 16];
        const int n = std::snprintf(line, sizeof line, "%lu %s",
                                    static_cast<unsigned long>(what_.bytes), what_.name.data());
        (void)files.make(note_file, line, static_cast<std::size_t>(n));
    }
    void drop(Files& files) noexcept {
        files.drop_part();
        if (from_.patient) (void)files.remove(note_file);
    }
    void put_aside(Files& files) noexcept {
        char line[sizeof(Title) + 16]{}, path[path_max];
        Offer o{};
        (void)files.end_part();
        const auto n = files.open(note_file) ? files.size() : 0;
        const bool noted = n > 2 && n < sizeof line && files.read(0, line, n);
        files.close();
        const char* t = line;
        const auto there =
            noted && number(t, o.bytes) && *t++ == ' ' ? length_of(files, part_file) : 0;
        if (there && there % piece == 0 && there < o.bytes) {
            o.name = name_for(t);
            rest_path(o, path);
            (void)files.remove(path);
            (void)files.rename(part_file, path);
        }
        files.drop_part();
        if (n) (void)files.remove(note_file);
    }
    // Goes on with it, and clears away what is left of others.
    bool take_up(Files& files) noexcept {
        if (!from_.patient) return false;
        char path[path_max], name[file_name_max];
        rest_path(what_, path);
        const char* own = path + std::strlen(maps_folder) + 1;
        bool folder = false;
        for (unsigned i = 0; files.entry(maps_folder, i, name, sizeof name, folder);) {
            if (folder || !starts(name, rest_start) || same_words(name, own)) {
                ++i;
                continue;
            }
            char other[path_max];
            (void)std::snprintf(other, sizeof other, "%s/%s", maps_folder, name);
            files.close();
            if (!files.remove(other)) break;
            i = 0;
        }
        files.close();
        const auto there = length_of(files, path);
        if (!there || there % piece || there >= what_.bytes) {
            if (there) (void)files.remove(path);
            return false;
        }
        files.drop_part();
        if (!files.rename(path, part_file) || !files.resume_part(there)) return false;
        state_.at = there;
        return true;
    }
    // Written down for good now and then: a card pulled out keeps what was made sure of.
    bool make_sure(Files& files) noexcept {
        if (!from_.patient || state_.at % sure) return true;
        return files.end_part() && files.resume_part(state_.at);
    }

    static constexpr unsigned none = Lanes::most;
    static constexpr std::uint32_t spare = 256 * 1024;  // messages need room, too

    // The main loop's.
    Report shown_{};
    std::array<Offer, Shelf::capacity> offers_shown_{};
    std::size_t offers_shown_size_{};
    Wish wish_{};
    bool wished_{}, busy_{}, card_{}, changed_{}, maps_new_{};
    Shelf maps_next_{};
    // The task's while busy_.
    Role role_{};
    Source from_{};
    Lanes* lanes_{};
    bool uploads_{}, sweep_{}, change_{}, part_{}, heard_{};
    std::uint64_t now_{}, pause_{}, went_{};  // again at; when something came last
    Report state_{};
    Shelf maps_{};
    Offer what_{};
    std::array<Offer, Shelf::capacity> offers_{};
    std::size_t offers_size_{};
    Step step_{};
    unsigned tries_{}, taker_{none}, cached_lane_{none}, open_lane_{none};
    char request_[320]{};
    std::size_t request_size_{}, request_at_{}, early_{};
    std::uint32_t left_{};
    std::unique_ptr<Work> work_{};
    std::unique_ptr<std::uint8_t[]> read_{}, write_{};
    std::size_t write_size_{}, cached_{};
    std::uint32_t cached_at_{};
};

}  // namespace meshable::map
