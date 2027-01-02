#pragma once
// Maps on their way (v0.1.258): from this device to another one, to a phone or
// a computer, or here from a device nearby or from the website.
//
// Since v0.1.259 also everything that is missing around somebody in one go: the
// streets around their places first, which are smaller and wanted more (v0.1.269),
// then the big picture of the continent.
//
// What comes over somebody's Wi-Fi is taken up again by itself after a break, for
// as long as ten minutes without a word (v0.1.269).
//
// The pages (contacts/shelf_pages.hpp) say what is wanted and show how far it
// is; this goes on while other pages are open, and switches Wi-Fi off again:
// at the end, after a break nobody mends, and when nobody comes.
#include "copy.hpp"
#include "net.hpp"
#include "share.hpp"
#include "street_loader.hpp"

namespace meshable::map {

// What another device has to know to get a map: a line in a message everybody
// can read.
//     Map to get: Old town, 12 MB. Wi-Fi Meshable K7QX, key abcdefgh
//     Map to get: Old town, 12 MB. Over Bluetooth
// The network lives for minutes, and so does its key.
struct Invite {
    static constexpr std::size_t size_max = 11;
    static constexpr const char *words = "Map to get: ", *route_words = "Route to get: ",
                                *wifi = ". Wi-Fi ", *key_is = ", key ",
                                *bluetooth_words = ". Over Bluetooth";
    static constexpr std::size_t line_max =
        14 + title_max + 2 + size_max + 8 + Net::name_max + 6 + Net::key_max + 1;
    Title name{};  // a route's with its ending, which the line leaves out
    char size[size_max + 1]{};
    bool route() const noexcept { return is_route(name.data()); }
    bool bluetooth{};
    char network[Net::name_max + 1]{};
    char key[Net::key_max + 1]{};
};

inline void size_words(std::uint64_t bytes, char* out, std::size_t room) noexcept {
    const auto tenths = static_cast<unsigned>((bytes * 10 + (1u << 19)) >> 20);
    if (tenths < 10)
        (void)std::snprintf(out, room, "%u kB",
                            static_cast<unsigned>((bytes + 1023) / 1024) % 1025);
    else if (tenths < 100)
        (void)std::snprintf(out, room, "%u.%u MB", tenths / 10, tenths % 10);
    else
        (void)std::snprintf(out, room, "%u MB",
                            static_cast<unsigned>((bytes + (1u << 19)) >> 20) % 100000);
}
inline void write_invite(const Invite& i, char* out, std::size_t room) noexcept {
    const char* words = i.route() ? Invite::route_words : Invite::words;
    const auto n =
        static_cast<int>(std::strlen(i.name.data()) - (i.route() ? std::strlen(ways_end) : 0));
    if (i.bluetooth)
        (void)std::snprintf(out, room, "%s%.*s, %s%s", words, n, i.name.data(), i.size,
                            Invite::bluetooth_words);
    else
        (void)std::snprintf(out, room, "%s%.*s, %s%s%s%s%s", words, n, i.name.data(), i.size,
                            Invite::wifi, i.network, Invite::key_is, i.key);
}
// False: other words. What comes out is harmless, whoever wrote the line.
inline bool read_invite(const char* line, Invite& out) noexcept {
    const auto n = std::strlen(Invite::words), r = std::strlen(Invite::route_words);
    const bool route = std::strncmp(line, Invite::route_words, r) == 0;
    if (!route && std::strncmp(line, Invite::words, n) != 0) return false;
    line += route ? r : n;
    Invite i{};
    const auto take = [](const char* from, const char* to, char* into, std::size_t room) noexcept {
        const auto len = static_cast<std::size_t>(to - from);
        if (!len || len >= room) return false;
        for (const char* t = from; t != to; ++t)
            if (*t < ' ' || *t > '~') return false;
        std::memcpy(into, from, len);
        into[len] = 0;
        return true;
    };
    const char* rest = std::strstr(line, Invite::wifi);
    i.bluetooth = !rest;
    if (!rest) rest = std::strstr(line, Invite::bluetooth_words);
    if (!rest) return false;
    // The size is behind the last comma: a name may have one, too.
    const char* comma = nullptr;
    for (const char* t = line; t + 1 < rest; ++t)
        if (t[0] == ',' && t[1] == ' ') comma = t;
    char name[title_max + 1]{};
    if (!comma || !take(line, comma, name, sizeof name) ||
        !take(comma + 2, rest, i.size, sizeof i.size))
        return false;
    i.name = route ? route_title(name) : harmless(name);
    if (!i.bluetooth) {
        rest += std::strlen(Invite::wifi);
        const char* key = std::strstr(rest, Invite::key_is);
        if (!key || !take(rest, key, i.network, sizeof i.network)) return false;
        key += std::strlen(Invite::key_is);
        if (!take(key, key + std::strlen(key), i.key, sizeof i.key) ||
            std::strlen(i.key) < Net::key_min)
            return false;
    }
    out = i;
    return true;
}

// Asking for one (v0.1.260), in a line everybody can read. It says what is
// missing and never where somebody is.
//     Can you give me a map? Missing: Europe, streets
struct Request {
    static constexpr const char *words = "Can you give me a map?",
                                *missing = " Missing: ", *streets_word = "streets";
    static constexpr std::size_t line_max = 22 + 10 + title_max + 2 + 7 + 1;
    Title continent{};  // "" when it is there
    bool streets{};
    bool any() const noexcept { return !*continent.data() && !streets; }
};
inline void write_request(const Request& r, char* out, std::size_t room) noexcept {
    const bool c = *r.continent.data() != 0;
    (void)std::snprintf(out, room, "%s%s%s%s%s", Request::words, r.any() ? "" : Request::missing,
                        r.continent.data(), c && r.streets ? ", " : "",
                        r.streets ? Request::streets_word : "");
}
inline bool read_request(const char* line, Request& out) noexcept {
    const auto n = std::strlen(Request::words), m = std::strlen(Request::missing);
    if (std::strncmp(line, Request::words, n) != 0) return false;
    line += n;
    Request r{};
    if (*line) {
        if (std::strncmp(line, Request::missing, m) != 0) return false;
        line += m;
        char name[title_max + 1]{};
        const auto all = std::strlen(line), end = std::strlen(Request::streets_word);
        r.streets = all >= end && std::strcmp(line + all - end, Request::streets_word) == 0 &&
                    (all == end ||
                     (all > end + 2 && line[all - end - 2] == ',' && line[all - end - 1] == ' '));
        const auto left = !r.streets ? all : all == end ? 0 : all - end - 2;
        const bool letter = lower(*line) >= 'a' && lower(*line) <= 'z';
        if (left > title_max || !letter) return false;
        std::memcpy(name, line, left);
        if (left) r.continent = harmless(name);
    }
    out = r;
    return true;
}

class Mover {
public:
    enum class Goal : std::uint8_t {
        none,
        give,       // to a device nearby
        give_page,  // to a phone or a computer, which may also bring some
        near,       // from a device nearby
        site,       // from the website
        missing     // what is not there yet: a continent, streets around places
    };
    enum class Stage : std::uint8_t {
        idle,
        waiting,  // for the way to be free: the invitation goes out first
        starting,
        open,      // giving: somebody can come
        joining,   // the other network
        pausing,   // it broke off, or did not let us in: again soon, by itself
        asking,    // what is there?
        choosing,  // offers()
        getting,
        streets,  // from the map service
        done,
        failed
    };
    // What went wrong, for words on a page.
    enum class Why : std::uint8_t {
        none,
        memory,
        not_there,
        key,
        address,
        weak,
        lost,
        refused,
        nothing,  // the other device has no map, or not that one
        room,
        card,
        no_card,
        unsuited,
        nobody  // came
    };
    static constexpr std::uint64_t quiet_ms = 10ull * 60 * 1000;
    static constexpr const char *site_host = "meshable.org", *site_path = "/maps/world";
    static constexpr const char* own_name = "Meshable ";

    // `net` may be null: a device without Wi-Fi of its own.
    void attach(Net* net, Share* share, StreetLoader* streets = nullptr) noexcept {
        net_ = net;
        share_ = share;
        streets_ = streets;
    }
    bool ready() const noexcept { return share_ != nullptr; }
    bool has_wifi() const noexcept { return ready() && net_; }
    bool has_streets() const noexcept { return has_wifi() && streets_; }

    // ---- what is wanted -----------------------------------------------------------
    // `dice`: eight bytes nobody can guess.
    void give(const Shelf& maps, bool page, const std::uint8_t (&dice)[12]) noexcept {
        stop();
        goal_ = page ? Goal::give_page : Goal::give;
        maps_ = maps;
        // Without the letters that are taken for one another.
        constexpr char many[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789",
                       few[] = "abcdefghjkmnpqrstuvwxyz";
        std::size_t n = std::strlen(own_name);
        std::memcpy(name_, own_name, n);
        for (unsigned i = 0; i < 4; ++i)
            name_[n++] = many[dice[i] % (sizeof many - 1)];
        name_[n] = 0;
        for (unsigned i = 0; i < 8; ++i)
            key_[i] = few[dice[4 + i] % (sizeof few - 1)];
        key_[8] = 0;
        stage_ = Stage::waiting;
    }
    // To one device over a way that is there already: Bluetooth.
    void give(const Shelf& maps, Lanes& way) noexcept {
        stop();
        goal_ = Goal::give;
        maps_ = maps;
        direct_ = &way;
        stage_ = Stage::waiting;
    }
    void get(Lanes& way, const Title& want) noexcept {
        stop();
        goal_ = Goal::near;
        want_ = want;
        direct_ = &way;
        stage_ = Stage::waiting;
    }
    // Joins and asks. `want`: this one, without asking the user again.
    void get(const char* network, const char* key, bool site, const Title* want) noexcept {
        stop();
        goal_ = site ? Goal::site : Goal::near;
        copy(name_, network);
        copy(key_, key);
        want_ = want ? *want : Title{};
        stage_ = Stage::waiting;
    }
    // Everything that is missing, over a network that leads to the internet:
    // `continent` or null, then the streets around these places. One press of the
    // owner starts it, as the map service asks. `agent`: how this app is called.
    void get_missing(const char* network, const char* key, const Title* continent,
                     const places::Point* places, std::size_t n, const char* agent) noexcept {
        stop();
        goal_ = Goal::missing;
        copy(name_, network);
        copy(key_, key);
        want_ = continent ? *continent : Title{};
        places_size_ = 0;
        for (std::size_t i = 0; i < n && places_size_ < places_.size(); ++i)
            places_[places_size_++] = places[i];
        agent_ = agent;
        stage_ = Stage::waiting;
    }
    // One of offers().
    void choose(std::size_t i) noexcept {
        if (stage_ != Stage::choosing || i >= share_->offers_size()) return;
        taken_ = share_->offers()[i];
        share_->fetch(source(), taken_);
        stage_ = Stage::getting;
    }
    // Which networks are near; then networks().
    void look() noexcept {
        if (!has_wifi() || (busy() && !looking_)) return;
        stop();
        looking_ = look_next_ = looked_ = true;
    }
    // The maps on the card have changed while they are given.
    void maps(const Shelf& maps) noexcept {
        maps_ = maps;
        if (stage_ == Stage::open) share_->maps(maps);
    }
    void stop() noexcept {
        if (!ready()) return;
        if (share_->active()) share_->stop();
        if (streets_ && streets_->active()) streets_->stop();
        if (net_) net_->off();
        direct_ = nullptr;
        *name_ = *key_ = 0;
        want_ = {};
        goal_ = Goal::none;
        stage_ = Stage::idle;
        why_ = Why::none;
        looking_ = look_next_ = false;
        quiet_ = 0;
        last_streets_ = {};
        came_ = been_in_ = false;
        later_ = Why::none;
        rejoins_ = 0;
        next_ = went_ = went_at_ = 0;
        before_ = Stage::joining;
    }

    // ---- what there is to show --------------------------------------------------------
    Goal goal() const noexcept { return goal_; }
    Stage stage() const noexcept { return stage_; }
    Why why() const noexcept { return why_; }
    const char* network() const noexcept { return name_; }
    const char* key() const noexcept { return key_; }
    const Title& want() const noexcept { return want_; }
    const Share::Offer& taken() const noexcept { return taken_; }
    const Share::Report& report() const noexcept {
        return stage_ == Stage::done || stage_ == Stage::failed ? last_ : share_->report();
    }
    // The streets, and whether the continent before them is on the card now.
    const StreetLoader::Report& streets() const noexcept {
        const auto now = stage_ == Stage::pausing ? before_ : stage_;
        return now == Stage::streets ? streets_->report() : last_streets_;
    }
    bool continent_came() const noexcept { return came_; }
    // The number a server said last, such as 403; 0: none, or nobody answered.
    unsigned answered() const noexcept {
        const auto& s = streets();
        return s.phase != StreetLoader::Phase::idle ? s.answer : report().answer;
    }
    const Shelf& giving() const noexcept { return maps_; }
    unsigned guests() const noexcept { return net_ ? net_->guests() : 0; }
    std::size_t offers_size() const noexcept { return share_ ? share_->offers_size() : 0; }
    const Share::Offer& offer(std::size_t i) const noexcept { return share_->offers()[i]; }
    bool looking() const noexcept { return looking_; }
    std::size_t networks(Net::Found* out, std::size_t room) const noexcept {
        return net_ && looked_ && !looking_ ? net_->found(out, room) : 0;
    }
    // Bluetooth keeps off the air and out of the memory meanwhile.
    bool on_wifi() const noexcept { return busy() && !direct_; }
    bool busy() const noexcept {
        return looking_ ||
               (stage_ != Stage::idle && stage_ != Stage::done && stage_ != Stage::failed);
    }
    bool over_bluetooth() const noexcept { return direct_ != nullptr; }
    // Pausing: seconds until it tries again. And how often it had to, in a row.
    unsigned soon() const noexcept { return soon_; }
    unsigned rejoins() const noexcept { return rejoins_; }
    // What was going on when the line broke.
    Stage before() const noexcept { return before_; }
    // The owner's Wi-Fi is hard to hear here, so everything is slow.
    bool faint() const noexcept {
        const int s = net_ && !direct_ && far() && busy() ? net_->signal() : 0;
        return s && s <= faint_dbm;
    }
    // Bytes a second, 0 while that is not known.
    std::uint32_t speed() const noexcept { return speed_; }

    // Every loop. `free`: the way is free, so nothing waits for Bluetooth any more.
    void service(std::uint64_t now, bool free) noexcept {
        if (!ready()) return;
        if (looking_) {  // only with Wi-Fi
            if (look_next_ && free) {
                look_next_ = false;
                (void)net_->look();
            } else if (!look_next_ && net_->state() != Net::State::busy) {
                looking_ = false;
            }
            return;
        }
        if (!busy()) return;
        const auto net = net_ ? net_->state() : Net::State::off;
        const auto& r = share_->report();
        if (!quiet_ || moved(r)) quiet_ = now ? now : 1;
        measure(r, now);
        if (!went_ || bytes(r) != went_at_) {
            went_ = now ? now : 1;
            if (went_at_ != bytes(r)) rejoins_ = 0;
            went_at_ = bytes(r);
        }
        switch (stage_) {
            case Stage::waiting:
                if (!free) return;
                quiet_ = now;
                if (direct_) {
                    if (gives())
                        share_->give(*direct_, maps_, false);
                    else
                        share_->ask(source());
                    stage_ = gives() ? Stage::open : Stage::asking;
                } else if (!net_) {
                    fail(Why::memory);
                } else if (gives()) {
                    stage_ = Stage::starting;
                    (void)net_->host(name_, key_);
                } else {
                    stage_ = Stage::joining;
                    (void)net_->join(name_, key_, goal_ == Goal::site || goal_ == Goal::missing);
                }
                return;
            case Stage::starting:
                if (net == Net::State::busy) return;
                if (net != Net::State::hosting) return fail(Why::memory);
                share_->give(net_->nearby(), maps_, goal_ == Goal::give_page);
                stage_ = Stage::open;
                return;
            case Stage::open:
                if (r.phase == Share::Phase::failed) return fail(of(r.trouble));
                if (!direct_ && net != Net::State::hosting) return fail(Why::lost);
                if (now - quiet_ > quiet_ms) return r.given ? finish() : fail(Why::nobody);
                return;
            case Stage::joining:
                if (net == Net::State::busy) return;
                if (net != Net::State::joined) return broke(of(net_->fault()), now);
                been_in_ = true;
                if (before_ != Stage::joining) {
                    stage_ = before_;
                    return;
                }
                if (goal_ == Goal::missing && places_size_) return begin_streets();
                share_->ask(source());
                stage_ = Stage::asking;
                return;
            case Stage::pausing:
                soon_ = now < next_ ? static_cast<unsigned>((next_ - now + 999) / 1000) : 0;
                if (soon_) return;
                (void)net_->join(name_, key_, true);
                stage_ = Stage::joining;
                return;
            case Stage::asking:
                if (!direct_ && net == Net::State::failed) return broke(of(net_->fault()), now);
                if (r.phase == Share::Phase::failed) return fail(of(r.trouble));
                if (r.phase != Share::Phase::done) return;
                asked();
                return;
            case Stage::choosing:
                if (now - quiet_ > quiet_ms) fail(Why::nobody);
                return;
            case Stage::getting:
                if (!direct_ && net == Net::State::failed) return broke(of(net_->fault()), now);
                if (r.phase == Share::Phase::failed) return fail(of(r.trouble));
                if (r.phase != Share::Phase::done) return;
                came_ = true;
                finish();
                return;
            case Stage::streets: {
                using Phase = StreetLoader::Phase;
                const auto& s = streets_->report();
                if (net == Net::State::failed) return broke(of(net_->fault()), now);
                // A service that says no, or nothing, leaves the other one to be asked.
                if (s.phase == Phase::failed && s.trouble != Trouble::refused &&
                    s.trouble != Trouble::lost)
                    return fail(of(s.trouble));
                if (s.phase == Phase::failed) later_ = of(s.trouble);
                if (s.phase == Phase::failed || s.phase == Phase::done) after_streets();
                return;
            }
            default:
                return;
        }
    }

private:
    static constexpr unsigned joins_max = 3;  // before it was ever let in
    static constexpr int faint_dbm = -70;
    bool far() const noexcept { return goal_ == Goal::site || goal_ == Goal::missing; }
    bool gives() const noexcept { return goal_ == Goal::give || goal_ == Goal::give_page; }
    template <std::size_t N>
    static void copy(char (&out)[N], const char* in) noexcept {
        (void)std::snprintf(out, N, "%s", in ? in : "");
    }
    Share::Source source() const noexcept {
        if (far()) return {&net_->site(site_host), site_host, site_path, true};
        return {direct_ ? direct_ : &net_->nearby()};
    }
    void asked() noexcept {
        if (!share_->offers_size()) return last_streets_.maps ? finish() : fail(Why::nothing);
        stage_ = Stage::choosing;
        if (*want_.data())
            for (std::size_t i = 0; i < share_->offers_size(); ++i)
                if (same_words(share_->offers()[i].name.data(), want_.data())) return choose(i);
        // Without the continent the streets were still worth having.
        if (goal_ == Goal::missing) last_streets_.maps ? finish() : fail(Why::nothing);
    }
    void after_streets() noexcept {
        if (!*want_.data()) return finish();
        last_streets_ = streets_->report();
        streets_->stop();
        share_->ask(source());
        stage_ = Stage::asking;
    }
    // The line is gone, or the way in is not open. A key that was good before is good.
    void broke(Why why, std::uint64_t now) noexcept {
        const bool for_good = why == Why::memory || (why == Why::key && !been_in_) ||
                              (!been_in_ && rejoins_ >= joins_max) || now - went_ > patient_ms;
        if (!far() || for_good) return fail(why);
        if (stage_ != Stage::joining) before_ = stage_;
        net_->off();
        next_ = now + pause_after(++rejoins_ + 1);
        why_ = why;
        stage_ = Stage::pausing;
    }
    void begin_streets() noexcept {
        if (!streets_ || !places_size_) return fail(Why::nothing);
        share_->stop();
        streets_->load(net_->site(StreetLoader::host), places_.data(), places_size_, agent_);
        stage_ = Stage::streets;
    }
    // The network goes; what was reached stays to be read.
    void end(Stage how) noexcept {
        last_ = share_->report();
        if (share_->active()) share_->stop();
        if (streets_) {
            if (stage_ == Stage::streets) last_streets_ = streets_->report();
            if (streets_->active()) streets_->stop();
        }
        if (net_) net_->off();
        stage_ = how;
    }
    void finish() noexcept { later_ == Why::none ? end(Stage::done) : fail(later_); }
    void fail(Why why) noexcept {
        end(Stage::failed);
        why_ = why;
    }
    static Why of(Net::Fault f) noexcept {
        switch (f) {
            case Net::Fault::no_memory:
                return Why::memory;
            case Net::Fault::not_there:
                return Why::not_there;
            case Net::Fault::wrong_key:
                return Why::key;
            case Net::Fault::no_address:
                return Why::address;
            case Net::Fault::weak:
                return Why::weak;
            default:
                return Why::lost;
        }
    }
    static Why of(Trouble t) noexcept {
        switch (t) {
            case Trouble::no_memory:
                return Why::memory;
            case Trouble::no_room:
                return Why::room;
            case Trouble::no_card:
                return Why::no_card;
            case Trouble::card_error:
                return Why::card;
            case Trouble::refused:
                return Why::refused;
            case Trouble::unsuited:
                return Why::unsuited;
            default:
                return Why::lost;
        }
    }
    std::uint32_t bytes(const Share::Report& r) const noexcept {
        const auto now = stage_ == Stage::pausing || stage_ == Stage::joining ? before_ : stage_;
        return now == Stage::streets ? streets_->report().bytes : r.at;
    }
    bool moved(const Share::Report& r) noexcept {
        const auto now_at = std::uint64_t{bytes(r)} + (std::uint64_t{r.given + r.came} << 32) +
                            (std::uint64_t{guests()} << 48);
        const bool did = now_at != at_ || stage_ != stage_seen_;
        at_ = now_at;
        stage_seen_ = stage_;
        return did;
    }
    // Over the last few seconds, so that a slow start does not count for ever.
    void measure(const Share::Report& r, std::uint64_t now) noexcept {
        const bool going = r.phase == Share::Phase::going || stage_ == Stage::streets;
        const auto at = bytes(r);
        if (!going || at < speed_at_) {
            speed_ = 0;
            speed_at_ = going ? at : 0;
            speed_from_ = now;
            return;
        }
        if (now - speed_from_ < 3000) return;
        const auto fresh =
            static_cast<std::uint32_t>(std::uint64_t{at - speed_at_} * 1000 / (now - speed_from_));
        speed_ = speed_ ? static_cast<std::uint32_t>((speed_ * 3ull + fresh) / 4) : fresh;
        speed_at_ = at;
        speed_from_ = now;
    }

    Net* net_{};
    Share* share_{};
    StreetLoader* streets_{};
    Lanes* direct_{};
    Goal goal_{};
    Stage stage_{}, stage_seen_{};
    Why why_{};
    char name_[Net::name_max + 1]{}, key_[Net::key_max + 1]{};
    Title want_{};
    Shelf maps_{};
    Share::Offer taken_{};
    Share::Report last_{};
    StreetLoader::Report last_streets_{};
    std::array<places::Point, StreetLoader::places_max> places_{};
    std::size_t places_size_{};
    const char* agent_ = "Meshable";
    bool came_{}, been_in_{};
    Why later_{};  // of the first half, said when the second is over
    Stage before_{Stage::joining};
    unsigned rejoins_{}, soon_{};
    std::uint64_t next_{}, went_{}, went_at_{};  // joins again at; when bytes came last
    bool looking_{}, look_next_{}, looked_{};
    std::uint64_t quiet_{}, at_{}, speed_from_{};
    std::uint32_t speed_at_{}, speed_{};
};

// Everything about maps that go from here to there. Apart from the app, which
// is made anew with each identity; the card service works with it.
struct Passing {
    Share share{};
    Copy copy{};
    StreetLoader streets{};
    Mover mover{};
};

}  // namespace meshable::map
