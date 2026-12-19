#pragma once
// Bluetooth contacts: pair two Meshable devices side by side, keep each
// other as contacts with their radio settings, and send messages.
//
// Board-independent UI and policy. The host supplies a Link (Bluetooth),
// a Store (persistent record), key events and a 40-column screen of 4 to
// 15 rows (set_rows). Views are described once as ui::Page and laid out per
// device. One owner task calls service(), input() and draw(); nothing blocks.
#include "chat.hpp"
#include "../ui/page.hpp"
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

    // Optional last list items that hand control back to the host. A null
    // label hides the item; take_extra()/take_extra2() report a selection once.
    void set_extra(const char* label) noexcept { extra_ = label; }
    void set_extra2(const char* label) noexcept { extra2_ = label; }
    bool take_extra() noexcept {
        const bool requested = extra_requested_;
        extra_requested_ = false;
        return requested;
    }
    bool take_extra2() noexcept {
        const bool requested = extra2_requested_;
        extra2_requested_ = false;
        return requested;
    }
    // Rows the host shows (title and hint included): 13 on the T-Deck Plus,
    // 8 legible rows on the Pager.
    void set_rows(std::size_t rows) noexcept { rows_ = rows < 4 ? 4 : rows > 15 ? 15 : rows; }
    std::size_t rows() const noexcept { return rows_; }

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
        const auto view = view_;
        const auto stage = stage_;
        if ((key == Key::up || key == Key::down) && text_view()) {
            scroll_text(key == Key::down);
            return;
        }
        dispatch(key, c, lower);
        if (view_ != view || stage_ != stage) text_scroll_ = 0;
    }

private:
    void dispatch(Key key, char c, char lower) noexcept {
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

public:
    // Describes the current view; ui::layout fits it to a device.
    void draw(ui::Page& page) const noexcept {
        page.clear();
        switch (view_) {
            case View::list: draw_list(page); break;
            case View::pairing: draw_pairing(page); break;
            case View::compare: draw_compare(page); break;
            case View::contact: draw_contact(page); break;
            case View::remove: draw_remove(page); break;
            case View::chat: draw_chat(page); break;
            case View::settings: draw_settings(page); break;
            case View::pick: draw_pick(page); break;
        }
    }
    // The current view laid out for this device's rows (set_rows).
    void draw(ui::Screen& screen) const noexcept {
        draw(scratch_);
        ui::layout(scratch_, rows_, screen);
    }
    // Text only, laid out at 13 rows (tests and plain-text hosts).
    void draw(Rows& rows) const noexcept {
        ui::Screen screen{};
        draw(scratch_);
        ui::layout(scratch_, rows.size(), screen);
        for (std::size_t i = 0; i < rows.size(); ++i) rows[i] = screen.rows[i].text;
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
    enum class Item : std::uint8_t { contact, pair, settings, power, extra, extra2 };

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
    std::size_t items() const noexcept {
        return saved_.book.size() + 3 + (extra_ ? 1 : 0) + (extra2_ ? 1 : 0);
    }
    Item item(std::size_t i, std::size_t& contact) const noexcept {
        if (i < saved_.book.size()) {
            contact = i;
            return Item::contact;
        }
        i -= saved_.book.size();
        if (i < 3) return i == 0 ? Item::pair : i == 1 ? Item::settings : Item::power;
        return i == 3 && extra_ ? Item::extra : Item::extra2;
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
            case Item::extra2:
                extra2_requested_ = true;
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
    // Each view describes its content once as a ui::Page with explicit roles;
    // ui::layout fits it to the device (13 rows on the T-Deck Plus, 8 legible
    // rows on the Pager). Focus is set here, never inferred from user text.
    using Role = ui::Role;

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

    void keys_hint(ui::Page& p, const char* select_word) const noexcept {
        char text[64];
        fit(text, sizeof text, "%s: %s  %s: back", keys_.select, select_word, keys_.back);
        p.hint.set(Role::hint, text);
    }
    static void hint(ui::Page& p, const char* text) noexcept { p.hint.set(Role::hint, text); }
    // Text views scroll with up/down; lists move their cursor instead.
    bool text_view() const noexcept {
        return view_ == View::compare || view_ == View::remove ||
               (view_ == View::pairing && !(stage_ == Stage::searching && found_size_ > 1));
    }
    int text_scroll() const noexcept {
        return scroll_view_ == view_ && scroll_stage_ == stage_ ? text_scroll_ : 0;
    }
    // Moves the reader's window one line; ignored when nothing more is hidden.
    void scroll_text(bool down) noexcept {
        if (scroll_view_ != view_ || scroll_stage_ != stage_) {
            scroll_view_ = view_;
            scroll_stage_ = stage_;
            text_scroll_ = 0;
        }
        draw(scratch_);
        const auto before = ui::window(scratch_, rows_);
        text_scroll_ += down ? 1 : -1;
        draw(scratch_);
        if (ui::window(scratch_, rows_).start == before.start) text_scroll_ -= down ? 1 : -1;
    }

    void draw_list(ui::Page& p) const noexcept {
        p.title.set(Role::title, "Bluetooth contacts");
        p.add(power_ == Power::on ? Role::strong : power_ == Power::failed ? Role::warn : Role::text,
              power_ == Power::on         ? "Bluetooth ON - contacts can reach you"
              : power_ == Power::starting ? "Bluetooth starting..."
              : power_ == Power::failed   ? "Bluetooth failed - restart the device"
                                          : "Bluetooth OFF");
        if (const auto* n = notice()) p.add(Role::warn, n);
        else if (!saved_.book.size()) p.add(Role::muted, "No contacts yet. Pair one below.");
        else p.gap();
        const std::size_t count = items();
        const std::size_t cursor = cursor_ < count ? cursor_ : count - 1;
        for (std::size_t i = 0; i < count; ++i) {
            const bool focus = i == cursor;
            const char mark = focus ? '>' : ' ';
            const auto role = focus ? Role::focus : Role::text;
            std::size_t index = 0, at = ui::Page::none;
            switch (item(i, index)) {
                case Item::contact: {
                    const auto& c = *saved_.book.at(index);
                    const auto n = chat_.unread(c.card.id);
                    char tail[12] = "";
                    if (n) fit(tail, sizeof tail, "%u new", static_cast<unsigned>(n > 99 ? 99 : n));
                    at = ui::addf(p, role, "%c %-20s %-8s%s", mark, c.card.name.chars.data(), tail,
                                  any_mismatch(c) ? " !" : "");
                    break;
                }
                case Item::pair: at = ui::addf(p, role, "%c + Pair a nearby device", mark); break;
                case Item::settings: at = ui::addf(p, role, "%c My radio settings", mark); break;
                case Item::power:
                    at = ui::addf(p, role, "%c Turn Bluetooth %s", mark,
                                  power_ == Power::off || power_ == Power::failed ? "on" : "off");
                    break;
                case Item::extra: at = ui::addf(p, role, "%c %s", mark, extra_); break;
                case Item::extra2: at = ui::addf(p, role, "%c %s", mark, extra2_); break;
            }
            if (focus) p.anchor = at;
        }
        if (saved_.book.size() && any_list_mismatch()) p.add_footer(Role::warn, "! = radio settings differ");
        char text[64];
        fit(text, sizeof text, "%s: move  %s: open  %s: back", keys_.move, keys_.select, keys_.back);
        hint(p, text);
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

    void draw_pairing(ui::Page& p) const noexcept {
        p.title.set(Role::title, "Pair a nearby device");
        p.scroll = text_scroll();
        if (saved_.has_identity) ui::addf(p, Role::muted, "This device: %s", saved_.name.chars.data());
        p.gap();
        char text[64];
        switch (stage_) {
            case Stage::waiting_radio:
                p.add(Role::text, "Turning Bluetooth on...");
                break;
            case Stage::searching:
                p.add(Role::text, "Open Pair on the other device too.");
                p.add(Role::text, "Keep both devices close together.");
                p.gap();
                if (!found_size_) {
                    p.add(Role::strong, "Searching...");
                } else if (found_size_ == 1) {
                    ui::addf(p, Role::strong, "Found %s", found_[0].name.chars.data());
                    p.add(Role::text, "Connecting...");
                } else {
                    p.add(Role::text, "Choose the device to pair:");
                    for (std::size_t i = 0; i < found_size_; ++i) {
                        const bool focus = i == cursor_pair_;
                        const auto at = ui::addf(p, focus ? Role::focus : Role::text, "%c %s",
                                                 focus ? '>' : ' ', found_[i].name.chars.data());
                        if (focus) p.anchor = at;
                    }
                }
                break;
            case Stage::connecting:
                ui::addf(p, Role::text, "Connecting to %s",
                         peer_name_.empty() ? "the other device" : peer_name_.chars.data());
                p.gap();
                p.add(Role::text, "A code appears on both screens.");
                break;
            case Stage::code:
                ui::addf(p, Role::text, "Pairing with %s",
                         peer_name_.empty() ? "a nearby device" : peer_name_.chars.data());
                p.gap();
                p.add(Role::text, "Does the other screen show this code?");
                p.gap();
                ui::addf(p, Role::strong, "             %03u %03u", static_cast<unsigned>(code_ / 1000),
                         static_cast<unsigned>(code_ % 1000));
                p.gap();
                p.add(Role::warn, "Only say yes if both codes match.");
                fit(text, sizeof text, "Y or %s: yes   N or %s: no", keys_.select, keys_.back);
                hint(p, text);
                return;
            case Stage::accepted:
                p.add(Role::strong, "Code confirmed.");
                p.gap();
                p.add(Role::text, "Confirm the code on the other device.");
                break;
            case Stage::done:
                ui::addf(p, Role::strong, "Paired with %s.", peer_name_.chars.data());
                p.add(Role::text, "Saved to contacts.");
                p.gap();
                p.add(Role::text, "You can message them now.");
                keys_hint(p, "open");
                return;
            case Stage::not_found:
                p.add(Role::warn, "No device found.");
                p.gap();
                p.add(Role::text, "Open Pair on both devices at the");
                p.add(Role::text, "same time, close together.");
                keys_hint(p, "try again");
                return;
            case Stage::failed:
                if (full_) {
                    ui::addf(p, Role::warn, "Contacts are full (%u).", static_cast<unsigned>(ContactBook::capacity));
                    p.add(Role::text, "Remove one to pair a new device.");
                } else {
                    p.add(Role::warn, "Pairing did not finish:");
                    ui::addf(p, Role::warn, "%s.", failure_text(failure_));
                    keys_hint(p, "try again");
                    return;
                }
                break;
            case Stage::idle: break;
        }
        fit(text, sizeof text, "%s: cancel", keys_.back);
        hint(p, text);
    }

    // One network's comparison: one line when it matches, three when not.
    void draw_network(ui::Page& p, const Contact& c, Network n) const noexcept {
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
            case Match::same: ui::addf(p, Role::text, "%s: same (%s)", label, ours); return;
            case Match::heard: ui::addf(p, Role::strong, "%s: working", label); return;
            case Match::unset: ui::addf(p, Role::muted, "%s: not set on either", label); return;
            case Match::unsupported: ui::addf(p, Role::warn, "%s: theirs not understood", label); return;
            default: break;
        }
        ui::addf(p, Role::warn, "%s: differs", label);
        ui::addf(p, Role::text, "  you:  %s", ours);
        ui::addf(p, Role::text, "  them: %s", theirs);
    }

    void draw_compare(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        const bool differ = any_mismatch(*c);
        char text[64];
        fit(text, sizeof text, "%s: %s", differ ? "Settings differ" : "Settings", c->card.name.chars.data());
        p.title.set(Role::title, text);
        // The question and its legal notice stay in view; Up reveals the details.
        p.bottom = true;
        p.scroll = text_scroll();
        p.add(Role::muted, from_pairing_ ? "Contact saved. LoRa needs a match." : "LoRa needs the same settings.");
        draw_network(p, *c, Network::meshtastic);
        draw_network(p, *c, Network::meshcore);
        if (!can_adopt(*c)) {
            if (differ) {
                p.gap();
                p.add(Role::text, "They have not set this up. On their");
                p.add(Role::text, "device, open your contact and switch");
                p.add(Role::text, "to your settings.");
            }
            fit(text, sizeof text, "%s: OK", keys_.select);
            hint(p, text);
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
        p.gap();
        if (licensed) p.add(Role::warn, "Needs an amateur radio license.");
        p.add(Role::strong, "Switch to their settings? Only if legal");
        p.add(Role::strong, "where you are and your radio supports");
        ui::addf(p, Role::strong, "%s.", band);
        hint(p, "Y: switch   N: keep mine");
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

    void draw_contact(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        p.title.set(Role::title, c->card.name.chars.data());
        // Actions first, so the primary one is always in view.
        const char* labels[actions] = {
            "Message", can_adopt(*c) ? "Switch to their settings" : "Radio settings", "Remove contact"};
        for (std::size_t i = 0; i < actions; ++i) {
            const bool focus = i == action_;
            const auto at = ui::addf(p, focus ? Role::focus : Role::text, "%c %s", focus ? '>' : ' ', labels[i]);
            if (focus) p.anchor = at;
        }
        p.gap();
        const auto mt = match(*c, Network::meshtastic), mc = match(*c, Network::meshcore);
        ui::addf(p, *match_text(mt) == '!' ? Role::warn : Role::text, "Meshtastic: %s", match_text(mt));
        ui::addf(p, *match_text(mc) == '!' ? Role::warn : Role::text, "MeshCore: %s", match_text(mc));
        ui::addf(p, Role::muted, "%s, Meshable %u.%u.%u, paired", model_name(c->card.model),
                 static_cast<unsigned>(c->card.firmware.major), static_cast<unsigned>(c->card.firmware.minor),
                 static_cast<unsigned>(c->card.firmware.patch));
        if (const auto* text = notice()) p.add_footer(Role::warn, text);
        else if (const auto u = chat_.unread(c->card.id)) {
            char unread[40];
            fit(unread, sizeof unread, "%u new message%s", static_cast<unsigned>(u), u == 1 ? "" : "s");
            p.add_footer(Role::strong, unread);
        }
        keys_hint(p, "choose");
    }

    void draw_remove(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        fit(text, sizeof text, "Remove %s?", c->card.name.chars.data());
        p.title.set(Role::title, text);
        p.scroll = text_scroll();
        p.gap();
        p.add(Role::warn, "Deletes the contact, the Bluetooth");
        p.add(Role::warn, "pairing and your chat with them.");
        p.add(Role::muted, "They keep you until they remove you.");
        fit(text, sizeof text, "Y: remove   N or %s: keep", keys_.back);
        hint(p, text);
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

    void draw_chat(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        fit(text, sizeof text, "%s%s", c->card.name.chars.data(), any_mismatch(*c) ? "   ! LoRa settings differ" : "");
        p.title.set(Role::title, text);
        // Newest at the bottom. Find where the latest `keep` lines begin, then
        // add them oldest to newest, re-wrapping one message at a time.
        constexpr std::size_t keep = 24;
        constexpr std::size_t none = static_cast<std::size_t>(-1);
        std::size_t used = 0, skipped = 0, first = none, last = none, drop = 0;
        Wrapped w{};
        for (std::size_t i = chat_.size(); i-- > 0 && used < keep;) {
            const auto* e = chat_.at(i);
            if (e->peer != c->card.id) continue;
            if (skipped < scroll_) {
                ++skipped;
                continue;
            }
            w = Wrapped{};
            wrap(*e, c->card.name, w);
            if (last == none) last = i;
            first = i;
            drop = used + w.count > keep ? used + w.count - keep : 0;
            used += w.count - drop;
        }
        const Entry* latest_out = nullptr;
        for (std::size_t i = chat_.size(); !latest_out && i-- > 0;) {
            const auto* e = chat_.at(i);
            if (e->peer == c->card.id && e->direction == Direction::outgoing) latest_out = e;
        }
        if (chat_.count(c->card.id) == 0) p.add(Role::muted, "No messages yet. Say hello.");
        for (std::size_t i = first; first != none && i <= last; ++i) {
            const auto* e = chat_.at(i);
            if (e->peer != c->card.id) continue;
            w = Wrapped{};
            wrap(*e, c->card.name, w);
            const auto role = e->status == Status::failed ? Role::warn : Role::text;
            for (std::size_t k = i == first ? drop : 0; k < w.count; ++k) p.add(role, w.rows[k].data());
        }
        p.bottom = true;
        p.pack_bottom = true;
        if (const auto* n = notice()) {
            p.add_footer(Role::warn, n);
        } else if (latest_out && latest_out->status == Status::waiting) {
            fit(text, sizeof text, "Not delivered yet - %s",
                latest_out->failure == Failure::out_of_range ? "out of range" : "retrying");
            p.add_footer(Role::warn, text);
        } else if (latest_out && latest_out->status == Status::failed) {
            p.add_footer(Role::warn, latest_out->failure == Failure::security || latest_out->failure == Failure::rejected
                                         ? "Not sent: pair with them again."
                                         : "Not sent. Send empty to retry.");
        } else if (power_ != Power::on) {
            p.add_footer(Role::warn, "Bluetooth is off - turn it on to send");
        }
        const auto n = draft_.size();
        const auto start = n > 37 ? n - 37 : 0;
        fit(text, sizeof text, "> %s_", draft_.chars.data() + start);
        p.add_footer(Role::edit, text);
        fit(text, sizeof text, "%s: send  %s: back  %s: older", keys_.send, keys_.back, keys_.older);
        hint(p, text);
    }

    void draw_settings(ui::Page& p) const noexcept {
        const auto& s = saved_.settings;
        p.title.set(Role::title, "My radio settings");
        char text[40];
        const auto* r = meshtastic::region(s.meshtastic.region);
        describe(s.meshcore, text, sizeof text);
        const char* mc = text;
        for (const auto& preset : meshcore::presets)
            if (preset.settings == s.meshcore) mc = preset.name;
        for (std::size_t i = 0; i < 3; ++i) {
            const bool focus = setting_ == i;
            const char mark = focus ? '>' : ' ';
            const auto role = focus ? Role::focus : Role::text;
            const auto at = i == 0   ? ui::addf(p, role, "%c Meshtastic region: %s", mark, r ? r->name : "Not set")
                            : i == 1 ? ui::addf(p, role, "%c Meshtastic preset: %s", mark,
                                                r ? meshtastic::preset_name(s.meshtastic.preset) : "-")
                                     : ui::addf(p, role, "%c MeshCore: %s", mark, mc);
            if (focus) p.anchor = at;
        }
        p.gap();
        if (const auto* n = notice()) p.add(Role::warn, n);
        p.add(Role::muted, "Choose the region where you are.");
        p.add(Role::muted, "Contacts see changes when you next");
        p.add(Role::muted, "message them.");
        p.add(Role::muted, "LoRa sending is not in this version.");
        keys_hint(p, "change");
    }

    void draw_pick(ui::Page& p) const noexcept {
        const auto count = choices();
        const char* titles[] = {"Meshtastic region", "Meshtastic preset", "MeshCore settings"};
        p.title.set(Role::title, titles[setting_]);
        p.add(Role::muted, setting_ == 0 ? "Choose where you use the radio." : "Both devices must use the same.");
        for (std::size_t i = 0; i < count; ++i) {
            char label[40];
            choice_label(i, label, sizeof label);
            const bool focus = i == pick_;
            const auto at = ui::addf(p, focus ? Role::focus : Role::text, "%c %s", focus ? '>' : ' ', label);
            if (focus) p.anchor = at;
        }
        if (setting_ == 0 && pick_ > 0 && pick_ <= meshtastic::regions.size()) {
            const auto& reg = meshtastic::regions[pick_ - 1];
            char lo[12], hi[12], text[40];
            mhz(reg.lower_khz, lo, sizeof lo);
            mhz(reg.upper_khz, hi, sizeof hi);
            fit(text, sizeof text, "%s-%s MHz%s", lo, hi, reg.licensed ? " - license needed" : "");
            p.add_footer(reg.licensed ? Role::warn : Role::muted, text);
        }
        char text[64];
        fit(text, sizeof text, "%s: choose  %s: cancel", keys_.select, keys_.back);
        hint(p, text);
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
    const char* extra2_{};
    bool extra2_requested_{};
    std::size_t rows_{13};
    int text_scroll_{};
    View scroll_view_{View::list};
    Stage scroll_stage_{Stage::idle};
    mutable ui::Page scratch_{};  // one owner task; keeps pages off device stacks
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
