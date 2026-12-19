#pragma once
// Bluetooth contacts: pair two Meshable devices side by side, keep each
// other as contacts with their radio settings, and send messages.
//
// Board-independent UI and policy. The host supplies a Link (Bluetooth),
// a Store (persistent record), key events and a 13 x 40 character screen.
// One owner task calls service(), input() and draw(); nothing here blocks.
#include "chat.hpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace meshable::contacts {

enum class Key : std::uint8_t { up, down, select, back, erase, character };

// How the host's own controls are named on screen.
struct KeyLabels {
    const char* move;
    const char* select;
    const char* back;
    const char* send;
    const char* older;  // scrolls the conversation back
};
inline constexpr KeyLabels pager_keys{"Wheel", "Enter", "ALT", "Enter", "Wheel up"};
inline constexpr KeyLabels deck_keys{"Trackball", "Click", "Left", "Enter", "Up"};

class App {
public:
    using Row = std::array<char, 41>;
    using Rows = std::array<Row, 13>;
    enum class Power : std::uint8_t { off, starting, on, failed };
    enum class View : std::uint8_t { list, pairing, compare, contact, remove, chat, settings, pick };
    enum class Stage : std::uint8_t {
        idle, waiting_radio, searching, connecting, code, accepted, done, failed, not_found };

    // Timing policy (milliseconds).
    static constexpr std::uint64_t search_ms = 180000, connect_ms = 25000, accept_ms = 35000,
                                   settle_ms = 1500, fallback_ms = 8000, send_guard_ms = 30000,
                                   notice_ms = 6000;

    App(Link& link, Store& store, Model model, Version firmware, KeyLabels keys) noexcept
        : link_(link), store_(store), model_(model), firmware_(firmware), keys_(keys) {}
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // An optional last list item that hands control back to the host.
    void set_extra(const char* label) noexcept { extra_ = label; }
    bool take_extra() noexcept {
        const bool requested = extra_requested_;
        extra_requested_ = false;
        return requested;
    }

    bool active() const noexcept { return active_; }
    void show() noexcept { active_ = true; }
    void hide() noexcept {
        if (stage_ != Stage::idle) end_pairing();
        view_ = View::list;
        active_ = false;
    }
    View view() const noexcept { return view_; }
    Stage stage() const noexcept { return stage_; }
    Power power() const noexcept { return power_; }
    std::size_t unread() const noexcept { return chat_.unread(); }
    std::uint32_t arrivals() const noexcept { return arrivals_; }
    // Changes whenever something needs the user's eyes: a new message or a
    // pairing code to compare. Hosts light a dark screen when it changes.
    std::uint32_t attention() const noexcept { return arrivals_ + codes_; }
    const Saved& state() const noexcept { return saved_; }
    const Chat& chat() const noexcept { return chat_; }
    const Address& self_address() const noexcept { return self_; }
    std::uint32_t code() const noexcept { return code_; }

    // Short status for a device header, e.g. "BT ON" or "BT 2 NEW".
    void badge(char* out, std::size_t size) const noexcept {
        if (!size) return;
        const auto n = unread();
        if (power_ == Power::failed)
            fit(out, size, "BT ERROR");
        else if (power_ == Power::off)
            fit(out, size, "BT OFF");
        else if (n)
            fit(out, size, "BT %u NEW", static_cast<unsigned>(n > 99 ? 99 : n));
        else if (stage_ != Stage::idle)
            fit(out, size, "BT PAIRING");
        else
            fit(out, size, power_ == Power::on ? "BT ON" : "BT ...");
    }

    Match match(const Contact& c, Network n) const noexcept {
        if (n == Network::bluetooth) return Match::same;
        if (c.heard_on(n)) return Match::heard;
        return n == Network::meshtastic
                   ? compare(saved_.settings.meshtastic, c.card.settings.meshtastic)
                   : compare(saved_.settings.meshcore, c.card.settings.meshcore);
    }
    bool any_mismatch(const Contact& c) const noexcept {
        return mismatch(match(c, Network::meshtastic)) || mismatch(match(c, Network::meshcore));
    }
    bool can_adopt(const Contact& c) const noexcept {
        return adoptable(match(c, Network::meshtastic)) || adoptable(match(c, Network::meshcore));
    }

    // Copies the contact's settings for each network where that is possible.
    bool adopt(const DeviceId& id) noexcept {
        const auto* c = saved_.book.find(id);
        if (!c || !can_adopt(*c)) return false;
        auto next = saved_.settings;
        const bool mt = adoptable(match(*c, Network::meshtastic));
        const bool mc = adoptable(match(*c, Network::meshcore));
        if (mt) next.meshtastic = c->card.settings.meshtastic;
        if (mc) next.meshcore = c->card.settings.meshcore;
        return apply_settings(next);
    }

    // For network adapters: a message from this contact arrived on `n`,
    // which proves the two devices can hear each other there.
    bool heard(const DeviceId& id, Network n) noexcept {
        auto idx = saved_.book.index_of(id);
        if (!idx || n == Network::bluetooth) return false;
        auto& c = *saved_.book.at(*idx);
        const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(n));
        if (c.heard & bit) return true;
        c.heard |= bit;
        persist();
        return true;
    }

    // Call on every loop, screen on or off.
    void service(std::uint64_t now) noexcept {
        now_ = now;
        if (!begun_) begin();
        Event e{};
        for (unsigned i = 0; i < 8 && link_.poll(e); ++i) handle(e);
        pairing_timers();
        if (in_flight_ && now_ - in_flight_since_ >= send_guard_ms) {
            chat_.not_delivered(in_flight_, Failure::timeout, now_);
            in_flight_ = 0;
        }
        if (power_ == Power::on && !in_flight_) send_next();
        if (view_ == View::chat && active_) chat_.read(selected_);
    }

    void input(Key key, char c, std::uint64_t now) noexcept {
        now_ = now;
        const char lower = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        switch (view_) {
            case View::list: list_input(key, lower); break;
            case View::pairing: pairing_input(key, lower); break;
            case View::compare: compare_input(key, lower); break;
            case View::contact: contact_input(key); break;
            case View::remove: remove_input(key, lower); break;
            case View::chat: chat_input(key, c); break;
            case View::settings: settings_input(key); break;
            case View::pick: pick_input(key); break;
        }
    }

    void draw(Rows& rows) const noexcept {
        for (auto& r : rows) r.fill(0);
        switch (view_) {
            case View::list: draw_list(rows); break;
            case View::pairing: draw_pairing(rows); break;
            case View::compare: draw_compare(rows); break;
            case View::contact: draw_contact(rows); break;
            case View::remove: draw_remove(rows); break;
            case View::chat: draw_chat(rows); break;
            case View::settings: draw_settings(rows); break;
            case View::pick: draw_pick(rows); break;
        }
    }

    // Test and adapter visibility.
    const DeviceId& selected() const noexcept { return selected_; }
    std::size_t cursor() const noexcept { return cursor_; }
    const MessageText& draft() const noexcept { return draft_; }
    bool storage_ok() const noexcept { return store_ok_; }

private:
    struct Candidate {
        Address address{};
        Name name{};
    };
    enum class Item : std::uint8_t { contact, pair, settings, power, extra };

    // ---- lifecycle ---------------------------------------------------------
    void begin() noexcept {
        begun_ = true;
        Saved loaded{};
        switch (store_.load(loaded)) {
            case StoreRead::ok: saved_ = loaded; break;
            case StoreRead::empty: break;
            case StoreRead::corrupt: note("Saved contacts were damaged; not loaded.", View::list); break;
            case StoreRead::error:
                store_ok_ = false;
                note("Device storage unavailable.", View::list);
                break;
        }
        if (saved_.bluetooth) power_on();
    }

    void power_on() noexcept {
        if (power_ == Power::on || power_ == Power::starting) return;
        power_ = link_.start() ? Power::starting : Power::failed;
        if (power_ == Power::failed) note("Bluetooth could not start.", View::list);
    }
    void power_off() noexcept {
        if (stage_ != Stage::idle) end_pairing();
        if (in_flight_) {
            chat_.not_delivered(in_flight_, Failure::link_lost, now_);
            in_flight_ = 0;
        }
        link_.stop();
        power_ = Power::off;
    }
    void set_bluetooth(bool on) noexcept {
        if (saved_.bluetooth != on) {
            saved_.bluetooth = on;
            persist();
        }
        if (on)
            power_on();
        else
            power_off();
    }

    void persist() noexcept {
        if (!store_ok_) return;
        if (!store_.save(saved_)) note("Could not save contacts.", View::list);
    }
    // A short message shown on one screen for a few seconds.
    void note(const char* text) noexcept { note(text, view_); }
    void note(const char* text, View where) noexcept {
        notice_ = text;
        notice_view_ = where;
        notice_until_ = now_ + notice_ms;
    }
    const char* notice() const noexcept {
        return notice_ && notice_view_ == view_ && now_ < notice_until_ ? notice_ : nullptr;
    }

    Card self_card() const noexcept {
        Card c{};
        c.id = saved_.id;
        c.model = model_;
        c.firmware = firmware_;
        c.name = saved_.name;
        c.settings = saved_.settings;
        return c;
    }
    void publish() noexcept {
        if (power_ == Power::on && saved_.has_identity) link_.publish(self_card());
    }
    void trust() noexcept {
        if (power_ != Power::on) return;
        std::array<Address, ContactBook::capacity> peers{};
        for (std::size_t i = 0; i < saved_.book.size(); ++i) peers[i] = saved_.book.at(i)->address;
        link_.trust(peers.data(), saved_.book.size());
    }

    // First start: a random device ID from the running radio's RNG and a
    // readable default name built from the Bluetooth address.
    void ensure_identity() noexcept {
        if (saved_.has_identity) return;
        DeviceId id{};
        if (!link_.random(id.data(), id.size()) || is_zero(id)) {
            note("Could not create a device ID.");
            return;
        }
        char name[name_max + 1];
        fit(name, sizeof name, "%s %02X%02X",
                      model_ == Model::tdeck_plus ? "T-Deck" : model_ == Model::pager ? "Pager" : "Meshable",
                      self_.bytes[1], self_.bytes[0]);
        saved_.id = id;
        saved_.name.assign(name);
        saved_.has_identity = true;
        persist();
    }

    bool apply_settings(const RadioSettings& next) noexcept {
        if (!valid(next)) return false;
        if (next.meshtastic != saved_.settings.meshtastic) saved_.book.forget_heard(Network::meshtastic);
        if (next.meshcore != saved_.settings.meshcore) saved_.book.forget_heard(Network::meshcore);
        if (next == saved_.settings) return true;
        saved_.settings = next;
        persist();
        publish();
        return true;
    }

    // ---- link events -------------------------------------------------------
    void handle(const Event& e) noexcept {
        switch (e.kind) {
            case EventKind::started:
                power_ = Power::on;
                self_ = e.peer;
                ensure_identity();
                publish();
                trust();
                if (stage_ == Stage::waiting_radio) start_search();
                break;
            case EventKind::start_failed:
                power_ = Power::failed;
                if (stage_ != Stage::idle) fail_pairing(Failure::none);
                note("Bluetooth could not start.", View::list);
                break;
            case EventKind::found: found(e); break;
            case EventKind::code:
                if (stage_ == Stage::searching || stage_ == Stage::connecting) {
                    peer_ = e.peer;
                    if (const auto* c = candidate(e.peer)) peer_name_ = c->name;
                    code_ = e.value % 1000000;
                    stage(Stage::code);
                    ++codes_;
                } else {
                    link_.confirm(e.peer, false);  // not ours to answer
                }
                break;
            case EventKind::paired: paired(e); break;
            case EventKind::pair_failed:
                if (stage_ != Stage::idle && stage_ != Stage::done && e.peer == peer_)
                    fail_pairing(e.failure);
                break;
            case EventKind::received: received(e); break;
            case EventKind::delivered:
                if (e.value == in_flight_) in_flight_ = 0;
                chat_.delivered(e.value);
                break;
            case EventKind::not_delivered:
                if (e.value == in_flight_) in_flight_ = 0;
                chat_.not_delivered(e.value, e.failure, now_);
                break;
        }
    }

    void received(const Event& e) noexcept {
        auto* c = saved_.book.find(e.peer);
        if (!c) return;  // the link only accepts trusted peers; never show strangers
        const auto id = c->card.id;
        if (saved_.book.refresh(*c, e.frame.sender)) persist();
        chat_.reachable(id, now_);
        if (chat_.receive(id, e.frame, now_) == Chat::Arrival::added) ++arrivals_;
    }

    void send_next() noexcept {
        const auto* entry = chat_.due(now_);
        if (!entry) return;
        const auto* c = saved_.book.find(entry->peer);
        if (!c) return;
        const auto token = entry->token;
        if (!entry->id) {
            std::uint64_t id = 0;
            if (!link_.random(reinterpret_cast<std::uint8_t*>(&id), sizeof id) || !id ||
                !chat_.assign(token, id)) {
                chat_.not_delivered(token, Failure::busy, now_);
                return;
            }
        }
        Frame f{};
        f.id = entry->id;
        f.text = entry->text;
        f.sender = saved_.settings;
        chat_.attempt(token);
        if (link_.send(c->address, f, token)) {
            in_flight_ = token;
            in_flight_since_ = now_;
        } else {
            chat_.not_delivered(token, Failure::busy, now_);
        }
    }

    // ---- pairing -----------------------------------------------------------
    void stage(Stage s) noexcept {
        stage_ = s;
        stage_since_ = now_;
    }
    const Candidate* candidate(const Address& a) const noexcept {
        for (std::size_t i = 0; i < found_size_; ++i)
            if (found_[i].address == a) return &found_[i];
        return nullptr;
    }

    void begin_pairing() noexcept {
        view_ = View::pairing;
        found_size_ = 0;
        cursor_pair_ = 0;
        peer_ = Address{};
        peer_name_ = Name{};
        failure_ = Failure::none;
        initiated_ = false;
        if (saved_.book.full()) {
            stage(Stage::failed);
            failure_ = Failure::none;
            full_ = true;
            return;
        }
        full_ = false;
        if (power_ == Power::on) {
            start_search();
        } else {
            stage(Stage::waiting_radio);
            set_bluetooth(true);
            if (power_ == Power::failed) stage(Stage::failed);
        }
    }
    void start_search() noexcept {
        if (!saved_.has_identity || !link_.discover(true)) {
            fail_pairing(Failure::none);
            return;
        }
        pair_started_ = now_;
        single_since_ = 0;
        stage(Stage::searching);
    }
    void end_pairing() noexcept {
        if (stage_ == Stage::code) link_.confirm(peer_, false);
        if (stage_ != Stage::waiting_radio) link_.discover(false);
        stage(Stage::idle);
    }
    void fail_pairing(Failure why) noexcept {
        link_.discover(false);
        failure_ = why;
        stage(Stage::failed);
    }
    void connect(const Address& peer) noexcept {
        peer_ = peer;
        if (const auto* c = candidate(peer)) peer_name_ = c->name;
        initiated_ = true;
        if (link_.pair(peer))
            stage(Stage::connecting);
        else
            fail_pairing(Failure::busy);
    }

    void found(const Event& e) noexcept {
        if (stage_ != Stage::searching) return;
        if (!candidate(e.peer)) {
            if (found_size_ == found_.size()) return;
            found_[found_size_++] = Candidate{e.peer, e.name};
            single_since_ = found_size_ == 1 ? now_ : 0;
        }
    }

    void pairing_timers() noexcept {
        switch (stage_) {
            case Stage::searching:
                if (now_ - pair_started_ >= search_ms) {
                    link_.discover(false);
                    stage(Stage::not_found);
                } else if (found_size_ == 1 && single_since_) {
                    // Exactly one other device, alone for a moment: the lower
                    // address connects, so both users only compare the code.
                    // If the other side never does, the higher one takes over.
                    const auto alone = now_ - single_since_;
                    if ((self_ < found_[0].address && alone >= settle_ms) || alone >= fallback_ms)
                        connect(found_[0].address);
                }
                break;
            case Stage::connecting:
                if (now_ - stage_since_ >= connect_ms) fail_pairing(Failure::timeout);
                break;
            case Stage::accepted:
                if (now_ - stage_since_ >= accept_ms) fail_pairing(Failure::timeout);
                break;
            default: break;
        }
    }

    void paired(const Event& e) noexcept {
        if (stage_ == Stage::idle || stage_ == Stage::done) {
            link_.forget(e.peer);  // not a pairing we asked for
            return;
        }
        if (e.card.id == saved_.id || is_zero(e.card.id)) {
            link_.forget(e.peer);
            fail_pairing(Failure::invalid);
            return;
        }
        const auto put = saved_.book.put(e.peer, e.card);
        if (put == ContactBook::Put::full || put == ContactBook::Put::invalid) {
            link_.forget(e.peer);
            full_ = put == ContactBook::Put::full;
            fail_pairing(put == ContactBook::Put::invalid ? Failure::invalid : Failure::none);
            return;
        }
        link_.discover(false);
        persist();
        trust();
        peer_ = e.peer;
        peer_name_ = e.card.name;
        selected_ = e.card.id;
        if (const auto idx = saved_.book.index_of(e.card.id)) cursor_ = *idx;
        stage(Stage::done);
        const auto* c = saved_.book.find(e.card.id);
        if (c && any_mismatch(*c)) {
            from_pairing_ = true;
            view_ = View::compare;
            stage(Stage::idle);
        }
    }

    // ---- list --------------------------------------------------------------
    std::size_t items() const noexcept { return saved_.book.size() + 3 + (extra_ ? 1 : 0); }
    Item item(std::size_t i, std::size_t& contact) const noexcept {
        if (i < saved_.book.size()) {
            contact = i;
            return Item::contact;
        }
        i -= saved_.book.size();
        return i == 0 ? Item::pair : i == 1 ? Item::settings : i == 2 ? Item::power : Item::extra;
    }
    void move(std::size_t& cursor, std::size_t count, bool down) noexcept {
        if (!count) return;
        if (down)
            cursor = cursor + 1 < count ? cursor + 1 : cursor;
        else if (cursor)
            --cursor;
    }

    void list_input(Key key, char c) noexcept {
        if (cursor_ >= items()) cursor_ = items() - 1;
        if (key == Key::up || key == Key::down) {
            move(cursor_, items(), key == Key::down);
            return;
        }
        if (key == Key::back) {
            hide();
            return;
        }
        if (key == Key::character) {
            if (c == 'p') begin_pairing();
            return;
        }
        if (key != Key::select) return;
        std::size_t index = 0;
        switch (item(cursor_, index)) {
            case Item::contact:
                selected_ = saved_.book.at(index)->card.id;
                view_ = View::contact;
                action_ = 0;
                break;
            case Item::pair: begin_pairing(); break;
            case Item::settings:
                view_ = View::settings;
                setting_ = 0;
                break;
            case Item::power: set_bluetooth(power_ == Power::off || power_ == Power::failed); break;
            case Item::extra:
                extra_requested_ = true;
                hide();
                break;
        }
    }

    void pairing_input(Key key, char c) noexcept {
        if (stage_ == Stage::code) {
            if (key == Key::select || (key == Key::character && c == 'y')) {
                link_.confirm(peer_, true);
                stage(Stage::accepted);
            } else if (key == Key::back || (key == Key::character && c == 'n')) {
                link_.confirm(peer_, false);
                fail_pairing(Failure::rejected);
            }
            return;
        }
        if (key == Key::back) {
            end_pairing();
            view_ = View::list;
            return;
        }
        if (stage_ == Stage::failed || stage_ == Stage::not_found) {
            if (key == Key::select && !full_) begin_pairing();
            return;
        }
        if (stage_ == Stage::done) {
            if (key == Key::select) {
                stage(Stage::idle);
                view_ = View::contact;
                action_ = 0;
            }
            return;
        }
        if (stage_ == Stage::searching && found_size_ > 1) {
            if (key == Key::up || key == Key::down) move(cursor_pair_, found_size_, key == Key::down);
            else if (key == Key::select) connect(found_[cursor_pair_].address);
        }
    }

    // ---- compare / contact / remove ----------------------------------------
    const Contact* current() const noexcept { return saved_.book.find(selected_); }

    void compare_input(Key key, char c) noexcept {
        const auto* contact = current();
        if (!contact) {
            view_ = View::list;
            return;
        }
        const bool offer = can_adopt(*contact);
        if (offer && (key == Key::select || (key == Key::character && c == 'y'))) {
            const bool switched = adopt(selected_);
            leave_compare();
            note(switched ? "Switched to their settings." : "Could not switch settings.");
        } else if (key == Key::back || (key == Key::character && c == 'n') ||
                   (!offer && key == Key::select)) {
            leave_compare();
        }
    }
    void leave_compare() noexcept {
        view_ = View::contact;
        action_ = 0;
        from_pairing_ = false;
    }

    static constexpr std::size_t actions = 3;
    // 0 Message, 1 Radio settings (compare, and switch when possible), 2 Remove.
    void contact_input(Key key) noexcept {
        const auto* c = current();
        if (!c) {
            view_ = View::list;
            return;
        }
        if (key == Key::up || key == Key::down) {
            move(action_, actions, key == Key::down);
            return;
        }
        if (key == Key::back) {
            view_ = View::list;
            return;
        }
        if (key != Key::select) return;
        if (action_ == 0) {
            view_ = View::chat;
            scroll_ = 0;
            chat_.read(selected_);
        } else if (action_ == 1) {
            view_ = View::compare;
        } else {
            view_ = View::remove;
        }
    }

    void remove_input(Key key, char c) noexcept {
        if (key == Key::character && c == 'y') {
            const auto index = saved_.book.index_of(selected_);
            if (index) {
                const auto address = saved_.book.at(*index)->address;
                saved_.book.remove(*index);
                chat_.erase(selected_);
                persist();
                trust();
                if (power_ == Power::on) link_.forget(address);
            }
            view_ = View::list;
            cursor_ = 0;
            if (index) note("Contact removed.");
        } else if (key == Key::back || key == Key::select || (key == Key::character && c == 'n')) {
            view_ = View::contact;
        }
    }

    // ---- chat --------------------------------------------------------------
    void chat_input(Key key, char c) noexcept {
        if (!current()) {
            view_ = View::list;
            return;
        }
        switch (key) {
            case Key::back: view_ = View::contact; return;
            case Key::up: ++scroll_; return;
            case Key::down:
                if (scroll_) --scroll_;
                return;
            case Key::erase: {
                const auto n = draft_.size();
                if (n) draft_.chars[n - 1] = 0;
                return;
            }
            case Key::character: {
                const auto n = draft_.size();
                if (c >= 32 && c <= 126 && n < text_max && !(n == 0 && c == ' '))
                    draft_.chars[n] = c;
                return;
            }
            case Key::select: break;
        }
        scroll_ = 0;
        if (draft_.empty()) {
            if (const auto* failed = last_failed()) chat_.retry(failed->token, now_);
            return;
        }
        if (!chat_.queue(selected_, draft_, 0, now_)) {
            note("Too many unsent messages.");
            return;
        }
        draft_ = MessageText{};
        if (power_ == Power::off) note("Bluetooth is off. Message waits.");
    }
    const Entry* last_failed() const noexcept {
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto* e = chat_.at(i);
            if (e->peer == selected_ && e->direction == Direction::outgoing)
                return e->status == Status::failed ? e : nullptr;
        }
        return nullptr;
    }

    // ---- settings ----------------------------------------------------------
    void settings_input(Key key) noexcept {
        if (key == Key::up || key == Key::down) {
            move(setting_, 3, key == Key::down);
        } else if (key == Key::back) {
            view_ = View::list;
        } else if (key == Key::select) {
            if (setting_ == 1 && !saved_.settings.meshtastic.set()) {
                note("Choose a Meshtastic region first.", View::settings);
                return;
            }
            view_ = View::pick;
            pick_ = current_choice();
        }
    }
    std::size_t choices() const noexcept {
        if (setting_ == 0) return meshtastic::regions.size() + 1;
        if (setting_ == 1) {
            const auto* r = meshtastic::region(saved_.settings.meshtastic.region);
            return r ? meshtastic::presets(r->profile).size : 0;
        }
        return meshcore::presets.size() + 1 + (custom_meshcore() ? 1 : 0);
    }
    bool custom_meshcore() const noexcept {
        const auto& s = saved_.settings.meshcore;
        if (!s.set()) return false;
        for (const auto& p : meshcore::presets)
            if (p.settings == s) return false;
        return true;
    }
    std::size_t current_choice() const noexcept {
        const auto& s = saved_.settings;
        if (setting_ == 0) {
            for (std::size_t i = 0; i < meshtastic::regions.size(); ++i)
                if (meshtastic::regions[i].code == s.meshtastic.region) return i + 1;
            return 0;
        }
        if (setting_ == 1) {
            const auto* r = meshtastic::region(s.meshtastic.region);
            if (!r) return 0;
            const auto list = meshtastic::presets(r->profile);
            for (std::size_t i = 0; i < list.size; ++i)
                if (list.codes[i] == s.meshtastic.preset) return i;
            return 0;
        }
        if (!s.meshcore.set()) return 0;
        for (std::size_t i = 0; i < meshcore::presets.size(); ++i)
            if (meshcore::presets[i].settings == s.meshcore) return i + 1;
        return meshcore::presets.size() + 1;  // keep current custom value
    }
    void pick_input(Key key) noexcept {
        if (key == Key::up || key == Key::down) {
            move(pick_, choices(), key == Key::down);
            return;
        }
        if (key == Key::back) {
            view_ = View::settings;
            return;
        }
        if (key != Key::select) return;
        auto next = saved_.settings;
        if (setting_ == 0) {
            if (pick_ == 0) {
                next.meshtastic = MeshtasticSettings{};
            } else {
                const auto& r = meshtastic::regions[pick_ - 1];
                if (next.meshtastic.region != r.code) {
                    next.meshtastic.region = r.code;
                    next.meshtastic.slot = 0;
                    if (!meshtastic::allows(r, next.meshtastic.preset))
                        next.meshtastic.preset = r.default_preset;
                }
            }
        } else if (setting_ == 1) {
            const auto* r = meshtastic::region(next.meshtastic.region);
            if (!r) return;
            const auto list = meshtastic::presets(r->profile);
            if (pick_ < list.size) next.meshtastic.preset = list.codes[pick_];
        } else {
            if (pick_ == 0) next.meshcore = MeshCoreSettings{};
            else if (pick_ <= meshcore::presets.size()) next.meshcore = meshcore::presets[pick_ - 1].settings;
        }
        view_ = View::settings;
        if (!apply_settings(next)) note("Those settings are not valid.");
    }

    // ---- drawing -----------------------------------------------------------
    static constexpr std::size_t width = 41;
    // Formats one screen row, clipped to the 40 visible columns.
    static void line(Rows& rows, std::size_t row, const char* format, ...) noexcept
#if defined(__GNUC__)
        __attribute__((format(printf, 3, 4)))
#endif
    {
        if (row >= rows.size()) return;
        char scratch[160];
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(scratch, sizeof scratch, format, args);
        va_end(args);
        auto& out = rows[row];
        out.fill(0);
        if (n <= 0) return;
        const auto size = std::min<std::size_t>(static_cast<std::size_t>(n), out.size() - 1);
        std::memcpy(out.data(), scratch, std::min(size, sizeof scratch - 1));
    }

    static void mhz(std::uint32_t khz, char* out, std::size_t size) noexcept {
        auto frac = khz % 1000;
        if (!frac) {
            fit(out, size, "%u", static_cast<unsigned>(khz / 1000));
            return;
        }
        unsigned digits = 3;
        while (frac % 10 == 0) {
            frac /= 10;
            --digits;
        }
        fit(out, size, "%u.%0*u", static_cast<unsigned>(khz / 1000),
                      static_cast<int>(digits), static_cast<unsigned>(frac));
    }

    void keys_row(Rows& rows, const char* select_word) const noexcept {
        line(rows, 12, "%s: %s  %s: back", keys_.select, select_word, keys_.back);
    }

    void draw_list(Rows& rows) const noexcept {
        line(rows, 0, "Bluetooth contacts");
        const char* state = power_ == Power::on       ? "Bluetooth ON - contacts can reach you"
                            : power_ == Power::starting ? "Bluetooth starting..."
                            : power_ == Power::failed   ? "Bluetooth failed - restart the device"
                                                        : "Bluetooth OFF";
        line(rows, 1, "%s", state);
        if (const auto* n = notice()) line(rows, 2, "%s", n);
        else if (!saved_.book.size()) line(rows, 2, "No contacts yet. Pair one below.");
        const std::size_t window = 8, count = items();
        const std::size_t cursor = cursor_ < count ? cursor_ : count - 1;
        std::size_t top = cursor >= window ? cursor - window + 1 : 0;
        for (std::size_t row = 0; row < window && top + row < count; ++row) {
            const auto i = top + row;
            const char mark = i == cursor ? '>' : ' ';
            std::size_t index = 0;
            const auto r = 3 + row;
            switch (item(i, index)) {
                case Item::contact: {
                    const auto& c = *saved_.book.at(index);
                    const auto n = chat_.unread(c.card.id);
                    char tail[12] = "";
                    if (n) fit(tail, sizeof tail, "%u new", static_cast<unsigned>(n > 99 ? 99 : n));
                    line(rows, r, "%c %-20s %-8s%s", mark, c.card.name.chars.data(), tail,
                                  any_mismatch(c) ? " !" : "");
                    break;
                }
                case Item::pair: line(rows, r, "%c + Pair a nearby device", mark); break;
                case Item::settings: line(rows, r, "%c My radio settings", mark); break;
                case Item::power:
                    line(rows, r, "%c Turn Bluetooth %s", mark,
                                  power_ == Power::off || power_ == Power::failed ? "on" : "off");
                    break;
                case Item::extra: line(rows, r, "%c %s", mark, extra_); break;
            }
        }
        line(rows, 11, "%s", saved_.book.size() && any_list_mismatch()
                                                     ? "! = radio settings differ"
                                                     : "");
        line(rows, 12, "%s: move  %s: open  %s: back", keys_.move, keys_.select,
                      keys_.back);
    }
    bool any_list_mismatch() const noexcept {
        for (std::size_t i = 0; i < saved_.book.size(); ++i)
            if (any_mismatch(*saved_.book.at(i))) return true;
        return false;
    }

    static const char* failure_text(Failure f) noexcept {
        switch (f) {
            case Failure::out_of_range: return "the device was out of range";
            case Failure::rejected: return "the code was not confirmed";
            case Failure::timeout: return "it took too long";
            case Failure::link_lost: return "the connection dropped";
            case Failure::security: return "the secure link failed";
            case Failure::busy: return "Bluetooth was busy";
            case Failure::invalid: return "the other device sent bad data";
            case Failure::none: break;
        }
        return "Bluetooth is not available";
    }

    void draw_pairing(Rows& rows) const noexcept {
        line(rows, 0, "Pair a nearby device");
        if (saved_.has_identity)
            line(rows, 1, "This device: %s", saved_.name.chars.data());
        switch (stage_) {
            case Stage::waiting_radio:
                line(rows, 3, "Turning Bluetooth on...");
                break;
            case Stage::searching:
                line(rows, 3, "Open Pair on the other device too.");
                line(rows, 4, "Keep both devices close together.");
                if (!found_size_) {
                    line(rows, 6, "Searching...");
                } else if (found_size_ == 1) {
                    line(rows, 6, "Found %s", found_[0].name.chars.data());
                    line(rows, 7, "Connecting...");
                } else {
                    line(rows, 6, "Choose the device to pair:");
                    for (std::size_t i = 0; i < found_size_; ++i)
                        line(rows, 7 + i, "%c %s", i == cursor_pair_ ? '>' : ' ',
                                      found_[i].name.chars.data());
                }
                break;
            case Stage::connecting:
                line(rows, 3, "Connecting to %s",
                              peer_name_.empty() ? "the other device" : peer_name_.chars.data());
                line(rows, 5, "A code appears on both screens.");
                break;
            case Stage::code:
                line(rows, 3, "Pairing with %s",
                              peer_name_.empty() ? "a nearby device" : peer_name_.chars.data());
                line(rows, 5, "Does the other screen show this code?");
                line(rows, 7, "             %03u %03u",
                              static_cast<unsigned>(code_ / 1000), static_cast<unsigned>(code_ % 1000));
                line(rows, 9, "Only say yes if both codes match.");
                line(rows, 12, "Y or %s: yes   N or %s: no", keys_.select, keys_.back);
                return;
            case Stage::accepted:
                line(rows, 3, "Code confirmed.");
                line(rows, 5, "Confirm the code on the other device.");
                break;
            case Stage::done:
                line(rows, 3, "Paired with %s.", peer_name_.chars.data());
                line(rows, 4, "Saved to contacts.");
                line(rows, 6, "You can message them now.");
                keys_row(rows, "open");
                return;
            case Stage::not_found:
                line(rows, 3, "No device found.");
                line(rows, 5, "Open Pair on both devices at the");
                line(rows, 6, "same time, close together.");
                keys_row(rows, "try again");
                return;
            case Stage::failed:
                if (full_) {
                    line(rows, 3, "Contacts are full (%u).",
                                  static_cast<unsigned>(ContactBook::capacity));
                    line(rows, 4, "Remove one to pair a new device.");
                } else {
                    line(rows, 3, "Pairing did not finish:");
                    line(rows, 4, "%s.", failure_text(failure_));
                    keys_row(rows, "try again");
                    return;
                }
                break;
            case Stage::idle: break;
        }
        line(rows, 12, "%s: cancel", keys_.back);
    }

    // Writes one network's comparison into rows starting at `row`.
    std::size_t draw_network(Rows& rows, std::size_t row, const Contact& c, Network n) const noexcept {
        const auto m = match(c, n);
        const char* label = n == Network::meshtastic ? "Meshtastic" : "MeshCore";
        char ours[40], theirs[40];
        if (n == Network::meshtastic) {
            describe(saved_.settings.meshtastic, ours, sizeof ours);
            describe(c.card.settings.meshtastic, theirs, sizeof theirs);
        } else {
            describe(saved_.settings.meshcore, ours, sizeof ours);
            describe(c.card.settings.meshcore, theirs, sizeof theirs);
        }
        switch (m) {
            case Match::same: line(rows, row, "%s: same (%s)", label, ours); return row + 1;
            case Match::heard: line(rows, row, "%s: working", label); return row + 1;
            case Match::unset: line(rows, row, "%s: not set on either", label); return row + 1;
            case Match::unsupported:
                line(rows, row, "%s: theirs not understood", label);
                return row + 1;
            default: break;
        }
        line(rows, row, "%s", label);
        line(rows, row + 1, "  you:  %s", ours);
        line(rows, row + 2, "  them: %s", theirs);
        return row + 3;
    }

    void draw_compare(Rows& rows) const noexcept {
        const auto* c = current();
        if (!c) return;
        const bool differ = any_mismatch(*c);
        line(rows, 0, "%s: %s", differ ? "Settings differ" : "Settings",
                      c->card.name.chars.data());
        line(rows, 1, "%s", from_pairing_ ? "Contact saved. LoRa needs a match."
                                                              : "LoRa needs the same settings.");
        auto row = draw_network(rows, 2, *c, Network::meshtastic);
        row = draw_network(rows, row, *c, Network::meshcore);
        if (!can_adopt(*c)) {
            if (differ) {
                line(rows, 9, "They have not set this up. On their");
                line(rows, 10, "device, open your contact and switch");
                line(rows, 11, "to your settings.");
            }
            line(rows, 12, "%s: OK", keys_.select);
            return;
        }
        // Legal and hardware notice for exactly what would change.
        char band[40] = "";
        bool licensed = false;
        const auto mt = adoptable(match(*c, Network::meshtastic));
        const auto mc = adoptable(match(*c, Network::meshcore));
        if (mt) {
            if (const auto* r = meshtastic::region(c->card.settings.meshtastic.region)) {
                char lo[12], hi[12];
                mhz(r->lower_khz, lo, sizeof lo);
                mhz(r->upper_khz, hi, sizeof hi);
                fit(band, sizeof band, "%s-%s MHz", lo, hi);
                licensed = r->licensed;
            }
        }
        if (mc) {
            char f[12];
            mhz(c->card.settings.meshcore.frequency_khz, f, sizeof f);
            const auto used = std::strlen(band);
            fit(band + used, sizeof band - used, "%s%s MHz", used ? " + " : "", f);
        }
        if (row <= 8 && licensed) line(rows, 8, "Needs an amateur radio license.");
        line(rows, 9, "Switch to their settings? Only if legal");
        line(rows, 10, "where you are and your radio supports");
        line(rows, 11, "%s.", band);
        line(rows, 12, "Y: switch   N: keep mine");
    }

    static const char* match_text(Match m) noexcept {
        switch (m) {
            case Match::same: return "same settings";
            case Match::heard: return "working";
            case Match::unset: return "not set on either";
            case Match::different: return "! settings differ";
            case Match::they_unset: return "! they have not set it";
            case Match::we_unset: return "! you have not set it";
            case Match::unsupported: return "! theirs not understood";
        }
        return "";
    }

    void draw_contact(Rows& rows) const noexcept {
        const auto* c = current();
        if (!c) return;
        line(rows, 0, "%s", c->card.name.chars.data());
        line(rows, 1, "%s  Meshable %u.%u.%u", model_name(c->card.model),
                      static_cast<unsigned>(c->card.firmware.major),
                      static_cast<unsigned>(c->card.firmware.minor),
                      static_cast<unsigned>(c->card.firmware.patch));
        line(rows, 2, "Bluetooth: paired");
        line(rows, 3, "Meshtastic: %s", match_text(match(*c, Network::meshtastic)));
        line(rows, 4, "MeshCore: %s", match_text(match(*c, Network::meshcore)));
        const char* labels[actions] = {
            "Message", can_adopt(*c) ? "Switch to their settings" : "Radio settings", "Remove contact"};
        for (std::size_t i = 0; i < actions; ++i)
            line(rows, 6 + i, "%c %s", i == action_ ? '>' : ' ', labels[i]);
        if (const auto* text = notice()) line(rows, 11, "%s", text);
        else if (const auto u = chat_.unread(c->card.id))
            line(rows, 11, "%u new message%s", static_cast<unsigned>(u), u == 1 ? "" : "s");
        keys_row(rows, "choose");
    }

    void draw_remove(Rows& rows) const noexcept {
        const auto* c = current();
        if (!c) return;
        line(rows, 0, "Remove %s?", c->card.name.chars.data());
        line(rows, 2, "Deletes the contact, the Bluetooth");
        line(rows, 3, "pairing and your chat with them.");
        line(rows, 4, "They keep you until they remove you.");
        line(rows, 12, "Y: remove   N or %s: keep", keys_.back);
    }

    static const char* status_word(const Entry& e) noexcept {
        switch (e.status) {
            case Status::sending: return " - sending";
            case Status::delivered: return " - delivered";
            case Status::waiting: return " - waiting";
            case Status::failed: return " - not sent";
            case Status::received: break;
        }
        return "";
    }

    // One message laid out in 40-column rows: breaks at spaces, splits only
    // words longer than a row, and keeps the delivery status in one piece.
    struct Wrapped {
        std::array<std::array<char, 41>, 8> rows{};
        std::size_t count{};
    };
    static void wrap(const Entry& e, const Name& name, Wrapped& out) noexcept {
        char text[text_max + name_max + 4];
        fit(text, sizeof text, "%s: %s",
                      e.direction == Direction::outgoing ? "Me" : name.chars.data(), e.text.chars.data());
        const char* status = status_word(e);
        std::size_t col = 0;
        bool full = false;
        auto newline = [&]() noexcept {
            if (out.count < out.rows.size()) ++out.count;
            else full = true;  // the rest does not fit; drop it
            col = 0;
        };
        auto put = [&](const char* word, std::size_t n) noexcept {
            if (!out.count) out.count = 1;
            while (n && !full) {
                if (col && col + n > 40) newline();
                if (full) return;
                const auto room = 40 - col, take = n < room ? n : room;
                std::memcpy(out.rows[out.count - 1].data() + col, word, take);
                col += take;
                word += take;
                n -= take;
                if (n) newline();
            }
        };
        for (const char* p = text; *p;) {
            const char* end = p;
            while (*end && *end != ' ') ++end;
            put(p, static_cast<std::size_t>(end - p));
            p = end;
            if (*p == ' ') {
                if (col && col < 40) put(" ", 1);
                ++p;
            }
        }
        if (*status) {
            const auto n = std::strlen(status);
            if (col + n > 40) newline();
            if (col == 0) ++status;  // no leading space on a fresh row
            put(status, std::strlen(status));
        }
    }

    void draw_chat(Rows& rows) const noexcept {
        const auto* c = current();
        if (!c) return;
        line(rows, 0, "%s%s", c->card.name.chars.data(),
                      any_mismatch(*c) ? "   ! LoRa settings differ" : "");
        // Newest at the bottom of rows 1..9, wrapped to 40 columns.
        std::size_t row = 10, skipped = 0;
        const Entry* latest_out = nullptr;
        for (std::size_t i = chat_.size(); i-- > 0 && row > 1;) {
            const auto* e = chat_.at(i);
            if (e->peer != c->card.id) continue;
            if (!latest_out && e->direction == Direction::outgoing) latest_out = e;
            if (skipped < scroll_) {
                ++skipped;
                continue;
            }
            Wrapped lines{};
            wrap(*e, c->card.name, lines);
            for (std::size_t k = lines.count; k-- > 0 && row > 1;) {
                --row;
                std::memcpy(rows[row].data(), lines.rows[k].data(), 40);
            }
        }
        if (chat_.count(c->card.id) == 0) line(rows, 5, "No messages yet. Say hello.");
        if (const auto* n = notice()) {
            line(rows, 10, "%s", n);
        } else if (latest_out && latest_out->status == Status::waiting) {
            line(rows, 10, "Not delivered yet - %s",
                          latest_out->failure == Failure::out_of_range ? "out of range" : "retrying");
        } else if (latest_out && latest_out->status == Status::failed) {
            line(rows, 10, "%s",
                          latest_out->failure == Failure::security || latest_out->failure == Failure::rejected
                              ? "Not sent: pair with them again."
                              : "Not sent. Send empty to retry.");
        } else if (power_ != Power::on) {
            line(rows, 10, "Bluetooth is off - turn it on to send");
        }
        const auto n = draft_.size();
        const auto start = n > 37 ? n - 37 : 0;
        line(rows, 11, "> %s_", draft_.chars.data() + start);
        line(rows, 12, "%s: send  %s: back  %s: older", keys_.send, keys_.back, keys_.older);
    }

    void draw_settings(Rows& rows) const noexcept {
        const auto& s = saved_.settings;
        line(rows, 0, "My radio settings");
        line(rows, 1, "LoRa sending is not in this version.");
        line(rows, 2, "Contacts compare these with theirs.");
        char text[40];
        const auto* r = meshtastic::region(s.meshtastic.region);
        line(rows, 4, "%c Meshtastic region: %s", setting_ == 0 ? '>' : ' ',
                      r ? r->name : "Not set");
        line(rows, 5, "%c Meshtastic preset: %s", setting_ == 1 ? '>' : ' ',
                      r ? meshtastic::preset_name(s.meshtastic.preset) : "-");
        describe(s.meshcore, text, sizeof text);
        const char* mc = text;
        for (const auto& p : meshcore::presets)
            if (p.settings == s.meshcore) mc = p.name;
        line(rows, 6, "%c MeshCore: %s", setting_ == 2 ? '>' : ' ', mc);
        if (const auto* n = notice()) line(rows, 8, "%s", n);
        line(rows, 9, "Choose the region where you are.");
        line(rows, 10, "Contacts see changes when you next");
        line(rows, 11, "message them.");
        keys_row(rows, "change");
    }

    void draw_pick(Rows& rows) const noexcept {
        const auto count = choices();
        const char* titles[] = {"Meshtastic region", "Meshtastic preset", "MeshCore settings"};
        line(rows, 0, "%s", titles[setting_]);
        line(rows, 1, "%s", setting_ == 0 ? "Choose where you use the radio."
                                                              : "Both devices must use the same.");
        const std::size_t window = 8;
        const std::size_t top = pick_ >= window ? pick_ - window + 1 : 0;
        for (std::size_t row = 0; row < window && top + row < count; ++row) {
            const auto i = top + row;
            char label[40];
            choice_label(i, label, sizeof label);
            line(rows, 2 + row, "%c %s", i == pick_ ? '>' : ' ', label);
        }
        if (setting_ == 0 && pick_ > 0 && pick_ <= meshtastic::regions.size()) {
            const auto& r = meshtastic::regions[pick_ - 1];
            char lo[12], hi[12];
            mhz(r.lower_khz, lo, sizeof lo);
            mhz(r.upper_khz, hi, sizeof hi);
            line(rows, 11, "%s-%s MHz%s", lo, hi, r.licensed ? " - license needed" : "");
        }
        line(rows, 12, "%s: choose  %s: cancel", keys_.select, keys_.back);
    }
    void choice_label(std::size_t i, char* out, std::size_t size) const noexcept {
        if (setting_ == 0) {
            fit(out, size, "%s", i == 0 ? "Not set" : meshtastic::regions[i - 1].name);
        } else if (setting_ == 1) {
            const auto* r = meshtastic::region(saved_.settings.meshtastic.region);
            const auto list = r ? meshtastic::presets(r->profile) : meshtastic::PresetList{nullptr, 0};
            fit(out, size, "%s", i < list.size ? meshtastic::preset_name(list.codes[i]) : "");
        } else if (i == 0) {
            fit(out, size, "Not set");
        } else if (i <= meshcore::presets.size()) {
            fit(out, size, "%s", meshcore::presets[i - 1].name);
        } else {
            char d[40];
            describe(saved_.settings.meshcore, d, sizeof d);
            fit(out, size, "Keep %s", d);
        }
    }

    // ---- state -------------------------------------------------------------
    Link& link_;
    Store& store_;
    Model model_;
    Version firmware_;
    KeyLabels keys_;
    Saved saved_{};
    Chat chat_{};
    bool begun_{}, active_{}, extra_requested_{}, store_ok_{true}, from_pairing_{}, initiated_{},
        full_{};
    const char* extra_{};
    Power power_{Power::off};
    Address self_{};
    View view_{View::list};
    std::size_t cursor_{}, action_{}, scroll_{}, setting_{}, pick_{}, cursor_pair_{};
    DeviceId selected_{};
    Stage stage_{Stage::idle};
    std::array<Candidate, 4> found_{};
    std::size_t found_size_{};
    Address peer_{};
    Name peer_name_{};
    std::uint32_t code_{};
    Failure failure_{};
    std::uint64_t pair_started_{}, stage_since_{}, single_since_{};
    MessageText draft_{};
    std::uint32_t in_flight_{};
    std::uint64_t in_flight_since_{};
    const char* notice_{};
    View notice_view_{View::list};
    std::uint64_t notice_until_{}, now_{};
    std::uint32_t arrivals_{}, codes_{};
};

}  // namespace meshable::contacts
