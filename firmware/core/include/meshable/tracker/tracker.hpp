#pragma once
// A device without a screen that remembers and tells where it is (v0.1.264): the
// SenseCAP T1000-E. It is everything of it but the chips, so that whole trackers
// run in the tests on a computer, beside whole Pagers.
//
//  - It belongs to whoever has paired with it, up to four people. Pairing is only
//    possible while its owner has just switched it on new, or holds its button.
//  - It keeps its route in the flash of its chip (log.hpp).
//  - While it moves it writes down a place every minute, however often it sends one.
//  - It tells its owners, each sealed for them, what is new: every five minutes, or
//    as they like it, from once a minute to never (v0.1.269). Then they get it all
//    over Bluetooth when they are near, and by LoRa only what cannot wait and the
//    word from its rest below, without a place: an alarm has to reach it.
//    Who was out of reach gets everything they missed as soon as they are heard
//    again, without asking, also after a restart (v0.1.268, contacts/paths.hpp).
//  - It rings until it is found when an owner wants that, from wherever they reach it.
//  - It gives whole routes as files over Bluetooth. It has no Wi-Fi.
//  - It says by itself what cannot wait (watch.hpp, v0.1.265): somebody needs help,
//    it is moved, it leaves its circle, it is hot, its battery is low.
//  - Told to save its battery, it looks for satellites only once a minute, and at
//    rest its LoRa receiver sleeps too, with a word and an open ear every half hour.
//
// Everything runs in one loop. The board brings places, movement, the battery and
// the button, and asks which sound to make and whether satellites are needed.
#include "../contacts/link.hpp"
#include "../contacts/places.hpp"
#include "../contacts/radio_starts.hpp"
#include "../contacts/self.hpp"
#include "../map/mover.hpp"
#include "route_file.hpp"
#include "watch.hpp"
#include <algorithm>
#include <tuple>

namespace meshable::tracker {

enum class Sound : std::uint8_t {
    none,
    started,
    pairing,    // it can be paired with now
    paired,     // somebody is an owner now
    fine,       // the button: it knows its place and has an owner
    searching,  // the button: it does not know its place
    alone,      // the button: nobody has paired with it
    call,       // its owner is looking for it
    forgotten,  // it is as new
    help,       // it is asking its owners for help
    told,       // one of them has got what it said
    seen,       // one of them has read that it needs help
    alarm,      // it wants to be found, until somebody presses its button
    quiet       // that is over
};

class Tracker {
public:
    static constexpr std::size_t owners_max = 4;
    static constexpr std::uint64_t pairing_new_ms = 10ull * 60 * 1000,
                                   pairing_ms = 2ull * 60 * 1000, call_ms = 20000,
                                   rest_ms = 3ull * 60 * 1000,  // without moving
        new_route_ms = 30ull * 60 * 1000, gone_ms = 5000, look_ms = 15ull * 60 * 1000,
                                   look_for_ms = 90000, fresh_ms = 90000;
    // What it says by itself: how often it tries, for how long, and how closely it
    // is followed after that.
    static constexpr std::uint64_t news_ms = 12ull * 3600 * 1000, help_ms = 60ull * 60 * 1000,
                                   help_again_ms = 90000, chase_ms = 30ull * 60 * 1000;
    static constexpr std::uint32_t chase_s = 30;
    // At rest with its battery saved: LoRa is off but for a word now and then.
    static constexpr std::uint64_t nap_after_ms = 10ull * 60 * 1000, nap_ms = 30ull * 60 * 1000,
                                   listen_ms = 25000;
    static constexpr std::uint32_t alarm_max_s = 600;
    // How often it notes in its flash up to where its owners have everything.
    static constexpr std::uint64_t note_ms = 10ull * 60 * 1000;
    static constexpr double smooth_m = 60;
    // What it writes down does not depend on what it sends (owner, 2027-01-01). To
    // save its battery the receiver is off between two places. How long before the
    // next one it has to start is learned from the last time.
    static constexpr std::uint64_t record_ms = 60000, head_least_ms = 5000, head_most_ms = 45000;

    Tracker(contacts::Link& link, contacts::Store& store, Pages& pages, mesh::Node& node,
            mesh::CoreNode& core, contacts::Version firmware) noexcept
        : link_(link), store_(store), node_(node), core_(core), firmware_(firmware) {
        (void)log_.open(pages);
        load();
        mover_.attach(nullptr, &share_);
        share_.card_in();
        sound_ = Sound::started;
    }

    // ---- what the board brings -------------------------------------------------------
    void attach_worker(mesh::Worker& worker) noexcept {
        node_.attach_worker(worker);
        core_.attach_worker(worker);
    }
    // A place from the receiver, and what time it says.
    void fix(const clocks::Fix& f, std::uint32_t utc, std::uint64_t now) noexcept {
        set_time(utc, now);
        satellites_ = f.satellites;
        if (!utc || f.about_m > 40 || !f.at.valid()) return;
        const auto was = fix_at_;
        fix_at_ = now ? now : 1;
        if (looks_since_) {
            head_ms_ = std::clamp((now - looks_since_) * 3 / 2 + 3000, head_least_ms, head_most_ms);
            looks_since_ = 0;
        }
        here_ = {f.at, utc, false};
        if (const auto w = watch_.place(fence_, f.at, f.about_m); w != What{}) {
            if (w == What::left) chase(now);
            news(w, now);
        }
        // Going smoothly, as in a train, may not be felt.
        if (places::distance(anchor_, f.at) > smooth_m) {
            anchor_ = f.at;
            if (moved_at_) moved(now);
        }
        if (saved_.profile.track) remember(was, now);
        // Somebody wanted to know where it is now.
        if (!wanted_at_) return;
        wanted_at_ = 0;
        for (std::size_t i = 0; i < owners(); ++i)
            telling(saved_.me.book.at(i)->card.id).path.urge(now);
    }
    // Its movement sensor felt something. Without such a sensor it is never called,
    // and the receiver stays on.
    void moved(std::uint64_t now) noexcept {
        moved_at_ = now ? now : 1;
        if (watch_.felt(now) && saved_.profile.guard) {
            chase(now);
            news(What::moved, now);
        }
    }
    void battery(std::uint32_t percent, bool charging, std::uint64_t now) noexcept {
        level_ = percent <= 100 ? percent + 1 : 0;
        charging_ = charging;
        if (level_ && watch_.battery(percent, charging, now)) news(What::low, now, percent);
    }
    // How warm it is in there, in degrees Celsius.
    void warm(int c, std::uint64_t now) noexcept {
        warm_ = c >= -40 && c <= 100 ? static_cast<std::uint32_t>(c + 41) : 0;
        if (warm_ && watch_.warm(c, saved_.profile.hot))
            news(What::hot, now, static_cast<std::uint32_t>(c));
    }
    // The button: a short press asks how it is, holding it opens it for pairing,
    // holding it very long makes it as new.
    void pressed(std::uint64_t now) noexcept {
        if (found(now)) return;
        sound_ = !owners() ? Sound::alone : known(now) ? Sound::fine : Sound::searching;
        if (!owners()) open_pairing(now, pairing_new_ms);
    }
    // Pressed twice: its owners get to know that all is well, and where it is.
    void all_well(std::uint64_t now) noexcept {
        if (found(now)) return;
        if (!owners()) return pressed(now);
        sound_ = Sound::told;
        news(What::here, now);
    }
    // Five times: it needs help, until somebody has read it. Five times again: no.
    void help(std::uint64_t now) noexcept {
        alarm_until_ = 0;
        if (!owners()) return pressed(now);
        if (helping(now)) {
            help_until_ = 0;
            return all_well(now);
        }
        help_until_ = now + help_ms;
        help_number_ = 0;
        help_next_ = now + help_again_ms;
        chase(now);
        news(What::help, now);
        sound_ = Sound::help;
    }
    // It is going to be switched off, or its battery is empty. True: that is told,
    // or there is no more time for it.
    void goodbye(bool empty, std::uint64_t now) noexcept {
        bye_until_ = now + 12000;
        alarm_until_ = 0;
        note_told();
        news(What::off, now, empty ? 1 : 0);
    }
    bool may_go(std::uint64_t now) const noexcept {
        for (const auto& t : tellings_)
            if (t.size && saved_.me.book.find(t.who)) return now >= bye_until_;
        return true;
    }
    void held(std::uint64_t now) noexcept {
        open_pairing(now, pairing_ms);
        sound_ = Sound::pairing;
    }
    void forget_everything(std::uint64_t now) noexcept {
        for (std::size_t i = 0; i < owners(); ++i)
            (void)link_.forget(saved_.me.book.at(i)->address);
        (void)log_.clear();
        const auto id = saved_.me.id;
        saved_ = {};
        saved_.me.id = id;
        named();
        tellings_ = {};
        fence_ = {};
        watch_ = {};
        help_until_ = chase_until_ = alarm_until_ = 0;
        noted_ = {};
        here_ = {};
        fix_at_ = 0;
        thin_.restart();
        keep();
        apply();
        open_pairing(now, pairing_new_ms);
        sound_ = Sound::forgotten;
    }

    // ---- what the board asks ------------------------------------------------------------
    // Whether satellites are needed now.
    bool wants_places(std::uint64_t now) noexcept {
        const bool looks = needs_places(now);
        if (looks != looks_) looks_since_ = looks ? now : 0;
        return looks_ = looks;
    }
    bool needs_places(std::uint64_t now) noexcept {
        if (chased(now) || (wanted_at_ && now - wanted_at_ < look_for_ms)) return true;
        if (!saved_.profile.track) return false;
        const bool rests = moved_at_ && now - moved_at_ >= rest_ms;
        if (!rests) {
            look_at_ = now;
            return !saved_.profile.saver || !fix_at_ || now - fix_at_ + head_ms_ >= record_ms;
        }
        // At rest: a look now and then, in case the sensor missed something.
        if (now - look_at_ >= (saved_.profile.saver ? 4 : 1) * look_ms) look_at_ = now;
        return now - look_at_ < look_for_ms && fix_at_ < look_at_;
    }
    Sound take_sound() noexcept {
        const auto s = sound_;
        sound_ = Sound::none;
        const bool always = s == Sound::call || s >= Sound::forgotten;
        return saved_.profile.sounds || always ? s : Sound::none;
    }
    bool calling(std::uint64_t now) const noexcept { return now < call_until_; }
    bool alarming(std::uint64_t now) const noexcept { return now < alarm_until_; }
    bool pairing(std::uint64_t now) const noexcept { return now < pairing_until_; }
    bool known(std::uint64_t now) const noexcept {
        return fix_at_ && now - fix_at_ < fresh_ms + (saved_.profile.saver ? record_ms : 0);
    }
    bool helping(std::uint64_t now) const noexcept { return now < help_until_; }
    bool chased(std::uint64_t now) const noexcept { return now < chase_until_; }
    // It has nothing to do before something happens: the board may rest longer.
    bool dozing() const noexcept { return napping_; }
    const Fence& fence() const noexcept { return fence_; }
    std::size_t owners() const noexcept { return saved_.me.book.size(); }
    const contacts::Saved& me() const noexcept { return saved_.me; }
    const Profile& profile() const noexcept { return saved_.profile; }
    const PlaceLog& log() const noexcept { return log_; }
    bool giving() const noexcept { return mover_.busy(); }
    bool radio_failed() const noexcept { return starts_.failed(); }
    unsigned satellites() const noexcept { return satellites_; }
    bool bluetooth_on() const noexcept { return up_; }
    bool radio_on() const noexcept { return node_.running() || core_.running(); }

    // ---- the loop ------------------------------------------------------------------------
    void service(std::uint64_t now) noexcept {
        now_ = now;
        if (!begun_) begin();
        contacts::Event e{};
        while (link_.poll(e))
            handle(e);
        keys();
        radios();
        if (up_ && pairing(now) != discovering_) {
            discovering_ = pairing(now);
            (void)link_.discover(discovering_);
        }
        settle();
        if (helping(now) && now >= help_next_) {
            help_next_ = now + help_again_ms;
            news(What::help, now);
            sound_ = Sound::help;
        }
        tell();
        files();
        if (dirty_ && now >= save_at_) keep();
        if (now >= note_at_) {
            note_at_ = now + note_ms;
            if (begun_) note_told();
        }
    }

private:
    using Link = contacts::Link;
    struct Record {
        contacts::Saved me{};
        Profile profile{};
        std::uint32_t path{};  // the number of its path
    };
    struct Telling {
        contacts::DeviceId who{};
        contacts::PathTelling path{};
        std::uint32_t token{};
        bool near{}, news_near{};  // over Bluetooth: its places, and its last news
        // What cannot wait, the oldest first.
        std::array<News, 4> news{};
        std::size_t size{};
        std::uint64_t since{}, next{};
        std::uint32_t news_token{};
        unsigned tries{};
        bool hello{};  // a word from its nap
        // Asked by LoRa where it is, which gets a line by LoRa; how the last one went.
        bool asked{}, path_near{};
    };
    // Up to when an owner has everything, as noted in flash.
    struct Noted {
        contacts::DeviceId who{};
        std::uint32_t when{};
    };

    // ---- its record ------------------------------------------------------------------------
    // The identity is kept as everywhere; what only a tracker has in a record of
    // its own: a line as its owners write it.
    static constexpr const char* own_record = "tracker";
    void load() noexcept {
        if (store_.load(saved_.me) != contacts::StoreRead::ok) saved_.me = {};
        std::uint8_t text[sizeof(LineText)]{};
        std::size_t n = sizeof text - 1;
        Line l{};
        if (store_.load_blob(own_record, text, n) && read(reinterpret_cast<const char*>(text), l) &&
            take(l, 0, saved_.profile)) {
            saved_.path = l.at(profile_size);
            (void)take(l, profile_size + 1, fence_);
        }
        saved_.profile.radio = saved_.me.settings;
        named();
        std::uint8_t b[noted_size]{};
        n = sizeof b;
        if (!store_.load_blob(told_record, b, n) || n != sizeof b || b[0] != 1) return;
        for (std::size_t i = 0; i < noted_.size(); ++i) {
            const auto* p = b + 1 + i * noted_one;
            std::copy_n(p, noted_[i].who.size(), noted_[i].who.begin());
            for (std::size_t k = 0; k < 4; ++k)
                noted_[i].when |= std::uint32_t{p[noted_[i].who.size() + k]} << 8 * k;
        }
    }
    static constexpr const char* told_record = "told";
    static constexpr std::size_t noted_one = std::tuple_size<contacts::DeviceId>::value + 4,
                                 noted_size = 1 + owners_max * noted_one;
    // After a restart it goes on from there, and nobody misses anything.
    void note_told() noexcept {
        std::array<Noted, owners_max> all{};
        for (std::size_t i = 0; i < owners() && i < all.size(); ++i) {
            const auto& who = saved_.me.book.at(i)->card.id;
            all[i] = {who, telling(who).path.told().when};
        }
        bool same = true;
        for (std::size_t i = 0; i < all.size(); ++i)
            same = same && all[i].who == noted_[i].who && all[i].when == noted_[i].when;
        if (same) return;
        std::uint8_t b[noted_size]{1};
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto* p = b + 1 + i * noted_one;
            std::copy_n(all[i].who.begin(), all[i].who.size(), p);
            for (std::size_t k = 0; k < 4; ++k)
                p[all[i].who.size() + k] = static_cast<std::uint8_t>(all[i].when >> 8 * k);
        }
        if (store_.save_blob(told_record, b, sizeof b)) noted_ = all;
    }
    void keep() noexcept {
        dirty_ = false;
        auto l = line(Kind::set);
        put(l, saved_.profile);
        (void)l.add(saved_.path);
        put(l, fence_);
        LineText text{};
        const bool ok = write(l, text) &&
                        store_.save_blob(own_record, reinterpret_cast<const std::uint8_t*>(text),
                                         std::strlen(text)) &&
                        store_.save(saved_.me);
        if (!ok) later();
    }
    void later() noexcept {
        dirty_ = true;
        save_at_ = now_ + 2000;
    }
    void named() noexcept {
        if (saved_.me.name.empty() && saved_.me.has_identity) {
            char name[contacts::name_max + 1];
            (void)std::snprintf(name, sizeof name, "T1000-E %02X%02X", saved_.me.id[14],
                                saved_.me.id[15]);
            (void)saved_.me.name.assign(name);
        }
    }
    void begin() noexcept {
        auto& me = saved_.me;
        if (!me.has_identity) {
            if (!link_.random(me.id.data(), me.id.size())) return;
            me.has_identity = true;
            named();
        }
        if (!saved_.path) {
            std::uint32_t n = 0;
            if (!link_.random(reinterpret_cast<std::uint8_t*>(&n), sizeof n)) return;
            saved_.path = (n & places::PathNote::id_max) | 1u;
        }
        me.bluetooth = me.lora = me.setup_done = true;
        begun_ = true;
        if (!owners()) open_pairing(now_, pairing_new_ms);
        apply();
        keep();
        (void)link_.start();
    }
    void open_pairing(std::uint64_t now, std::uint64_t for_ms) noexcept {
        pairing_until_ = now + for_ms;
    }

    // ---- keys and radios ---------------------------------------------------------------------
    // They are made once, before anything is told: about a second on this chip.
    void keys() noexcept {
        if (keys_ready_ || !begun_) return;
        mesh::x25519::Key k{};
        if (!store_.load_secret(k) || mesh::x25519::is_zero(k)) {
            if (!link_.random(k.data(), k.size())) return;
            k = mesh::x25519::private_key(k);
            if (!store_.save_secret(k)) return;
        }
        key_ = mesh::x25519::private_key(k);
        pub_ = mesh::x25519::public_key(key_);
        keys_ready_ = contacts::self::core_identity(key_, core_pub_, core_prv_);
        if (up_) publish();
    }
    void publish() noexcept {
        (void)link_.publish(
            contacts::self::card(saved_.me, contacts::Model::t1000e, firmware_,
                                 keys_ready_ ? core_pub_ : mesh::ed25519::PublicKey{}));
    }
    void trust() noexcept {
        std::array<contacts::Address, owners_max> all{};
        std::size_t n = 0;
        for (std::size_t i = 0; i < owners() && n < all.size(); ++i)
            all[n++] = saved_.me.book.at(i)->address;
        (void)link_.trust(all.data(), n);
    }
    // The settings go into the record that the radios are started from.
    void apply() noexcept {
        auto& me = saved_.me;
        me.settings = saved_.profile.radio;
        me.relay = saved_.profile.relay;
        me.meshcore = saved_.profile.meshcore;
        again_ = true;
        if (up_) {
            publish();
            trust();
        }
    }
    void radios() noexcept {
        if (!keys_ready_) return;
        const auto& me = saved_.me;
        const bool core = me.meshcore && me.settings.meshcore.set(),
                   mt = !me.meshcore && me.settings.meshtastic.set();
        if (again_) {
            again_ = false;
            node_.stop();
            core_.stop();
            starts_.forgive();
        }
        napping_ = naps();
        if (napping_ && radio_on()) {
            node_.stop();
            core_.stop();
        }
        if ((core || mt) && !napping_ && !radio_on() && owners() && starts_.may(now_)) {
            const bool ok =
                mt ? node_.start(
                         contacts::self::node_config(me, contacts::Model::t1000e, &key_, &pub_),
                         now_)
                   : core_.start(contacts::self::core_config(me, core_pub_, core_prv_), now_);
            starts_.started(ok, now_);
            if (ok && mt) contacts::self::restore_peers(store_, node_);
            if (ok && mt) epoch_ = node_.key_epoch();
            if (ok && core)
                for (std::size_t i = 0; i < owners(); ++i)
                    if (const auto& c = me.book.at(i)->card; c.has_meshcore_key())
                        (void)core_.add_peer(c.meshcore_key, c.name.view());
            if (ok && core && utc()) core_.set_time(utc());
        }
        if (node_.running()) {
            node_.service(now_);
            mesh::Node::Event e{};
            while (node_.poll(e))
                heard(e);
            if (!node_.running()) starts_.stopped(now_);
            if (node_.key_epoch() != epoch_) {
                epoch_ = node_.key_epoch();
                std::uint8_t buf[contacts::records::mesh_peers_max];
                const auto n = contacts::self::peers_record(node_, buf);
                (void)store_.save_blob(contacts::records::mesh_peers, buf, n);
            }
        }
        if (core_.running()) {
            core_.service(now_);
            mesh::CoreNode::Event e{};
            while (core_.poll(e))
                heard(e);
            if (!core_.running()) starts_.stopped(now_);
        }
    }

    // Its receiver costs more than everything else while it lies still. So it says
    // a word every half hour, listens for a while, and is deaf in between; whoever
    // is near reaches it over Bluetooth all the time.
    bool naps() noexcept {
        const bool still = moved_at_ && now_ - moved_at_ >= nap_after_ms;
        if (!saved_.profile.saver || !still || charging_ || chased(now_) || !owners()) {
            hello_at_ = now_ + nap_ms;
            listen_until_ = now_ + listen_ms;
            return false;
        }
        if (now_ >= hello_at_) {
            hello_at_ = now_ + nap_ms;
            listen_until_ = now_ + listen_ms;
            for (std::size_t i = 0; i < owners(); ++i)
                telling(saved_.me.book.at(i)->card.id).hello = true;
        }
        bool busy = reply_ || reply_token_ || next_at_ || mover_.busy();
        busy = busy || alarming(now_) || wanted_at_;
        for (const auto& t : tellings_)
            busy = busy || t.size || (t.path.behind() && !t.path.silent());
        return !busy && now_ >= listen_until_;
    }

    // ---- what arrives ----------------------------------------------------------------------
    void handle(const contacts::Event& e) noexcept {
        using K = contacts::EventKind;
        auto& book = saved_.me.book;
        switch (e.kind) {
            case K::started:
                up_ = true;
                discovering_ = false;
                publish();
                trust();
                break;
            case K::code:
                // It cannot show the code. That somebody has just switched it on new
                // or holds its button is what stands for it.
                (void)link_.confirm(e.peer, pairing(now_) && owners() < owners_max);
                break;
            case K::paired:
                if (!pairing(now_)) break;
                if (owners() >= owners_max && !book.find(e.card.id)) break;
                if (const bool first = !owners(), known = book.find(e.card.id) != nullptr;
                    book.put(e.peer, e.card) != contacts::ContactBook::Put::invalid) {
                    if (first) adopt(e.card);
                    if (!first && !known) newcomer_ = e.card.id;
                    pairing_until_ = 0;
                    apply();
                    keep();
                    sound_ = Sound::paired;
                }
                break;
            case K::received:
                if (auto* c = book.find(e.peer)) {
                    if (!c->card.has_meshcore_key() &&
                        e.frame.meshcore_key != mesh::ed25519::PublicKey{}) {
                        c->card.meshcore_key = e.frame.meshcore_key;
                        if (core_.running())
                            (void)core_.add_peer(c->card.meshcore_key, c->card.name.view());
                        later();
                    }
                    said(c->card.id, e.frame.text.chars.data(), true);
                }
                break;
            case K::delivered:
            case K::not_delivered:
                in_flight_ = 0;
                sent(e.value, e.kind == K::delivered);
                break;
            case K::start_failed:
            case K::found:
            case K::pair_failed:
                break;
        }
    }
    // Only what was sealed for it alone counts.
    void heard(const mesh::Node::Event& e) noexcept {
        heard(e, e.pki, saved_.me.book.find_node(e.from));
    }
    void heard(const mesh::CoreNode::Event& e) noexcept {
        heard(e, true, saved_.me.book.find_meshcore(e.from));
    }
    template <class Event>
    void heard(const Event& e, bool sealed, const contacts::Contact* from) noexcept {
        using K = decltype(e.kind);
        if (from) telling(from->card.id).path.reached(now_);
        if (e.kind == K::text) {
            if (sealed && from) said(from->card.id, e.text.chars.data(), false);
        } else if (e.kind == K::delivered || e.kind == K::failed) {
            sent(e.token, e.kind == K::delivered);
        }
    }
    // The first owner's settings are its own: then both hear each other.
    void adopt(const contacts::Card& c) noexcept {
        saved_.profile.radio = c.settings;
        saved_.profile.meshcore = !c.settings.meshtastic.set() && c.settings.meshcore.set();
    }
    void said(const contacts::DeviceId& who, const char* text, bool near) noexcept {
        listen_until_ = now_ + listen_ms;
        telling(who).path.reached(now_);
        places::PathAsk ask{};
        if (places::read_path_ask(text, ask)) {
            auto& t = telling(who);
            // Without a moment they get the route it is on.
            auto from = ask.id == saved_.path || !ask.id ? ask.since : 0;
            const bool fresh = !from;
            if (fresh && log_.size()) from = log_[log_.begin_of(log_.size() - 1)].when - 1;
            t.path.asked({saved_.path, from}, fresh);
            t.asked = !near;
            return;
        }
        Line l{};
        if (read(text, l)) ordered(who, l, near);
    }
    void ordered(const contacts::DeviceId& who, const Line& l, bool near) noexcept {
        Profile p{};
        bool ok = true;
        if (near) telling(who).near = true;  // that is how they hear it, too
        switch (l.kind) {
            case Kind::look:
                if (l.at(0)) set_time(l.at(0), now_, false);
                // That is a question for where it is now, too.
                if (!known(now_) || now_ - fix_at_ > record_ms) wanted_at_ = now_ ? now_ : 1;
                telling(who).path.urge(now_);
                telling(who).asked = !near;
                return reply(who, state(), near);
            case Kind::set:
                if (!take(l, 0, p)) return reply(who, no(l.kind), near);
                if (l.at(profile_size)) set_time(l.at(profile_size), now_, false);
                // Their device greets every tracker with settings for a new one. What an
                // owner before them chose stays (v0.1.266).
                if (who == newcomer_) {
                    newcomer_ = {};
                    p = saved_.profile;
                }
                if (p != saved_.profile) {
                    // The answer goes out first, on the radio as it is.
                    next_ = p;
                    next_at_ = now_ + (near ? 1500 : 12000);
                }
                {
                    auto s = state();
                    auto shown = saved_.profile;
                    if (next_at_) shown = next_;
                    Line out = line(Kind::state);
                    State st{};
                    if (take(s, st)) {
                        st.profile = shown;
                        out = line(st);
                    }
                    return reply(who, out, near);
                }
            case Kind::name: {
                char name[contacts::name_max + 1];
                ok = take(l, 0, name) && saved_.me.name.assign(name);
                if (!ok) break;
                apply();
                later();
                return reply(who, state(), near);
            }
            case Kind::list:
                return reply(who, list(l.at(0)), near);
            case Kind::give:
                ok = near && give(who, l);
                if (ok) {
                    auto g = line(Kind::giving);
                    (void)g.add(l.at(0));
                    return reply(who, g, near);
                }
                break;
            case Kind::fence: {
                Fence f{};
                ok = take(l, 0, f);
                // Without a place: around where it is itself.
                if (ok && f.radius && !f.at.valid()) f.at = here_.at;
                ok = ok && (!f.radius || f.at.valid());
                if (!ok) break;
                fence_ = f;
                later();
                return reply(who, state(), near);
            }
            case Kind::seen:
                if (helping(now_)) sound_ = Sound::seen;
                help_until_ = 0;
                break;
            case Kind::call:
                call_until_ = now_ + call_ms;
                sound_ = Sound::call;
                break;
            case Kind::alarm:
                // Somebody looks for it: it rings, and is followed closely.
                if (const auto s = std::min(l.at(0), alarm_max_s)) {
                    if (!alarming(now_)) sound_ = Sound::alarm;
                    alarm_until_ = now_ + s * 1000ull;
                    chase(now_);
                } else {
                    if (alarming(now_)) sound_ = Sound::quiet;
                    alarm_until_ = 0;
                }
                return reply(who, state(), near);
            case Kind::clear:
                // Only all of it: the places are one row.
                ok = log_.clear();
                thin_.restart();
                break;
            case Kind::leave:
                leave(who);
                return;
            default:
                ok = false;
        }
        auto done = line(ok ? Kind::done : Kind::sorry);
        (void)done.add(static_cast<std::uint32_t>(l.kind));
        reply(who, done, near);
    }
    static Line no(Kind kind) noexcept {
        auto l = line(Kind::sorry);
        (void)l.add(static_cast<std::uint32_t>(kind));
        return l;
    }
    void leave(const contacts::DeviceId& who) noexcept {
        auto& book = saved_.me.book;
        if (const auto i = book.index_of(who)) {
            (void)link_.forget(book.at(*i)->address);
            (void)book.remove(*i);
            for (auto& t : tellings_)
                if (t.who == who) t = {};
            apply();
            keep();
        }
    }
    Line state() const noexcept {
        State s{};
        s.profile = saved_.profile;
        s.level = level_;
        s.charging = charging_;
        s.moving = moved_at_ && now_ - moved_at_ < rest_ms;
        s.fix_age_s = fix_at_ ? static_cast<std::uint32_t>((now_ - fix_at_) / 1000) + 1 : 0;
        s.satellites = satellites_;
        routes_of(log_, [&](const Route&, std::size_t, std::size_t) noexcept {
            ++s.routes;
            return s.routes < 999;
        });
        s.used = log_.room() ? static_cast<std::uint32_t>(log_.size() * 100 / log_.room()) : 0;
        s.patch = firmware_.patch;
        s.outside = watch_.outside();
        s.rings = alarming(now_);
        s.warm = warm_;
        s.hours = watch_.hours();
        s.fence = fence_;
        s.name = saved_.me.name;
        return line(s);
    }
    Line list(std::uint32_t from) const noexcept {
        Routes r{};
        r.from = from;
        routes_of(log_, [&](const Route& one, std::size_t, std::size_t) noexcept {
            if (r.all++ >= from && r.size < Routes::most) r.at[r.size++] = one;
            return r.all < 999;
        });
        return line(r);
    }

    // ---- what goes out -------------------------------------------------------------------------
    // One answer at a time and for each owner the path; the newest answer counts.
    void reply(const contacts::DeviceId& who, const Line& l, bool near) noexcept {
        reply_to_ = who;
        reply_near_ = near;
        reply_ = write(l, reply_text_);
        reply_until_ = now_ + 60000;
        // Whoever asked over Bluetooth closes the connection now. An answer in that
        // moment would go down with it.
        reply_next_ = near ? now_ + 800 : now_;
        reply_token_ = reply_tries_ = 0;
    }
    std::uint32_t fresh_token() noexcept {
        token_ = token_ >= contacts::Shares::last_token || token_ < contacts::Shares::first_token
                     ? contacts::Shares::first_token
                     : token_ + 1;
        return token_;
    }
    bool lora_reaches(const contacts::Contact& c) const noexcept {
        return core_.running() ? c.card.has_meshcore_key() : node_.running() && c.card.node;
    }
    bool carry(const contacts::Contact& c, const char* text, std::uint32_t token,
               bool near) noexcept {
        std::uint32_t id = 0;
        if (near) {
            contacts::Frame f{};
            if (in_flight_ || !up_ || !f.text.assign(text) ||
                !link_.random(reinterpret_cast<std::uint8_t*>(&f.id), sizeof f.id) || !f.id)
                return false;
            f.sender = saved_.me.settings;
            f.meshcore_key = core_pub_;
            if (!link_.send(c.address, f, token)) return false;
            in_flight_ = token;
            return true;
        }
        if (!lora_reaches(c)) return false;
        if (core_.running()) return core_.send_text(c.card.meshcore_key, text, token);
        if (!link_.random(reinterpret_cast<std::uint8_t*>(&id), sizeof id)) return false;
        return node_.pki() && node_.send_text(c.card.node, text, id | 1u, token);
    }
    void tell() noexcept {
        if (reply_) {
            const auto* c = saved_.me.book.find(reply_to_);
            if (!c || now_ >= reply_until_) {
                reply_ = false;
            } else if (now_ >= reply_next_) {
                const auto token = fresh_token();
                reply_ = !carry(*c, reply_text_, token, reply_near_);
                if (reply_)
                    reply_next_ = now_ + 300;
                else
                    reply_token_ = token;
            }
            return;
        }
        for (std::size_t i = 0; i < owners(); ++i)
            if (const auto& c = *saved_.me.book.at(i); tell_news(c, telling(c.card.id))) return;
        const bool tracks = saved_.profile.track || chased(now_);
        if (!tracks || !saved_.path || mover_.busy() || napping_) return;
        const contacts::MyPlaces nowhere{};  // a tracker has no home to hide
        for (std::size_t i = 0; i < owners(); ++i) {
            const auto& c = *saved_.me.book.at(i);
            auto& t = telling(c.card.id);
            // Told to send nothing by itself: over Bluetooth alone, where they get all
            // of it. Who asks by LoRa where it is gets one line.
            const bool quiet = !saved_.profile.sends() && !chased(now_);
            const bool near = !lora_reaches(c) || (quiet ? !t.asked : t.near);
            // The place before what they lack is there, too: it says how they go on.
            const auto lacks = log_.behind(t.path.told().when);
            const LogTrail trail{log_, lacks ? lacks - 1 : 0, known(now_) ? &here_ : nullptr};
            char text[places::PathNote::line_max + 1];
            if (!t.path.next(trail, nowhere, now_, every_ms(), level_, text)) continue;
            const auto token = fresh_token();
            if (carry(c, text, token, near)) {
                t.path.sent(now_);
                t.token = token;
                t.asked = false;
                t.path_near = near;
            } else {
                t.path.not_now(now_);
            }
        }
    }
    std::uint64_t every_ms() const noexcept {
        const auto s = saved_.profile.every_s;
        // Who is near gets what is new as often as from any other tracker.
        return (chased(now_) ? chase_s : s == Profile::never ? Profile{}.every_s : s) * 1000ull;
    }
    void chase(std::uint64_t now) noexcept { chase_until_ = now + chase_ms; }

    // ---- what cannot wait --------------------------------------------------------------------
    void news(What what, std::uint64_t now, std::uint32_t value = 0) noexcept {
        News n{0, what, value, utc(), here_.at, here_.at.valid()};
        if (!link_.random(reinterpret_cast<std::uint8_t*>(&n.number), sizeof n.number)) return;
        n.number = (n.number & 0xffffff) | 1u;
        // The same cry for help, however often it goes out.
        if (what == What::help) n.number = help_number_ = help_number_ ? help_number_ : n.number;
        for (std::size_t i = 0; i < owners(); ++i) {
            auto& t = telling(saved_.me.book.at(i)->card.id);
            // The newest word about a thing takes the place of an older one.
            const auto about = [](What w) noexcept { return w == What::back ? What::left : w; };
            for (std::size_t k = 0; k < t.size;)
                if (about(t.news[k].what) == about(what))
                    drop(t, k);
                else
                    ++k;
            if (t.size == t.news.size()) drop(t, t.news[0].what == What::help ? 1 : 0);
            // Help goes before everything.
            std::size_t to = t.size++;
            for (; to && what == What::help; --to)
                t.news[to] = t.news[to - 1];
            t.news[to] = n;
            t.next = t.tries = 0;
            t.since = now;
        }
    }
    static void drop(Telling& t, std::size_t k) noexcept {
        if (!k) t.news_token = 0;
        for (--t.size; k < t.size; ++k)
            t.news[k] = t.news[k + 1];
    }
    // True: something went out now.
    bool tell_news(const contacts::Contact& c, Telling& t) noexcept {
        if (t.size && now_ - t.since > news_ms) drop(t, 0);
        if ((!t.size && !t.hello) || now_ < t.next) return false;
        const bool lora = lora_reaches(c);
        LineText text{};
        if (!t.size) {
            // Heard or not: the next one comes in half an hour.
            t.hello = false;
            return lora && write(state(), text) && carry(c, text, fresh_token(), false);
        }
        if (!radio_on() && !up_) return false;
        // Every try takes the other way than the one before.
        t.news_near = !lora || (t.tries ? !t.news_near : t.near);
        const auto token = fresh_token();
        const bool gone = write(line(t.news[0]), text) && carry(c, text, token, t.news_near);
        t.news_token = gone ? token : 0;
        t.next = now_ + (gone ? 45000 : 1500);
        return gone;
    }
    void news_sent(Telling& t, bool ok) noexcept {
        t.news_token = 0;
        if (!t.size) return;
        if (!ok) {
            // The other way at once, then with growing pauses.
            constexpr std::uint32_t pauses[] = {0, 5, 10, 60, 60, 300, 300, 900};
            const auto n = ++t.tries;
            const auto s = pauses[n < std::size(pauses) ? n : std::size(pauses) - 1];
            t.next = now_ + (t.news[0].what == What::help && s > 60 ? 60 : s) * 1000ull + 500;
            return;
        }
        const auto what = t.news[0].what;
        t.near = t.news_near;  // that is the way that reaches them
        drop(t, 0);
        t.tries = 0;
        t.next = 0;
        if (what == What::help || what == What::here) sound_ = Sound::told;
    }
    // Its button while it rings: somebody has it in their hand.
    bool found(std::uint64_t now) noexcept {
        if (!alarming(now)) return false;
        alarm_until_ = 0;
        sound_ = Sound::quiet;
        news(What::found, now);
        return true;
    }
    Telling& telling(const contacts::DeviceId& who) noexcept {
        Telling* to = &tellings_[0];
        for (auto& t : tellings_) {
            if (t.who == who) return t;
            if (!saved_.me.book.find(t.who)) to = &t;
        }
        *to = {};
        to->who = who;
        // They have what was noted. A new owner begins with what comes now; older
        // routes are there to be fetched.
        std::uint32_t from = log_.size() ? log_[log_.size() - 1].when : 0;
        bool fresh = true;
        for (const auto& n : noted_)
            if (n.who == who) {
                from = n.when;
                fresh = !from;
            }
        to->path.begin_all(saved_.path, from, fresh);
        return *to;
    }
    void sent(std::uint32_t token, bool ok) noexcept {
        // An answer that did not arrive: over Bluetooth once more, then the other way.
        if (token && token == reply_token_) {
            reply_token_ = 0;
            const auto* c = saved_.me.book.find(reply_to_);
            if (ok || !c || reply_ || ++reply_tries_ > 2) return;
            if (!reply_near_ || reply_tries_ > 1) reply_near_ = !reply_near_ || !lora_reaches(*c);
            reply_ = true;
            reply_next_ = now_ + 500;
            reply_until_ = now_ + 60000;
            return;
        }
        for (auto& t : tellings_)
            if (token && t.news_token == token) {
                news_sent(t, ok);
            } else if (token && t.token == token) {
                t.token = 0;
                t.path.answered(ok, now_, ok ? t.path_near : t.near);
                // LoRa first, which reaches farther. When nobody hears it, they may
                // be near with their LoRa off.
                if (!ok) t.near = !t.near;
            }
    }

    // ---- the way -------------------------------------------------------------------------
    std::uint32_t utc() const noexcept {
        return utc_ ? utc_ + static_cast<std::uint32_t>((now_ - utc_at_) / 1000) : 0;
    }
    // From satellites, or from an owner while they have not said anything yet.
    void set_time(std::uint32_t utc, std::uint64_t now, bool sure = true) noexcept {
        if (utc <= places::path_text::epoch || (!sure && utc_)) return;
        utc_ = utc;
        utc_at_ = now;
    }
    void remember(std::uint64_t before, std::uint64_t now) noexcept {
        const auto n = log_.size();
        // The times of its places only ever go up.
        if (n && here_.when <= log_[n - 1].when) return;
        const bool begins =
            !n || here_.when - log_[n - 1].when > new_route_ms / 1000 || !kept_here_;
        if (begins || (before && now - before > new_route_ms)) thin_.restart();
        if (begins && n) {
            // Where it lay all the time is no new route.
            const auto far = places::metres(log_[n - 1].at, here_.at);
            if (far < least_m) return;
        }
        if (const auto s = thin_.take(here_)) keep_step(*s, begins);
        settled_ = false;
        kept_here_ = true;
    }
    static constexpr float least_m = 40;
    void keep_step(const contacts::PathStep& s, bool begins) noexcept {
        const auto n = log_.size();
        if (n && s.when <= log_[n - 1].when) return;
        const bool gap =
            n && s.when - log_[n - 1].when > 300 && places::metres(log_[n - 1].at, s.at) > 200;
        (void)log_.add({s.at, s.when,
                        static_cast<std::uint8_t>((begins ? PlaceLog::begins : 0) |
                                                  (gap || begins ? PlaceLog::broken : 0))});
    }
    // It rests, or no satellites are heard any more: the last place is kept.
    void settle() noexcept {
        if (settled_ || !fix_at_) return;
        const bool rests = moved_at_ && now_ - moved_at_ >= rest_ms;
        if (!rests && now_ - fix_at_ < rest_ms) return;
        settled_ = true;
        if (const auto s = thin_.settle())
            if (!log_.size() || places::metres(log_[log_.size() - 1].at, s->at) > 15)
                keep_step(*s, false);
    }

    // ---- settings that wait, and files
    // -------------------------------------------------------------
    void files() noexcept {
        if (next_at_ && now_ >= next_at_) {
            next_at_ = 0;
            saved_.profile = next_;
            apply();
            keep();
        }
        const bool was = mover_.busy();
        if (!was) return;
        mover_.service(now_, !reply_ && !in_flight_);
        if (share_.take(now_)) {
            share_.work(file_);
            share_.done();
        }
        const auto& r = mover_.report();
        if (!mover_.busy() || (r.given && now_ - r.moved > gone_ms)) {
            mover_.stop();
            link_.end_lanes();
        }
    }
    bool give(const contacts::DeviceId& who, const Line& l) noexcept {
        const auto* c = saved_.me.book.find(who);
        char name[places::Way::name_max + 1];
        if (!c || !take(l, 1, name) || !file_.choose(l.at(0), name)) return false;
        mover_.stop();
        link_.end_lanes();
        auto* lanes = link_.lanes(c->address, true);
        if (!lanes) return false;
        shelf_ = {};
        base::copy_text(shelf_.at[0].path, "MESHABLE/ROUTES/ROUTE.gpx");
        base::copy_text(shelf_.at[0].as, name);
        shelf_.at[0].bytes = file_.bytes();
        shelf_.size = 1;
        mover_.give(shelf_, *lanes);
        return true;
    }

    Link& link_;
    contacts::Store& store_;
    mesh::Node& node_;
    mesh::CoreNode& core_;
    contacts::Version firmware_;
    Record saved_{};
    PlaceLog log_{};
    Thinner thin_{};
    RouteFiles file_{log_};
    map::Share share_{};
    map::Mover mover_{};
    map::Shelf shelf_{};
    contacts::RadioStarts starts_{};
    std::array<Telling, owners_max> tellings_{};

    mesh::x25519::Key key_{}, pub_{};
    mesh::ed25519::PublicKey core_pub_{};
    mesh::ed25519::PrivateKey core_prv_{};

    std::uint64_t now_{}, fix_at_{}, moved_at_{}, look_at_{}, utc_at_{}, save_at_{}, next_at_{},
        pairing_until_{}, call_until_{}, reply_until_{}, reply_next_{}, help_until_{}, help_next_{},
        looks_since_{}, head_ms_{head_most_ms}, chase_until_{}, bye_until_{}, hello_at_{},
        listen_until_{}, alarm_until_{}, wanted_at_{}, note_at_{note_ms};
    std::array<Noted, owners_max> noted_{};
    Watch watch_{};
    Fence fence_{};
    contacts::PathStep here_{};
    places::Point anchor_{};
    Profile next_{};
    contacts::DeviceId reply_to_{}, newcomer_{};
    LineText reply_text_{};
    std::uint32_t utc_{}, level_{}, warm_{}, help_number_{}, satellites_{}, token_{}, in_flight_{},
        epoch_{}, reply_token_{}, reply_tries_{};
    Sound sound_{};
    bool begun_{}, up_{}, discovering_{}, keys_ready_{}, again_{}, dirty_{}, charging_{}, reply_{},
        reply_near_{}, settled_{true}, kept_here_{}, napping_{}, looks_{};
};

}  // namespace meshable::tracker
