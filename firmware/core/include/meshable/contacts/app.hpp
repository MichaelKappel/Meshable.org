#pragma once
// Contacts: pair two Meshable devices side by side or tap a join tag, keep
// each other as contacts with their radio settings, and send messages over
// Bluetooth and, when a LoRa radio is attached, over Meshtastic.
//
// Board-independent UI and policy. The host supplies a Link (Bluetooth),
// a Store (persistent record), key events and a 40-column screen of 4 to
// 15 rows (set_rows). Views are described once as ui::Page and laid out per
// device. One owner task calls service(), input() and draw(); nothing blocks.
#include "chat.hpp"
#include "join.hpp"
#include "nfc.hpp"
#include "../mesh/meshcore_node.hpp"
#include "../ui/page.hpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <new>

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
inline constexpr KeyLabels deck_keys{"Roll", "Click", "Left", "Enter", "Up"};

class App {
public:
    using Row = std::array<char, 41>;
    using Rows = std::array<Row, 13>;
    enum class Power : std::uint8_t { off, starting, on, failed };
    enum class View : std::uint8_t {
        list, pairing, compare, contact, remove, chat, settings, pick, setup, network, tag, nearby, channels };
    enum class Lora : std::uint8_t { absent, off, no_region, on, failed };
    enum class TagStage : std::uint8_t {
        idle, reading, offer, key_choice, writing, written, failed, private_confirm };
    enum class Stage : std::uint8_t {
        idle, waiting_radio, searching, connecting, code, accepted, done, failed, not_found };

    // Timing policy (milliseconds).
    static constexpr std::uint64_t search_ms = 180000, connect_ms = 25000, accept_ms = 35000,
                                   settle_ms = 1500, fallback_ms = 8000, send_guard_ms = 30000,
                                   notice_ms = 6000, tag_ms = 30000, duplicate_ms = 120000;

    App(Link& link, Store& store, Model model, Version firmware, KeyLabels keys) noexcept
        : link_(&link), store_(&store), model_(model), firmware_(firmware), keys_(keys) {}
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
    // Optional radios. A Meshtastic node on the board's LoRa radio, and an NFC
    // reader for join tags. Attach before the first service() call.
    void attach_lora(mesh::Node* node) noexcept { lora_ = node; }
    // v0.1.232: a MeshCore node on the same radio. Only one of the two runs
    // at a time (see use_meshcore()).
    void attach_meshcore(mesh::CoreNode* node) noexcept { core_ = node; }
    // v0.1.235: the worker for this app's slow key work (the Meshtastic
    // public key, the MeshCore identity); the inline one by default.
    void attach_worker(mesh::Worker& worker) noexcept { worker_ = &worker; }
    void attach_nfc(Nfc* nfc) noexcept { nfc_ = nfc; }
    // Device builds show a short first-run setup when the app first opens.
    void set_first_run_setup(bool on) noexcept { setup_enabled_ = on; }

    Lora lora_state() const noexcept {
        if (!lora_ && !core_) return Lora::absent;
        if (!saved_.lora) return Lora::off;
        if (use_meshcore()) {
            if (core_->running()) return Lora::on;
            return core_failed_ ? Lora::failed : Lora::off;
        }
        if (!lora_ || !saved_.settings.meshtastic.set()) return Lora::no_region;
        if (lora_->running()) return Lora::on;
        return lora_failed_ ? Lora::failed : Lora::off;
    }
    // Bluetooth and LoRa status chips for a device status row (markup).
    void status_line(char* out, std::size_t size) const noexcept { status_chips(out, size); }
    // Short LoRa status for a device header.
    void lora_badge(char* out, std::size_t size) const noexcept {
        switch (lora_state()) {
            case Lora::on: fit(out, size, "LORA ON"); break;
            case Lora::no_region: fit(out, size, "LORA SET UP"); break;
            case Lora::failed: fit(out, size, "LORA ERROR"); break;
            default: fit(out, size, "LORA OFF"); break;
        }
    }
    // Which network the LoRa radio runs: MeshCore when chosen ("LoRa uses"),
    // or when it is the only one set up; Meshtastic otherwise.
    bool use_meshcore() const noexcept {
        if (!core_ || !saved_.settings.meshcore.set()) return false;
        return saved_.meshcore || !lora_ || !saved_.settings.meshtastic.set();
    }
    // This device's MeshCore public key once made (all zero before).
    const mesh::ed25519::PublicKey& meshcore_key() const noexcept { return core_pub_; }
    // This device's Meshtastic node number, derived from its device ID.
    std::uint32_t node_number() const noexcept { return node_from(saved_.id); }
    static std::uint32_t node_from(const DeviceId& id) noexcept {
        for (std::size_t at = 0; at + 4 <= id.size(); at += 4) {
            const std::uint32_t n = std::uint32_t{id[at]} | std::uint32_t{id[at + 1]} << 8 |
                                    std::uint32_t{id[at + 2]} << 16 | std::uint32_t{id[at + 3]} << 24;
            if (mesh::valid_node(n)) return n;
        }
        return 0;
    }
    // Shows what a join link offers, exactly as if read from a tag.
    bool offer_join(std::string_view url) noexcept {
        const auto j = parse_join_url(url);
        if (!j) return false;
        offer_ = *j;
        view_ = View::tag;
        tag_stage_ = TagStage::offer;
        active_ = true;
        return true;
    }
    TagStage tag_stage() const noexcept { return tag_stage_; }
    // Hashtag channel chats (v0.1.234): fifteen 0xFF bytes, then 0xFE down
    // to 0xFB for slots 1-4; slot 0 is Everyone (all 0xFF).
    static constexpr std::size_t core_channels = mesh::CoreNode::channels_capacity - 1;
    static DeviceId channel_id(std::size_t slot) noexcept {
        DeviceId v{};
        v.fill(0xff);
        v[15] = static_cast<std::uint8_t>(0xff - slot);
        return v;
    }
    static bool is_channel(const DeviceId& id) noexcept {
        for (std::size_t i = 0; i < 15; ++i)
            if (id[i] != 0xff) return false;
        return id[15] >= 0xff - core_channels;
    }
    static std::size_t channel_slot(const DeviceId& id) noexcept { return 0xffu - id[15]; }
    // The joined hashtag channels the list shows (MeshCore only).
    std::size_t hashtag_count() const noexcept {
        if (!use_meshcore()) return 0;
        std::size_t n = 0;
        for (const auto& c : hashtags_) n += !c.card.name.empty();
        return n;
    }
    // The k-th joined hashtag channel's slot (1..4).
    std::size_t hashtag_slot(std::size_t k) const noexcept {
        for (std::size_t i = 0; i < hashtags_.size(); ++i)
            if (!hashtags_[i].card.name.empty() && k-- == 0) return i + 1;
        return 0;
    }
    const Contact* channel_contact(const DeviceId& id) const noexcept {
        const auto slot = channel_slot(id);
        if (slot == 0) return &everyone_;
        if (slot > hashtags_.size() || hashtags_[slot - 1].card.name.empty()) return nullptr;
        return &hashtags_[slot - 1];
    }
    static const DeviceId& everyone_id() noexcept {
        static const DeviceId id = [] {
            DeviceId v{};
            v.fill(0xff);
            return v;
        }();
        return id;
    }

    // Rows the host shows (title and hint included): 13 on the T-Deck Plus,
    // 8 legible rows on the Pager.
    void set_rows(std::size_t rows) noexcept { rows_ = rows < 4 ? 4 : rows > 15 ? 15 : rows; }
    std::size_t rows() const noexcept { return rows_; }

    bool active() const noexcept { return active_; }
    void show() noexcept {
        active_ = true;
        if (setup_enabled_ && begun_ && !saved_.setup_done && view_ == View::list) start_setup();
    }
    void hide() noexcept {
        if (stage_ != Stage::idle) end_pairing();
        stop_tag();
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
    std::uint32_t attention() const noexcept { return arrivals_ + codes_ + wakes_; }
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
        if (is_channel(c.card.id)) return Match::same;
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
        // v0.1.236: an SD card went in or came out; this rebuilds the app.
        if (store_->identity_waiting() && change_identity()) return;
        if (!begun_) begin();
        if (store_->identity() != where_) {  // a card that could not be read went in or out
            where_ = store_->identity();
            if (where_ == Identity::card_unreadable) note("Could not read the SD card identity.", View::list);
        }
        Event e{};
        for (unsigned i = 0; i < 8 && link_->poll(e); ++i) handle(e);
        pairing_timers();
        if (in_flight_ && now_ - in_flight_since_ >= send_guard_ms) {
            bt_result(in_flight_, false, Failure::timeout);
            in_flight_ = 0;
        }
        service_lora();
        service_tag();
        if ((power_ == Power::on && !in_flight_) || lora_running()) send_next();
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
            case View::setup: setup_input(key, c); break;
            case View::network: network_input(key); break;
            case View::tag: tag_input(key, lower); break;
            case View::nearby: nearby_input(key); break;
            case View::channels: channels_input(key, lower); break;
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
            case View::setup: draw_setup(page); break;
            case View::network: draw_network_view(page); break;
            case View::tag: draw_tag(page); break;
            case View::nearby: draw_nearby(page); break;
            case View::channels: draw_channels(page); break;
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
        // Markup (chips, icons, colour) dropped: text exactly as a reader sees it.
        for (std::size_t i = 0; i < rows.size(); ++i) {
            rows[i].fill(0);
            ui::plain(screen.rows[i].text.data(), rows[i].data(), rows[i].size());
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
    enum class Item : std::uint8_t { contact, pair, settings, power, extra, extra2, everyone, network, hashtag };

    // ---- lifecycle ---------------------------------------------------------
    void begin() noexcept {
        begun_ = true;
        where_ = store_->identity();
        Saved loaded{};
        const auto read = store_->load(loaded);
        switch (read) {
            case StoreRead::ok: saved_ = loaded; break;
            case StoreRead::empty: break;
            case StoreRead::corrupt: note("Saved contacts were damaged; not loaded.", View::list); break;
            case StoreRead::error:
                store_ok_ = false;
                note("Device storage unavailable.", View::list);
                break;
        }
        if (saved_.bluetooth) power_on();
        if (lora_ || nfc_ || setup_enabled_) ensure_identity();
        everyone_.card.id = everyone_id();
        everyone_.card.name.assign("Everyone");
        everyone_.card.node = mesh::meshtastic::broadcast;
        if (active_ && setup_enabled_ && !saved_.setup_done) start_setup();
        if (switched_) {
            switched_ = false;
            ++wakes_;  // lights a dark screen: the user sees who they are now
            if (where_ == Identity::card)
                note(read == StoreRead::empty ? "New SD card: starting a new identity." : "Now using the identity on this SD card.",
                     View::list);
            else
                note(where_ == Identity::card_unreadable ? "Could not read the SD card identity."
                                                         : "SD card out: using the base identity.",
                     View::list);
        }
    }

    // ---- identity change (v0.1.236) -------------------------------------------
    // Waits while key work is out on the worker (well under a second), then
    // saves what the radios learned, stops them and forgets what they hold,
    // switches the store and rebuilds the app from the new identity. Returns
    // true once switched.
    bool change_identity() noexcept {
        if (begun_) {
            if (pub_job_.busy() || core_job_.busy() || (lora_ && lora_->working()) || (core_ && core_->working()))
                return false;
            if (lora_ && lora_->running() && lora_->pki() && peers_restored_ && lora_->key_epoch() != peers_epoch_)
                save_peers();
            if (core_ && core_restored_ && core_->epoch() != core_epoch_) save_core();
            if (lora_) (void)lora_->forget_identity();
            if (core_) (void)core_->forget_identity();
            stop_tag();
            power_off();
        }
        store_->switch_identity();
        if (begun_) rebuild();
        return true;
    }
    // A fresh app with the same device parts; begin() runs on the next
    // service(). App has no const or reference members, so this object
    // stays valid to use after the rebuild.
    void rebuild() noexcept {
        auto* link = link_;
        auto* store = store_;
        const auto model = model_;
        const auto firmware = firmware_;
        const auto keys = keys_;
        const bool active = active_, setup = setup_enabled_;
        const char* extra = extra_;
        const char* extra2 = extra2_;
        const auto rows = rows_;
        auto* lora = lora_;
        auto* core = core_;
        auto* nfc = nfc_;
        auto* worker = worker_;
        const auto arrivals = arrivals_, codes = codes_, wakes = wakes_;
        const auto now = now_;
        this->~App();
        new (this) App(*link, *store, model, firmware, keys);
        active_ = active;
        setup_enabled_ = setup;
        extra_ = extra;
        extra2_ = extra2;
        rows_ = rows;
        lora_ = lora;
        core_ = core;
        nfc_ = nfc;
        worker_ = worker;
        arrivals_ = arrivals;
        codes_ = codes;
        wakes_ = wakes;
        now_ = now;
        switched_ = true;
    }

    void power_on() noexcept {
        if (power_ == Power::on || power_ == Power::starting) return;
        power_ = link_->start() ? Power::starting : Power::failed;
        if (power_ == Power::failed) note("Bluetooth could not start.", View::list);
    }
    void power_off() noexcept {
        if (stage_ != Stage::idle) end_pairing();
        if (in_flight_) {
            chat_.not_delivered(in_flight_, Failure::link_lost, now_);
            in_flight_ = 0;
        }
        link_->stop();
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
        if (!store_->save(saved_)) note("Could not save contacts.", View::list);
    }
    // A short message shown on one screen for a few seconds.
    void note(const char* text) noexcept { note(text, view_); }
    void note(const char* text, View where) noexcept {
        notice_ = text;
        notice_view_ = where;
        notice_until_ = now_ + notice_ms;
    }
    // note() keeps the pointer, so composed text is copied here first.
    void note_copy(const char* text, View where) noexcept {
        fit(note_text_.data(), note_text_.size(), "%s", text);
        note(note_text_.data(), where);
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
        c.node = node_number();
        if (core_key_ready_) c.meshcore_key = core_pub_;
        return c;
    }
    void publish() noexcept {
        if (power_ == Power::on && saved_.has_identity) link_->publish(self_card());
    }
    void trust() noexcept {
        if (power_ != Power::on) return;
        std::array<Address, ContactBook::capacity> peers{};
        std::size_t n = 0;
        for (std::size_t i = 0; i < saved_.book.size(); ++i)
            if (saved_.book.at(i)->paired()) peers[n++] = saved_.book.at(i)->address;
        link_->trust(peers.data(), n);
    }

    // First start: a random device ID from the running radio's RNG and a
    // readable default name built from the Bluetooth address.
    void ensure_identity() noexcept {
        if (saved_.has_identity) return;
        DeviceId id{};
        if (!link_->random(id.data(), id.size()) || is_zero(id)) {
            note("Could not create a device ID.");
            return;
        }
        // A name chosen in setup (before the radio could make an ID) is kept.
        if (saved_.name.empty()) {
            char name[name_max + 1];
            const std::uint8_t hi = self_.empty() ? id[1] : self_.bytes[1], lo = self_.empty() ? id[0] : self_.bytes[0];
            fit(name, sizeof name, "%s %02X%02X",
                model_ == Model::tdeck_plus ? "T-Deck" : model_ == Model::pager ? "Pager" : "Meshable", hi, lo);
            saved_.name.assign(name);
        }
        saved_.id = id;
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
                    link_->confirm(e.peer, false);  // not ours to answer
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
                bt_result(e.value, true, Failure::none);
                break;
            case EventKind::not_delivered:
                if (e.value == in_flight_) in_flight_ = 0;
                bt_result(e.value, false, e.failure);
                break;
        }
    }

    void received(const Event& e) noexcept {
        auto* c = saved_.book.find(e.peer);
        if (!c) return;  // the link only accepts trusted peers; never show strangers
        const auto id = c->card.id;
        if (saved_.book.refresh(*c, e.frame.sender)) persist();
        chat_.reachable(id, now_);
        if (repeated(id, e.frame.text)) return;  // the same message also came over LoRa
        if (chat_.receive(id, e.frame, now_) == Chat::Arrival::added) ++arrivals_;
    }

    struct Route {
        bool bluetooth{}, lora{};
    };
    bool mt_running() const noexcept { return lora_ && lora_->running(); }
    bool mc_running() const noexcept { return core_ && core_->running(); }
    bool lora_running() const noexcept { return mt_running() || mc_running(); }
    // LoRa can carry a message to this contact on the network running now.
    bool lora_reaches(const Contact& c) const noexcept {
        if (mc_running()) return c.card.has_meshcore_key();
        return mt_running() && c.card.node && c.card.node != mesh::meshtastic::broadcast;
    }
    // A 2.4 GHz region on a radio that cannot use it (SX1262) is refused at
    // the picker rather than ending in LORA ERROR.
    bool region_usable(std::uint8_t code) const noexcept {
        if (!lora_ || lora_->supports_wide()) return true;
        const auto* f = mesh::meshtastic::radio_facts(code);
        return !f || !f->wide;
    }
    Route route_for(const Contact& c) const noexcept {
        Route r{};
        const bool bt = c.paired() && power_ == Power::on;
        const bool lo = lora_reaches(c);
        if (is_channel(c.card.id)) {
            r.lora = lora_running();
            return r;
        }
        switch (c.via) {
            case Via::bluetooth: r.bluetooth = bt; break;
            case Via::meshtastic: r.lora = lo; break;
            case Via::all:
                r.bluetooth = bt;
                r.lora = lo;
                break;
            case Via::automatic:
                if (bt) r.bluetooth = true;
                else r.lora = lo;
                break;
        }
        return r;
    }
    static std::uint32_t packet_id(std::uint64_t id) noexcept {
        const auto low = static_cast<std::uint32_t>(id);
        return low ? low : static_cast<std::uint32_t>(id >> 32) | 1u;
    }

    void send_next() noexcept {
        const auto* entry = chat_.due(now_);
        if (!entry) return;
        const bool channel = is_channel(entry->peer);
        const auto* c = channel ? channel_contact(entry->peer) : saved_.book.find(entry->peer);
        if (!c) return;
        const auto token = entry->token;
        const auto route = route_for(*c);
        if (route.bluetooth && in_flight_) return;  // one Bluetooth message at a time
        if (!route.bluetooth && !route.lora) {
            // Nothing can carry it now. Bluetooth-only contacts keep the old
            // behaviour: they wait while Bluetooth is off (no attempt made).
            if (power_ != Power::on && !lora_running()) return;
            if (c->paired() && c->via != Via::meshtastic && power_ != Power::on) return;
            chat_.attempt(token);
            chat_.not_delivered(token, Failure::out_of_range, now_);
            return;
        }
        if (!entry->id) {
            std::uint64_t id = 0;
            if (!link_->random(reinterpret_cast<std::uint8_t*>(&id), sizeof id) || !id ||
                !chat_.assign(token, id)) {
                chat_.not_delivered(token, Failure::busy, now_);
                return;
            }
        }
        Pending pend{token, false, false, c->via == Via::automatic && !channel};
        chat_.attempt(token);
        if (route.bluetooth) {
            Frame f{};
            f.id = entry->id;
            f.text = entry->text;
            f.sender = saved_.settings;
            if (link_->send(c->address, f, token)) {
                in_flight_ = token;
                in_flight_since_ = now_;
                pend.bt = true;
            }
        }
        if (route.lora && send_lora(*c, *entry)) pend.lora = true;
        if (!pend.bt && !pend.lora) {
            chat_.not_delivered(token, Failure::busy, now_);
            return;
        }
        remember(pend);
    }
    bool send_lora(const Contact& c, const Entry& entry) noexcept {
        if (mc_running()) {
            if (is_channel(c.card.id))
                return core_->send_channel(channel_slot(c.card.id), entry.text.chars.data(), entry.token);
            if (!c.card.has_meshcore_key()) return false;
            return core_->send_text(c.card.meshcore_key, entry.text.chars.data(), entry.token);
        }
        return lora_ && lora_->send_text(c.card.id == everyone_id() ? mesh::meshtastic::broadcast : c.card.node,
                                         entry.text.chars.data(), packet_id(entry.id), entry.token);
    }

    // Outstanding sends per message: delivered when either path succeeds,
    // failed only when every path tried has failed.
    struct Pending {
        std::uint32_t token{};
        bool bt{}, lora{}, fallback{};
    };
    // Index of the outstanding record for a token; pending_.size() if none.
    std::size_t pending_index(std::uint32_t token) const noexcept {
        for (std::size_t i = 0; i < pending_.size(); ++i)
            if (token && pending_[i].token == token) return i;
        return pending_.size();
    }
    void forget_pending(std::size_t i) noexcept {
        pending_[i].token = 0;
        pending_[i].bt = pending_[i].lora = pending_[i].fallback = false;
    }
    void remember(const Pending& p) noexcept {
        auto i = pending_index(p.token);
        if (i == pending_.size()) i = pending_index_free();
        pending_[i] = p;
    }
    std::size_t pending_index_free() const noexcept {
        for (std::size_t i = 0; i < pending_.size(); ++i)
            if (!pending_[i].token) return i;
        return 0;  // oldest record is overwritten; its message still resolves by timeout
    }
    void bt_result(std::uint32_t token, bool ok, Failure why) noexcept {
        const auto i = pending_index(token);
        if (i == pending_.size()) {
            if (ok) chat_.delivered(token);
            else chat_.not_delivered(token, why, now_);
            return;
        }
        pending_[i].bt = false;
        if (ok) {
            chat_.delivered(token);
            forget_pending(i);
            return;
        }
        if (pending_[i].lora) return;  // still waiting for the LoRa path
        if (pending_[i].fallback && why == Failure::out_of_range) {
            // Auto: Bluetooth could not reach them; try Meshtastic now.
            const auto* e = static_cast<const Chat&>(chat_).find(token);
            const auto* c = e ? saved_.book.find(e->peer) : nullptr;
            if (c && e && lora_reaches(*c) && send_lora(*c, *e)) {
                pending_[i].lora = true;
                pending_[i].fallback = false;
                return;
            }
        }
        forget_pending(i);
        chat_.not_delivered(token, why, now_);
    }
    void lora_result(std::uint32_t token, bool ok, Failure why) noexcept {
        const auto i = pending_index(token);
        if (i == pending_.size()) {
            if (ok) chat_.delivered(token);
            else chat_.not_delivered(token, why, now_);
            return;
        }
        pending_[i].lora = false;
        if (ok) {
            chat_.delivered(token);
            forget_pending(i);
            return;
        }
        if (pending_[i].bt) return;
        forget_pending(i);
        chat_.not_delivered(token, why, now_);
    }
    // A message that already arrived from this peer within duplicate_ms.
    bool repeated(const DeviceId& peer, const MessageText& text) const noexcept {
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto* e = chat_.at(i);
            if (e->peer != peer || e->direction != Direction::incoming) continue;
            return e->text == text && now_ - e->created < duplicate_ms;
        }
        return false;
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
        if (!saved_.has_identity || !link_->discover(true)) {
            fail_pairing(Failure::none);
            return;
        }
        pair_started_ = now_;
        single_since_ = 0;
        stage(Stage::searching);
    }
    void end_pairing() noexcept {
        if (stage_ == Stage::code) link_->confirm(peer_, false);
        if (stage_ != Stage::waiting_radio) link_->discover(false);
        stage(Stage::idle);
    }
    void fail_pairing(Failure why) noexcept {
        link_->discover(false);
        failure_ = why;
        stage(Stage::failed);
    }
    void connect(const Address& peer) noexcept {
        peer_ = peer;
        if (const auto* c = candidate(peer)) peer_name_ = c->name;
        initiated_ = true;
        if (link_->pair(peer))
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
                    link_->discover(false);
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
            link_->forget(e.peer);  // not a pairing we asked for
            return;
        }
        if (e.card.id == saved_.id || is_zero(e.card.id)) {
            link_->forget(e.peer);
            fail_pairing(Failure::invalid);
            return;
        }
        const auto put = saved_.book.put(e.peer, e.card);
        if (put == ContactBook::Put::full || put == ContactBook::Put::invalid) {
            link_->forget(e.peer);
            full_ = put == ContactBook::Put::full;
            fail_pairing(put == ContactBook::Put::invalid ? Failure::invalid : Failure::none);
            return;
        }
        link_->discover(false);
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
    // The channel chat appears once LoRa has a region; "My network" whenever
    // a LoRa radio or NFC reader is attached (it replaces "My radio settings").
    bool everyone_item() const noexcept {
        return use_meshcore() || (lora_ && saved_.settings.meshtastic.set());
    }
    bool network_item() const noexcept { return lora_ || nfc_; }
    std::size_t items() const noexcept {
        return (everyone_item() ? 1 : 0) + hashtag_count() + saved_.book.size() + 3 + (extra_ ? 1 : 0) +
               (extra2_ ? 1 : 0);
    }
    Item item(std::size_t i, std::size_t& contact) const noexcept {
        if (everyone_item()) {
            if (i == 0) return Item::everyone;
            --i;
        }
        if (i < hashtag_count()) {
            contact = hashtag_slot(i);
            return Item::hashtag;
        }
        i -= hashtag_count();
        if (i < saved_.book.size()) {
            contact = i;
            return Item::contact;
        }
        i -= saved_.book.size();
        if (i < 3) return i == 0 ? Item::pair : i == 1 ? (network_item() ? Item::network : Item::settings) : Item::power;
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
            case Item::hashtag:
                selected_ = channel_id(index);
                view_ = View::chat;
                scroll_ = 0;
                chat_.read(selected_);
                break;
            case Item::everyone:
                selected_ = everyone_id();
                view_ = View::chat;
                scroll_ = 0;
                chat_.read(selected_);
                break;
            case Item::network:
                view_ = View::network;
                network_cursor_ = 0;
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
                link_->confirm(peer_, true);
                stage(Stage::accepted);
            } else if (key == Key::back || (key == Key::character && c == 'n')) {
                link_->confirm(peer_, false);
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
    const Contact* current() const noexcept {
        return is_channel(selected_) ? channel_contact(selected_) : saved_.book.find(selected_);
    }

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

    // Message, [Send by] (only with a LoRa radio), Radio settings (compare,
    // and switch when possible), Remove.
    enum class Action : std::uint8_t { message, send_by, settings, remove };
    std::size_t actions() const noexcept { return lora_ ? 4 : 3; }
    Action action(std::size_t i) const noexcept {
        if (!lora_ && i >= 1) ++i;
        return static_cast<Action>(i);
    }
    void contact_input(Key key) noexcept {
        const auto* c = current();
        if (!c || is_channel(c->card.id)) {
            view_ = View::list;
            return;
        }
        if (key == Key::up || key == Key::down) {
            move(action_, actions(), key == Key::down);
            return;
        }
        if (key == Key::back) {
            view_ = View::list;
            return;
        }
        if (key != Key::select) return;
        switch (action(action_)) {
            case Action::message:
                view_ = View::chat;
                scroll_ = 0;
                chat_.read(selected_);
                break;
            case Action::send_by: {
                auto idx = saved_.book.index_of(selected_);
                if (!idx) break;
                auto& contact = *saved_.book.at(*idx);
                contact.via = static_cast<Via>((static_cast<unsigned>(contact.via) + 1) % 4);
                persist();
                break;
            }
            case Action::settings: view_ = View::compare; break;
            case Action::remove: view_ = View::remove; break;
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
                if (power_ == Power::on && !address.empty()) link_->forget(address);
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
            case Key::back: view_ = is_channel(selected_) ? View::list : View::contact; return;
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
        if (const auto* who = current()) {
            const auto r = route_for(*who);
            if (!r.bluetooth && !r.lora) {
                if (is_channel(who->card.id)) note("LoRa is off. Message waits.");
                else if (who->paired() && power_ == Power::off) note("Bluetooth is off. Message waits.");
                else note("No way to reach them right now.");
            }
        }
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
            move(setting_, core_ ? 4 : 3, key == Key::down);
        } else if (key == Key::back) {
            view_ = network_item() ? View::network : View::list;
        } else if (key == Key::select) {
            if (setting_ == 3) {  // LoRa uses: switch between the two networks
                const bool to_core = !use_meshcore();
                if (to_core && !saved_.settings.meshcore.set()) {
                    note("Choose MeshCore settings first.", View::settings);
                } else if (!to_core && !saved_.settings.meshtastic.set()) {
                    note("Choose a Meshtastic region first.", View::settings);
                } else {
                    use_network(to_core);
                }
                return;
            }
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
                if (!region_usable(r.code)) return;  // footer explains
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
        if (!apply_settings(next)) {
            note("Those settings are not valid.");
            return;
        }
        // The network just set up is the one LoRa uses; clearing one hands
        // the radio to the other if that is set up.
        if (setting_ == 2) use_network(next.meshcore.set());
        else if (setting_ == 0) use_network(!next.meshtastic.set() && next.meshcore.set());
    }
    void use_network(bool meshcore) noexcept {
        if (saved_.meshcore == meshcore) return;
        saved_.meshcore = meshcore;
        persist();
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

    // ---- visual language (v0.1.218) ---------------------------------------
    // Section hues: each part of the app keeps one colour for its title band,
    // focus and emphasis, so people learn where they are at a glance.
    static constexpr std::uint8_t tone_home = ui::mint, tone_pair = ui::sky, tone_network = ui::violet,
                                  tone_tag = ui::pink, tone_settings = ui::amber, tone_setup = ui::cyan,
                                  tone_danger = ui::coral;
    // Title band: icon, a space, then the words.
    static void title(ui::Page& p, char icon, const char* text) noexcept {
        char t[ui::line_bytes + 1];
        fit(t, sizeof t, "%c %s", icon, text);
        p.title.set(Role::title, t);
    }
    // " [icon ]WORDS " in a coloured chip; `kind` is a ui::mk chip code.
    static std::size_t chip(char* out, std::size_t size, char kind, char icon, const char* words) noexcept {
        if (icon) fit(out, size, "%c %c %s %c", kind, icon, words, ui::mk::end);
        else fit(out, size, "%c %s %c", kind, words, ui::mk::end);
        return std::strlen(out);
    }
    // Two-letter initials in the person's own colour.
    static void avatar(char* out, std::size_t size, const char* name) noexcept {
        char two[3];
        ui::initials(name, two);
        fit(out, size, "%c%-2s%c", ui::mk::avatar(ui::hue_of(name)), two, ui::mk::end);
    }
    // An icon drawn in one hue, then back to the row's colour.
    static void tinted(char* out, std::size_t size, std::uint8_t hue, char icon) noexcept {
        fit(out, size, "%c%c%c", ui::mk::ink(hue), icon, ui::mk::end);
    }
    // Bluetooth and LoRa as status chips: green when working, amber when it
    // needs setting up, coral when broken, grey when off. Words always say it.
    void status_chips(char* out, std::size_t size) const noexcept {
        char bt[24], lo[24];
        const char bt_kind = power_ == Power::on       ? ui::mk::ok
                             : power_ == Power::failed ? ui::mk::danger
                             : power_ == Power::off    ? ui::mk::key
                                                       : ui::mk::warn;
        chip(bt, sizeof bt, bt_kind, ui::ic::bt,
             power_ == Power::on       ? "BT ON"
             : power_ == Power::failed ? "BT ERROR"
             : power_ == Power::off    ? "BT OFF"
                                       : "BT ...");
        if (!lora_) {
            fit(out, size, "%s", bt);
            return;
        }
        const auto ls = lora_state();
        const char lo_kind = ls == Lora::on          ? ui::mk::ok
                             : ls == Lora::failed    ? ui::mk::danger
                             : ls == Lora::no_region ? ui::mk::warn
                                                     : ui::mk::key;
        char words[16];
        lora_badge(words, sizeof words);
        chip(lo, sizeof lo, lo_kind, ui::ic::lora, words);
        fit(out, size, "%s %s", bt, lo);
    }
    // A notice as amber text, wrapped to as many rows as it needs.
    static void warn_lines(ui::Page& p, const char* text) noexcept { ui::para(p, Role::warn, text); }
    // Count badge for unread messages ("3 new"), right-aligned by the caller.
    static void unread_chip(char* out, std::size_t size, std::size_t n) noexcept {
        if (!n) {
            if (size) out[0] = 0;
            return;
        }
        char words[12];
        fit(words, sizeof words, "%u new", static_cast<unsigned>(n > 99 ? 99 : n));
        chip(out, size, ui::mk::danger, 0, words);
    }
    // One list row: focus mark, then `left`, with `right` at the far edge.
    static std::size_t row(ui::Page& p, bool focus, const char* left, const char* right) noexcept {
        char text[ui::line_bytes + 1], edge[32];
        fit(text, sizeof text, "%c %s", focus ? '>' : ' ', left);
        fit(edge, sizeof edge, "%s%s", right ? right : "", right && *right ? " " : "");  // one column clear of the edge
        ui::Line l{};
        ui::spread(l, focus ? Role::focus : Role::text, text, edge);
        return p.add(l.role, l.text.data());
    }
    // A menu row with a coloured icon.
    static std::size_t menu(ui::Page& p, bool focus, std::uint8_t hue, char icon, const char* words) noexcept {
        char left[ui::line_bytes + 1], ic[4];
        tinted(ic, sizeof ic, hue, icon);
        fit(left, sizeof left, "%s %s", ic, words);
        return row(p, focus, left, nullptr);
    }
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
        p.tone = tone_home;
        title(p, ui::ic::people, lora_ ? "Contacts" : "Bluetooth contacts");
        if (lora_) {
            char chips[ui::line_bytes + 1];
            status_chips(chips, sizeof chips);
            p.add(Role::text, chips);
        } else {
            p.add(power_ == Power::on ? Role::strong : power_ == Power::failed ? Role::warn : Role::text,
                  power_ == Power::on         ? "Bluetooth ON - contacts can reach you"
                  : power_ == Power::starting ? "Bluetooth starting..."
                  : power_ == Power::failed   ? "Bluetooth failed - restart the device"
                                              : "Bluetooth OFF");
        }
        if (const auto* n = notice()) warn_lines(p, n);
        else if (!saved_.book.size()) p.add(Role::muted, nfc_ ? "No contacts yet. Pair or tap a tag." : "No contacts yet. Pair one below.");
        else p.gap();
        const std::size_t count = items();
        const std::size_t cursor = cursor_ < count ? cursor_ : count - 1;
        for (std::size_t i = 0; i < count; ++i) {
            const bool focus = i == cursor;
            std::size_t index = 0, at = ui::Page::none;
            char left[ui::line_bytes + 1], right[24];
            switch (item(i, index)) {
                case Item::contact: {
                    // Initials in their colour, name, how they can be reached, unread count.
                    const auto& c = *saved_.book.at(index);
                    char face[8], via[12];
                    avatar(face, sizeof face, c.card.name.chars.data());
                    fit(via, sizeof via, "%c%s%s%s%c", ui::mk::ink_muted, c.paired() ? " " : "",
                        c.paired() ? "\x80" : "", lora_ && c.card.node ? " \x81" : "", ui::mk::end);
                    fit(left, sizeof left, "%s %s%s%s", face, c.card.name.chars.data(), via,
                        any_mismatch(c) ? " !" : "");
                    unread_chip(right, sizeof right, chat_.unread(c.card.id));
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::pair: at = menu(p, focus, ui::sky, ui::ic::plus, "Pair a nearby device"); break;
                case Item::settings: at = menu(p, focus, ui::amber, ui::ic::gear, "My radio settings"); break;
                case Item::network: at = menu(p, focus, ui::violet, ui::ic::lora, "My network and tags"); break;
                case Item::everyone: {
                    // The channel: # and a globe (public) or a lock (private), in violet.
                    fit(left, sizeof left, "%c%c%c%c %s", ui::mk::avatar(ui::violet), ui::ic::hash,
                        saved_.channel.public_key() ? ui::ic::globe : ui::ic::lock, ui::mk::end, channel_label());
                    unread_chip(right, sizeof right, chat_.unread(everyone_id()));
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::hashtag: {
                    // A hashtag channel: # in violet, then its name.
                    const auto& hc = hashtags_[index - 1];
                    fit(left, sizeof left, "%c%c%c %s", ui::mk::avatar(ui::violet), ui::ic::hash, ui::mk::end,
                        hc.card.name.chars.data());
                    unread_chip(right, sizeof right, chat_.unread(hc.card.id));
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::power:
                    at = menu(p, focus, ui::sky, ui::ic::bt,
                              power_ == Power::off || power_ == Power::failed ? "Turn Bluetooth on" : "Turn Bluetooth off");
                    break;
                case Item::extra: at = menu(p, focus, ui::amber, ui::ic::tools, extra_); break;
                case Item::extra2: at = menu(p, focus, ui::amber, ui::ic::note, extra2_); break;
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
        p.tone = tone_pair;
        title(p, ui::ic::bt, "Pair a nearby device");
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
                    ui::addf(p, Role::strong, "%c Searching...", ui::ic::clock);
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
                // The code as one large chip, centred: the thing to compare.
                ui::addf(p, Role::text, "              %c %03u %03u %c", ui::mk::info,
                         static_cast<unsigned>(code_ / 1000), static_cast<unsigned>(code_ % 1000), ui::mk::end);
                p.gap();
                p.add(Role::warn, "Only say yes if both codes match.");
                fit(text, sizeof text, "Y or %s: yes   N or %s: no", keys_.select, keys_.back);
                hint(p, text);
                return;
            case Stage::accepted:
                ui::addf(p, Role::strong, "%c Code confirmed.", ui::ic::check);
                p.gap();
                p.add(Role::text, "Confirm the code on the other device.");
                break;
            case Stage::done:
                ui::addf(p, Role::text, "%c%c%c Paired with %s.", ui::mk::ink_ok, ui::ic::check, ui::mk::end,
                         peer_name_.chars.data());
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
        p.tone = differ ? tone_settings : tone_pair;
        fit(text, sizeof text, "%s: %s", differ ? "Settings differ" : "Settings", c->card.name.chars.data());
        title(p, differ ? ui::ic::alert : ui::ic::gear, text);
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
        // Their own colour runs through their screens.
        p.tone = ui::hue_of(c->card.name.chars.data());
        title(p, ui::ic::person, c->card.name.chars.data());
        // Actions first, so the primary one is always in view.
        for (std::size_t i = 0; i < actions(); ++i) {
            const bool focus = i == action_;
            std::size_t at = 0;
            char words[40];
            switch (action(i)) {
                case Action::message: at = menu(p, focus, p.tone, ui::ic::chat, "Message"); break;
                case Action::send_by:
                    fit(words, sizeof words, "Send by: %s", via_name(c->via));
                    at = menu(p, focus, ui::violet, ui::ic::send, words);
                    break;
                case Action::settings:
                    at = menu(p, focus, ui::amber, ui::ic::gear,
                              can_adopt(*c) ? "Switch to their settings" : "Radio settings");
                    break;
                case Action::remove: at = menu(p, focus, ui::coral, ui::ic::cross, "Remove contact"); break;
            }
            if (focus) p.anchor = at;
        }
        p.gap();
        const auto mt = match(*c, Network::meshtastic), mc = match(*c, Network::meshcore);
        // Someone known only from one network (a message or an advert) shows
        // only that network; paired devices show both.
        const bool show_mt = c->paired() || c->card.node, show_mc = c->paired() || c->card.has_meshcore_key();
        if (show_mt)
            ui::addf(p, *match_text(mt) == '!' ? Role::warn : Role::text, "Meshtastic: %s", match_text(mt));
        if (show_mc)
            ui::addf(p, *match_text(mc) == '!' ? Role::warn : Role::text, "MeshCore: %s", match_text(mc));
        if (c->paired())
            ui::addf(p, Role::muted, "%s, Meshable %u.%u.%u, paired", model_name(c->card.model),
                     static_cast<unsigned>(c->card.firmware.major), static_cast<unsigned>(c->card.firmware.minor),
                     static_cast<unsigned>(c->card.firmware.patch));
        else if (c->card.model == Model::unknown && (c->card.node || c->card.has_meshcore_key()))
            ui::addf(p, Role::muted, "%s node, not paired", c->card.node ? "Meshtastic" : "MeshCore");
        else
            ui::addf(p, Role::muted, "%s, not paired", model_name(c->card.model));
        if (core_ && c->card.has_meshcore_key()) {
            const auto& k = c->card.meshcore_key;
            ui::addf(p, Role::muted, "MeshCore ID %02X%02X%02X%02X", k[0], k[1], k[2], k[3]);
            // How messages to them travel (v0.1.234), once a route is learned.
            if (const auto* pe = mc_running() ? core_->find(k) : nullptr) {
                const unsigned hops = pe->out_len & 63u;
                if (!pe->route_known()) p.add(Role::muted, "Route: not learned yet");
                else if (!hops) p.add(Role::text, "Route: in range, direct");
                else ui::addf(p, Role::text, "Route: %u hop%s via repeaters", hops, hops == 1 ? "" : "s");
            }
            if (mc_running()) p.add(Role::strong, "Private: only they can read messages");
        }
        if (lora_ && c->card.node && !mc_running()) {
            char id[10];
            mesh::meshtastic::node_id(c->card.node, id);
            ui::addf(p, Role::muted, "Meshtastic ID %s", id);
            // v0.1.222: direct messages are private once their key is known.
            if (lora_->pki())
                p.add(private_to(*c) ? Role::strong : Role::muted,
                      private_to(*c) ? "Private: only they can read messages"
                                     : "Private once their device answers");
        }
        if (const auto* text = notice()) p.add_footer(Role::warn, text);
        else if (const auto u = chat_.unread(c->card.id)) {
            char unread[40], words[24];
            fit(words, sizeof words, "%u new message%s", static_cast<unsigned>(u), u == 1 ? "" : "s");
            chip(unread, sizeof unread, ui::mk::danger, ui::ic::chat, words);
            p.add_footer(Role::text, unread);
        }
        keys_hint(p, "choose");
    }

    void draw_remove(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        p.tone = tone_danger;
        fit(text, sizeof text, "Remove %s?", c->card.name.chars.data());
        title(p, ui::ic::alert, text);
        p.scroll = text_scroll();
        p.gap();
        p.add(Role::warn, "Deletes the contact, the Bluetooth");
        p.add(Role::warn, "pairing and your chat with them.");
        p.add(Role::muted, "They keep you until they remove you.");
        fit(text, sizeof text, "Y: remove   N or %s: keep", keys_.back);
        hint(p, text);
    }

    // Delivery state beside my last bubble row: an icon, plus words when it
    // needs attention ("waiting", "not sent").
    static void status_mark(const Entry& e, char* out, std::size_t size) noexcept {
        switch (e.status) {
            case Status::delivered: fit(out, size, " %c%c%c", ui::mk::ink_ok, ui::ic::checks, ui::mk::end); return;
            case Status::sending: fit(out, size, " %c%c%c", ui::mk::ink_muted, ui::ic::clock, ui::mk::end); return;
            case Status::waiting:
                fit(out, size, " %c%c waiting%c", ui::mk::ink(ui::amber), ui::ic::clock, ui::mk::end);
                return;
            case Status::failed:
                fit(out, size, " %c%c not sent%c", ui::mk::ink_danger, ui::ic::alert, ui::mk::end);
                return;
            case Status::received: break;
        }
        if (size) out[0] = 0;
    }

    // One message as a chat bubble: mine on the right in the section tint,
    // theirs on the left. Words wrap at 28 columns; the bubble is a rectangle
    // as wide as its longest row. Channel messages keep "Name:" in that
    // sender's colour.
    static constexpr std::size_t bubble_cols = 27;  // leaves room for " ! not sent" and the edge
    struct Wrapped {
        std::array<std::array<char, ui::line_bytes + 1>, 8> rows{};
        std::size_t count{};
    };
    static void wrap(const Entry& e, bool channel, Wrapped& out) noexcept {
        char lines[8][bubble_cols + 1]{};
        std::size_t nl = 0, widest = 0;
        const char* t = e.text.chars.data();
        while (*t && nl < 8) {
            while (*t == ' ') ++t;
            if (!*t) break;
            const std::size_t len = std::strlen(t);
            std::size_t take = len;
            if (len > bubble_cols) {
                take = bubble_cols;
                while (take > 0 && t[take] != ' ') --take;
                if (take == 0) take = bubble_cols;
            }
            std::memcpy(lines[nl], t, take);
            lines[nl][take] = 0;
            widest = take > widest ? take : widest;
            ++nl;
            t += take;
        }
        if (!nl) nl = 1;
        const bool mine = e.direction == Direction::outgoing;
        char mark[24];
        status_mark(e, mark, sizeof mark);
        const std::size_t mark_cols = ui::visible(mark);
        // Sender prefix in channel messages ("Alex: ..."): coloured on the first row.
        std::size_t prefix = 0;
        if (channel && !mine)
            if (const char* colon = std::strstr(lines[0], ": ")) prefix = static_cast<std::size_t>(colon - lines[0]) + 1;
        for (std::size_t k = 0; k < nl; ++k) {
            const char code = mine ? ui::mk::out : ui::mk::in;
            char body[ui::line_bytes + 1]{};
            std::size_t b = 0;
            body[b++] = code;
            if (k == 0) body[b++] = code;  // first row of the message
            body[b++] = ' ';
            const std::size_t len = std::strlen(lines[k]);
            for (std::size_t i = 0; i < len; ++i) {
                if (k == 0 && prefix && i == 0) {
                    char sender[bubble_cols + 1]{};
                    std::memcpy(sender, lines[0], prefix - 1);
                    body[b++] = ui::mk::ink(ui::hue_of(sender));
                }
                body[b++] = lines[k][i];
                if (k == 0 && prefix && i + 1 == prefix) body[b++] = ui::mk::ink_text;
            }
            for (std::size_t i = len; i < widest; ++i) body[b++] = ' ';
            body[b++] = ' ';
            body[b++] = ui::mk::end;
            if (k + 1 == nl) body[b++] = ui::mk::end;  // last row of the message
            auto& row = out.rows[out.count];
            if (mine) {
                // Right-aligned: the delivery mark sits beside the last row.
                const std::size_t width = widest + 2 + mark_cols + 1, pad = width < ui::page_cols ? ui::page_cols - width : 0;
                fit(row.data(), row.size(), "%*s%s%s", static_cast<int>(pad), "", body,
                    k + 1 == nl ? mark : "");
            } else {
                fit(row.data(), row.size(), "%s", body);
            }
            ++out.count;
            if (out.count == out.rows.size()) return;
        }
    }

    void draw_chat(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        const bool channel = is_channel(c->card.id);
        if (channel) {
            p.tone = tone_network;
            if (c->card.id == everyone_id()) fit(text, sizeof text, "%s - everyone nearby", channel_label());
            else fit(text, sizeof text, "%s - topic channel", c->card.name.chars.data());
            title(p, ui::ic::hash, text);
        } else {
            p.tone = ui::hue_of(c->card.name.chars.data());
            fit(text, sizeof text, "%s%s", c->card.name.chars.data(), any_mismatch(*c) ? "   ! LoRa settings differ" : "");
            title(p, private_to(*c) ? ui::ic::lock : ui::ic::chat, text);  // lock: private over LoRa
        }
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
            wrap(*e, channel, w);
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
            wrap(*e, channel, w);
            for (std::size_t k = i == first ? drop : 0; k < w.count; ++k) p.add(Role::text, w.rows[k].data());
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
        } else if (is_channel(c->card.id) && c->card.id != everyone_id()) {
            if (!lora_running()) p.add_footer(Role::warn, "LoRa is off - set your region first");
            else p.add_footer(Role::muted, "Anyone who knows the name can read");
        } else if (c->card.id == everyone_id()) {
            if (!lora_running()) p.add_footer(Role::warn, "LoRa is off - set your region first");
            else if (saved_.channel.public_key()) p.add_footer(Role::muted, "Public: anyone nearby can read this");
        } else if (!route_for(*c).bluetooth && !route_for(*c).lora) {
            p.add_footer(Role::warn, c->paired() && power_ != Power::on ? "Bluetooth is off - turn it on to send"
                                                                       : "Not reachable now - message waits");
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
        p.tone = tone_settings;
        title(p, ui::ic::gear, "My radio settings");
        char text[40];
        const auto* r = meshtastic::region(s.meshtastic.region);
        describe(s.meshcore, text, sizeof text);
        const char* mc = text;
        for (const auto& preset : meshcore::presets)
            if (preset.settings == s.meshcore) mc = preset.name;
        const std::size_t items = core_ ? 4 : 3;
        for (std::size_t i = 0; i < items; ++i) {
            const bool focus = setting_ == i;
            const char mark = focus ? '>' : ' ';
            const auto role = focus ? Role::focus : Role::text;
            const auto at = i == 0   ? ui::addf(p, role, "%c Meshtastic region: %s", mark, r ? r->name : "Not set")
                            : i == 1 ? ui::addf(p, role, "%c Meshtastic preset: %s", mark,
                                                r ? meshtastic::preset_name(s.meshtastic.preset) : "-")
                            : i == 2 ? ui::addf(p, role, "%c MeshCore: %s", mark, mc)
                                     : ui::addf(p, focus ? Role::focus : Role::strong, "%c LoRa uses: %s", mark,
                                                use_meshcore() ? "MeshCore" : "Meshtastic");
            if (focus) p.anchor = at;
        }
        p.gap();
        if (const auto* n = notice()) warn_lines(p, n);
        if (where_ == Identity::card) p.add(Role::muted, "Identity: on this SD card");
        else if (where_ == Identity::card_unreadable) p.add(Role::warn, "SD card identity unreadable");
        p.add(Role::muted, "Choose the region where you are.");
        p.add(Role::muted, "Contacts see changes when you next");
        p.add(Role::muted, "message them.");
        if (!lora_ && !core_) p.add(Role::muted, "LoRa sending is not in this version.");
        else if (mc_running()) {
            char f[16];
            mhz(core_->params().frequency_hz / 1000, f, sizeof f);
            ui::addf(p, Role::muted, "LoRa on: MeshCore %s MHz", f);
        } else if (const auto* lp = mt_running() ? &lora_->params() : nullptr) {
            char f[16];
            mhz(lp->frequency_hz / 1000, f, sizeof f);
            ui::addf(p, Role::muted, "LoRa on: %s MHz, slot %u", f, static_cast<unsigned>(lp->slot));
        }
        keys_hint(p, "change");
    }

    void draw_pick(ui::Page& p) const noexcept {
        const auto count = choices();
        const char* titles[] = {"Meshtastic region", "Meshtastic preset", "MeshCore settings"};
        p.tone = tone_settings;
        title(p, ui::ic::gear, titles[setting_]);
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
            fit(text, sizeof text, "%s-%s MHz%s", lo, hi,
                !region_usable(reg.code) ? " - not on this radio" : reg.licensed ? " - license needed" : "");
            p.add_footer(reg.licensed || !region_usable(reg.code) ? Role::warn : Role::muted, text);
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


    Name shown_name(const Contact& c) const noexcept {
        return is_channel(c.card.id) ? Name{} : c.card.name;
    }
    const char* channel_label() const noexcept {
        if (use_meshcore()) return "Public";
        return mesh::meshtastic::effective_name(saved_.channel, saved_.settings.meshtastic.preset);
    }

    // ---- LoRa (Meshtastic) ----------------------------------------------------
    // True when direct Meshtastic messages to this contact are encrypted for
    // them alone (both sides have keys).
    bool private_to(const Contact& c) const noexcept {
        if (mc_running()) return c.card.has_meshcore_key();  // MeshCore messages are always end to end
        return lora_ && lora_->running() && lora_->pki() && c.card.node &&
               c.card.node != mesh::meshtastic::broadcast && lora_->knows_key(c.card.node);
    }
    // ---- Meshtastic key pair (v0.1.222) -----------------------------------------
    // Loaded from the store, or made once from true random numbers, which
    // need Bluetooth running: switched on for that if it is off, and off
    // again afterwards. Without it LoRa still works, without private
    // messages.
    void ensure_mesh_key() noexcept {
        if (mesh_key_ready_ || (!lora_ && !core_)) return;
        if (!key_load_tried_) {
            key_load_tried_ = true;
            mesh::x25519::Key k{};
            if (store_->load_secret(k) && !mesh::x25519::is_zero(k)) {
                mesh_key_ = mesh::x25519::private_key(k);
                mesh_key_ready_ = true;
                return;
            }
        }
        mesh::x25519::Key r{};
        if (!link_->random(r.data(), r.size()) || mesh::x25519::is_zero(r)) {
            if (power_ == Power::off && !key_radio_tried_) {
                key_radio_tried_ = true;
                key_radio_on_ = true;
                power_on();
            }
            return;
        }
        mesh_key_ = mesh::x25519::private_key(r);
        mesh_key_ready_ = true;
        (void)store_->save_secret(mesh_key_);  // still used for this run if saving fails
        if (key_radio_on_) {
            key_radio_on_ = false;
            if (!saved_.bluetooth) power_off();
        }
    }
    // The X25519 public key, made on the worker (v0.1.235). True when ready.
    struct PubJob final : mesh::Job {
        mesh::x25519::Key priv{}, pub{};
        void run() noexcept override { pub = mesh::x25519::public_key(priv); }
    };
    bool ensure_mesh_pub() noexcept {
        if (mesh_pub_ready_) return true;
        if (pub_job_.done()) {
            if (pub_job_.priv == mesh_key_) {
                mesh_pub_ = pub_job_.pub;
                mesh_pub_ready_ = true;
            }
            pub_job_.reset();
            return mesh_pub_ready_;
        }
        if (pub_job_.idle()) {
            pub_job_.priv = mesh_key_;
            if (worker_->submit(pub_job_) && pub_job_.done()) return ensure_mesh_pub();  // the inline worker
        }
        return false;
    }
    // ---- learned Meshtastic keys across restarts (v0.1.223) ---------------------
    // Record "meshpeers": version 1 | count | count x (node LE32 | key 32).
    static constexpr const char* peers_blob = "meshpeers";
    static constexpr std::size_t peers_max = 2 + mesh::Node::peers_capacity * 36;
    void restore_peers() noexcept {
        std::uint8_t buf[peers_max];
        std::size_t n = sizeof buf;
        if (store_->load_blob(peers_blob, buf, n) && n >= 2 && buf[0] == 1 && n == 2u + buf[1] * 36u &&
            buf[1] <= mesh::Node::peers_capacity)
            for (std::size_t i = 0; i < buf[1]; ++i) {
                const std::uint8_t* e = buf + 2 + i * 36;
                mesh::x25519::Key k{};
                std::memcpy(k.data(), e + 4, k.size());
                lora_->restore_key(mesh::meshtastic::get32(e), k);
            }
        peers_epoch_ = lora_->key_epoch();
    }
    void save_peers() noexcept {
        std::array<mesh::Node::PinnedKey, mesh::Node::peers_capacity> keys{};
        const auto count = lora_->pinned_keys(keys);
        std::uint8_t buf[peers_max];
        buf[0] = 1;
        buf[1] = static_cast<std::uint8_t>(count);
        for (std::size_t i = 0; i < count; ++i) {
            mesh::meshtastic::put32(buf + 2 + i * 36, keys[i].node);
            std::memcpy(buf + 6 + i * 36, keys[i].key.data(), 32);
        }
        (void)store_->save_blob(peers_blob, buf, 2 + count * 36);  // kept in RAM if this fails
        peers_epoch_ = lora_->key_epoch();
    }
    mesh::NodeConfig lora_config() const noexcept {
        mesh::NodeConfig cfg{};
        const auto* region = meshtastic::region(saved_.settings.meshtastic.region);
        cfg.licensed = region && region->licensed;
        cfg.pki = mesh_key_ready_ && mesh_pub_ready_;
        cfg.private_key = mesh_key_;
        cfg.public_key = mesh_pub_;
        cfg.settings = saved_.settings.meshtastic;
        cfg.channel = saved_.channel;
        cfg.node = node_number();
        mesh::meshtastic::node_id(cfg.node, cfg.user.id);
        cfg.user.long_name.assign(saved_.name.chars.data());
        // Short name: the last four hex digits of the node, as Meshtastic does.
        cfg.user.short_name.assign(std::string_view(cfg.user.id + 5, 4));
        cfg.user.hw_model = model_ == Model::pager      ? mesh::meshtastic::hw_t_lora_pager
                            : model_ == Model::tdeck_plus ? mesh::meshtastic::hw_t_deck
                                                          : mesh::meshtastic::hw_private;
        cfg.relay = saved_.relay;
        cfg.user.role = saved_.relay ? mesh::meshtastic::role_client : mesh::meshtastic::role_client_mute;
        return cfg;
    }
    static bool same_config(const mesh::NodeConfig& a, const mesh::NodeConfig& b) noexcept {
        return a.settings == b.settings && a.channel == b.channel && a.node == b.node &&
               a.user.long_name == b.user.long_name && a.pki == b.pki && a.private_key == b.private_key;
    }
    void service_lora() noexcept {
        if (!lora_ && !core_) return;
        if (core_ && !chans_loaded_) load_channels();
        // One radio: stop the network not in use before starting the other.
        const bool core_wanted = saved_.lora && use_meshcore();
        if (core_wanted) {
            if (lora_ && lora_->running()) lora_->stop();
            lora_failed_ = false;
            service_core(true);
            return;
        }
        service_core(false);
        if (!lora_) return;
        // The Meshtastic node number comes from the device ID, which needs
        // true random numbers, which need a radio running: start Bluetooth
        // once so LoRa is not left waiting after setup. Bluetooth can be
        // turned off again afterwards; the ID is kept.
        if (saved_.lora && saved_.settings.meshtastic.set() && !saved_.has_identity && power_ == Power::off &&
            !identity_radio_tried_) {
            identity_radio_tried_ = true;
            power_on();
        }
        const bool wanted = saved_.lora && saved_.settings.meshtastic.set() && saved_.has_identity && node_number();
        if (wanted) {
            ensure_mesh_key();
            // Start once the public key is back from the worker (about 0.2 s),
            // so private messages work from the first packet.
            if (mesh_key_ready_ && !mesh_pub_ready_ && !ensure_mesh_pub()) return;
        }
        if (!wanted) {
            if (lora_->running()) lora_->stop();
            lora_failed_ = false;
        } else {
            const auto cfg = lora_config();
            const bool changed = !same_config(cfg, lora_applied_);
            if (changed) lora_failed_ = false;
            if ((!lora_->running() || changed) && !lora_failed_) {
                lora_applied_ = cfg;
                if (!lora_->start(cfg, now_)) {
                    lora_failed_ = true;
                    note("LoRa could not start with these settings.", View::list);
                }
            }
        }
        // Relaying changes without restarting the radio (never in licensed regions).
        if (lora_->running() && lora_->relaying() != saved_.relay && !lora_applied_.licensed)
            lora_->set_relay(saved_.relay);
        // Learned keys: restored once the node runs with a key, saved when new.
        if (lora_->running() && lora_->pki()) {
            if (!peers_restored_) {
                peers_restored_ = true;
                restore_peers();
            } else if (lora_->key_epoch() != peers_epoch_) {
                save_peers();
            }
        }
        lora_->service(now_);
        mesh::Node::Event e{};
        for (unsigned i = 0; i < 8 && lora_->poll(e); ++i) lora_event(e);
    }
    // ---- MeshCore (v0.1.232) ----------------------------------------------------
    // The MeshCore identity (Ed25519) is derived from the stored key secret
    // with its own label, so it needs no storage of its own and survives
    // updates; a key MeshCore refuses (first byte 00 or FF) moves on.
    // The key pair takes about 0.4 s on the device, so it is made on the
    // worker (v0.1.235); MeshCore starts once it is back.
    struct CoreKeyJob final : mesh::Job {
        mesh::x25519::Key secret{};
        mesh::ed25519::PublicKey pub{};
        mesh::ed25519::PrivateKey prv{};
        bool ok{};
        void run() noexcept override {
            static constexpr char label[] = "meshable meshcore identity v1";
            ok = false;
            for (std::uint8_t counter = 0; counter < 32 && !ok; ++counter) {
                mesh::Sha256 h;
                h.update(reinterpret_cast<const std::uint8_t*>(label), sizeof label - 1);
                h.update(secret.data(), secret.size());
                h.update(&counter, 1);
                mesh::ed25519::keypair(h.finish(), pub, prv);
                ok = pub[0] != 0 && pub[0] != 0xff;
            }
        }
    };
    void ensure_core_key() noexcept {
        if (core_key_ready_ || !mesh_key_ready_) return;
        if (core_job_.done()) {
            if (core_job_.ok && core_job_.secret == mesh_key_) {
                core_pub_ = core_job_.pub;
                core_prv_ = core_job_.prv;
                core_key_ready_ = true;
            }
            core_job_.prv = {};  // the private key stays in one place
            core_job_.reset();
            if (core_key_ready_) publish();  // paired devices learn the key
            return;
        }
        if (core_job_.idle()) {
            core_job_.secret = mesh_key_;
            if (worker_->submit(core_job_) && core_job_.done()) ensure_core_key();  // the inline worker
        }
    }
    mesh::CoreConfig core_config() const noexcept {
        mesh::CoreConfig cfg{};
        cfg.settings = saved_.settings.meshcore;
        cfg.public_key = core_pub_;
        cfg.private_key = core_prv_;
        cfg.name.assign(saved_.name.view());
        return cfg;
    }
    static bool same_core_config(const mesh::CoreConfig& a, const mesh::CoreConfig& b) noexcept {
        return a.settings == b.settings && a.public_key == b.public_key && a.name == b.name;
    }
    static constexpr const char* core_blob = "corepeers";
    void restore_core() noexcept {
        std::size_t n = core_buf_.size();
        if (store_->load_blob(core_blob, core_buf_.data(), n)) (void)core_->restore(core_buf_.data(), n);
        core_epoch_ = core_->epoch();
    }
    void save_core() noexcept {
        const auto n = core_->save(core_buf_.data(), core_buf_.size());
        if (n) (void)store_->save_blob(core_blob, core_buf_.data(), n);  // kept in RAM if this fails
        core_epoch_ = core_->epoch();
        core_saved_at_ = now_;
    }
    // Contacts with a MeshCore key can be messaged before their advert is heard.
    void sync_core_peers() noexcept {
        for (std::size_t i = 0; i < saved_.book.size(); ++i) {
            const auto& c = *saved_.book.at(i);
            if (c.card.has_meshcore_key()) core_->add_peer(c.card.meshcore_key, c.card.name.view());
        }
    }
    void service_core(bool wanted) noexcept {
        if (!core_) return;
        if (!wanted) {
            if (core_->running()) {
                save_core();
                core_->stop();
            }
            core_failed_ = false;
            return;
        }
        // The identity needs the key secret, which needs true random numbers
        // the first time (Bluetooth on once, as for Meshtastic).
        ensure_mesh_key();
        ensure_core_key();
        if (!core_key_ready_) return;
        if (!core_restored_) {
            core_restored_ = true;
            restore_core();  // before the first start, so the clock continues
        }
        const auto cfg = core_config();
        const bool changed = !same_core_config(cfg, core_applied_);
        if (changed) core_failed_ = false;
        if ((!core_->running() || changed) && !core_failed_) {
            core_applied_ = cfg;
            if (!core_->start(cfg, now_)) {
                core_failed_ = true;
                note("LoRa could not start with these settings.", View::list);
            } else {
                sync_core_peers();
            }
        }
        if (core_->running() && core_->epoch() != core_epoch_ && now_ >= core_saved_at_ + 30000) save_core();
        core_->service(now_);
        mesh::CoreNode::Event e{};
        for (unsigned i = 0; i < 8 && core_->poll(e); ++i) core_event(e);
    }
    static Failure core_failure(mesh::CoreNode::Failure f) noexcept {
        switch (f) {
            case mesh::CoreNode::Failure::no_ack: return Failure::out_of_range;
            case mesh::CoreNode::Failure::busy: return Failure::busy;
            case mesh::CoreNode::Failure::unknown: return Failure::rejected;
            default: return Failure::link_lost;
        }
    }
    // A contact for someone first known on MeshCore: ID "MC" and the first
    // 14 bytes of their key.
    const Contact* core_contact(const mesh::ed25519::PublicKey& key, const contacts::Text<31>& heard) noexcept {
        if (const auto* c = saved_.book.find_meshcore(key)) return c;
        Card card{};
        card.id[0] = 'M';
        card.id[1] = 'C';
        std::memcpy(card.id.data() + 2, key.data(), 14);
        card.model = Model::unknown;
        card.settings = saved_.settings;
        card.meshcore_key = key;
        if (!heard.empty()) card.name.assign(heard.view().substr(0, name_max));
        if (card.name.empty()) {
            char id[name_max + 1];
            fit(id, sizeof id, "MeshCore %02X%02X%02X", key[0], key[1], key[2]);
            card.name.assign(id);
        }
        if (saved_.book.put_remote(card) == ContactBook::Put::full) return nullptr;
        persist();
        return saved_.book.find_meshcore(key);
    }
    // Contacts made from adverts leave this many places free for people who
    // message this device and for pairing.
    static constexpr std::size_t core_free_places = 6;
    void core_event(const mesh::CoreNode::Event& e) noexcept {
        using K = mesh::CoreNode::EventKind;
        switch (e.kind) {
            case K::delivered: lora_result(e.token, true, Failure::none); break;
            case K::failed: lora_result(e.token, false, core_failure(e.failure)); break;
            case K::peer: {
                const auto* c = saved_.book.find_meshcore(e.from);
                if (c) {
                    if (!c->paired() && !e.name.empty() && c->card.name.view() != e.name.view().substr(0, name_max)) {
                        Card card = c->card;
                        card.name.assign(e.name.view().substr(0, name_max));
                        saved_.book.put_remote(card);
                        persist();
                    }
                    heard(c->card.id, Network::meshcore);
                } else if (e.is_new && saved_.book.size() + core_free_places <= ContactBook::capacity) {
                    if (const auto* added = core_contact(e.from, e.name)) heard(added->card.id, Network::meshcore);
                }
                break;
            }
            case K::channel: {
                const auto chat_id = channel_id(e.channel);
                if (!channel_contact(chat_id)) break;  // left since
                Frame f{};
                f.id = std::uint64_t{0x4d43u} << 48 | std::uint64_t{e.timestamp} << 16 | (now_ & 0xffffu);
                f.sender = saved_.settings;
                mesh::meshtastic::assign_lossy(f.text, reinterpret_cast<const std::uint8_t*>(e.text.chars.data()),
                                               e.text.size());
                if (chat_.receive(chat_id, f, now_) == Chat::Arrival::added) ++arrivals_;
                break;
            }
            case K::text: {
                const auto* c = core_contact(e.from, e.name);
                if (!c) {
                    note("Contacts full: a MeshCore message was not kept.", View::list);
                    return;
                }
                const auto id = c->card.id;
                heard(id, Network::meshcore);
                Frame f{};
                f.id = std::uint64_t{meshtastic_get32(e.from.data())} << 32 | e.timestamp;
                f.sender = saved_.settings;
                f.text = e.text;
                chat_.reachable(id, now_);
                if (repeated(id, f.text)) return;
                if (chat_.receive(id, f, now_) == Chat::Arrival::added) ++arrivals_;
                break;
            }
        }
    }
    static std::uint32_t meshtastic_get32(const std::uint8_t* p) noexcept { return mesh::meshtastic::get32(p); }

    // ---- hashtag channels (v0.1.234) -------------------------------------------------
    // Names are saved in NVS blob "corechans": "MCH" 1, then for slots 1-4 a
    // length byte and the name (with "#"); keys come from the names.
    static constexpr const char* chans_blob = "corechans";
    void load_channels() noexcept {
        chans_loaded_ = true;
        std::uint8_t b[4 + core_channels * (1 + name_max)];
        std::size_t n = sizeof b;
        if (!store_->load_blob(chans_blob, b, n) || n < 4 || b[0] != 'M' || b[1] != 'C' || b[2] != 'H' || b[3] != 1)
            return;
        std::size_t i = 4;
        for (std::size_t k = 0; k < core_channels && i < n; ++k) {
            const std::size_t len = b[i++];
            if (len > name_max || i + len > n) return;
            if (len) set_hashtag(k + 1, std::string_view(reinterpret_cast<const char*>(b + i), len));
            i += len;
        }
    }
    void save_channels() noexcept {
        std::uint8_t b[4 + core_channels * (1 + name_max)];
        std::size_t i = 0;
        b[i++] = 'M';
        b[i++] = 'C';
        b[i++] = 'H';
        b[i++] = 1;
        for (const auto& c : hashtags_) {
            const auto len = c.card.name.size();
            b[i++] = static_cast<std::uint8_t>(len);
            std::memcpy(b + i, c.card.name.chars.data(), len);
            i += len;
        }
        (void)store_->save_blob(chans_blob, b, i);
    }
    // Joins (non-empty name with "#") or leaves (empty) the channel in `slot`.
    bool set_hashtag(std::size_t slot, std::string_view name) noexcept {
        if (slot == 0 || slot > core_channels) return false;
        auto& c = hashtags_[slot - 1];
        if (name.empty()) {
            c = Contact{};
        } else {
            if (name.size() < 2 || name.size() > name_max || name[0] != '#') return false;
            c = Contact{};
            c.card.id = channel_id(slot);
            c.card.name.assign(name);
            c.card.node = mesh::meshtastic::broadcast;
            if (c.card.name.size() != name.size()) {  // characters the name cannot hold
                c = Contact{};
                return false;
            }
        }
        if (core_) core_->set_channel(slot, name);
        return true;
    }
    static bool channel_char(char ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' ||
               ch == '_' || ch == '.';
    }
    void join_channel() noexcept {
        if (channel_draft_.empty()) {
            note("Type a channel name first.", View::channels);
            return;
        }
        char name[name_max + 2];
        fit(name, sizeof name, "#%s", channel_draft_.chars.data());
        for (const auto& c : hashtags_)
            if (c.card.name.view() == std::string_view(name)) {
                note("Already joined.", View::channels);
                return;
            }
        std::size_t slot = 0;
        for (std::size_t i = 0; i < hashtags_.size() && !slot; ++i)
            if (hashtags_[i].card.name.empty()) slot = i + 1;
        if (!slot) {
            note("Leave a channel first (4 at most).", View::channels);
            return;
        }
        chat_.erase(channel_id(slot));
        if (!set_hashtag(slot, name)) return;
        save_channels();
        channel_draft_ = {};
        char text[64];
        fit(text, sizeof text, "Joined %s. It is in your list.", name);
        note_copy(text, View::channels);
    }
    void channels_input(Key key, char c) noexcept {
        const auto rows = 1 + hashtag_count();
        if (channels_cursor_ >= rows) channels_cursor_ = rows - 1;
        switch (key) {
            case Key::up:
            case Key::down: move(channels_cursor_, rows, key == Key::down); return;
            case Key::back: view_ = View::network; return;
            case Key::erase:
                if (channels_cursor_ == 0 && !channel_draft_.empty()) {
                    auto t = channel_draft_.view();
                    channel_draft_.assign(t.substr(0, t.size() - 1));
                }
                return;
            case Key::character:
                // Typing always goes to the name being joined.
                if (channel_char(c) && channel_draft_.size() + 1 < name_max) {
                    char next[name_max + 1];
                    fit(next, sizeof next, "%s%c", channel_draft_.chars.data(), c);
                    channel_draft_.assign(next);
                    channels_cursor_ = 0;
                }
                return;
            case Key::select:
                if (channels_cursor_ == 0) {
                    join_channel();
                } else {
                    const auto slot = hashtag_slot(channels_cursor_ - 1);
                    char text[64];
                    fit(text, sizeof text, "Left %s.", hashtags_[slot - 1].card.name.chars.data());
                    chat_.erase(channel_id(slot));
                    set_hashtag(slot, {});
                    save_channels();
                    channels_cursor_ = 0;
                    note_copy(text, View::channels);
                }
                return;
        }
    }
    void draw_channels(ui::Page& p) const noexcept {
        p.tone = tone_network;
        title(p, ui::ic::hash, "MeshCore channels");
        {
            char words[ui::line_bytes + 1];
            fit(words, sizeof words, "Join #%s%s", channel_draft_.chars.data(), channels_cursor_ == 0 ? "_" : "");
            const auto at = menu(p, channels_cursor_ == 0, ui::violet, ui::ic::plus, words);
            if (channels_cursor_ == 0) p.anchor = at;
        }
        ui::addf(p, Role::muted, "  Public (always on)");
        for (std::size_t k = 0; k < hashtag_count(); ++k) {
            const auto slot = hashtag_slot(k);
            const bool focus = channels_cursor_ == k + 1;
            char left[ui::line_bytes + 1];
            fit(left, sizeof left, "%c%c%c %s", ui::mk::avatar(ui::violet), ui::ic::hash, ui::mk::end,
                hashtags_[slot - 1].card.name.chars.data());
            const auto at = row(p, focus, left, focus ? "leave" : "");
            if (focus) p.anchor = at;
        }
        if (const auto* text = notice()) p.add_footer(Role::warn, text);
        else p.add_footer(Role::muted, "Anyone who knows a name can read it");
        char text[64];
        fit(text, sizeof text, "Type a name  %s: join  %s: back", keys_.select, keys_.back);
        hint(p, text);
    }

    // ---- people nearby and announcing (v0.1.233) ---------------------------------
    // Everyone the running network has heard, most recent first: MeshCore
    // people from their adverts, Meshtastic people from their node info.
    struct Nearby {
        Name name{};
        std::uint64_t at{};
        bool core{}, contact{};
        std::size_t index{};  // into the node's people or heard_
    };
    static constexpr std::size_t nearby_max = mesh::CoreNode::peers_capacity;
    std::size_t nearby(std::array<Nearby, nearby_max>& out) const noexcept {
        std::size_t n = 0;
        if (mc_running()) {
            const auto& peers = core_->peers();
            for (std::size_t i = 0; i < peers.size() && n < out.size(); ++i) {
                const auto& pe = peers[i];
                if (!pe.used() || pe.type != mesh::meshcore::advert_chat) continue;
                Nearby e{};
                e.name.assign(pe.name.view().substr(0, name_max));
                if (e.name.empty()) e.name.assign("MeshCore user");
                e.at = pe.heard_ms;
                e.core = true;
                e.contact = saved_.book.find_meshcore(pe.key) != nullptr;
                e.index = i;
                out[n++] = e;
            }
        } else if (mt_running()) {
            for (std::size_t i = 0; i < heard_.size() && n < out.size(); ++i) {
                const auto& h = heard_[i];
                if (!h.node || h.name.empty()) continue;
                Nearby e{};
                e.name = h.name;
                e.at = h.at;
                e.contact = saved_.book.find_node(h.node) != nullptr;
                e.index = i;
                out[n++] = e;
            }
        }
        for (std::size_t i = 1; i < n; ++i)  // newest first
            for (std::size_t k = i; k > 0 && out[k].at > out[k - 1].at; --k) std::swap(out[k], out[k - 1]);
        return n;
    }
    // A contact for someone first heard on Meshtastic: ID "MT" and the node.
    const Contact* mt_contact(std::uint32_t node) noexcept {
        if (const auto* c = saved_.book.find_node(node)) return c;
        Card card{};
        card.id[0] = 'M';
        card.id[1] = 'T';
        mesh::meshtastic::put32(card.id.data() + 2, node);
        card.model = Model::unknown;
        card.node = node;
        card.settings = saved_.settings;
        char id[10];
        mesh::meshtastic::node_id(node, id);
        if (const auto* nm = heard_name(node)) card.name = *nm;
        else card.name.assign(id);
        if (saved_.book.put_remote(card) == ContactBook::Put::full) return nullptr;
        persist();
        return saved_.book.find_node(node);
    }
    void nearby_input(Key key) noexcept {
        std::array<Nearby, nearby_max> list{};
        const auto n = nearby(list);
        // Row 0 is "Announce me now"; people follow.
        if (key == Key::up || key == Key::down) {
            move(nearby_cursor_, n + 1, key == Key::down);
            return;
        }
        if (key == Key::back) {
            view_ = View::network;
            return;
        }
        if (key != Key::select) return;
        if (nearby_cursor_ > n) nearby_cursor_ = n;
        if (nearby_cursor_ == 0) {
            announce_me();
            return;
        }
        const auto& e = list[nearby_cursor_ - 1];
        const Contact* c = nullptr;
        if (e.core) {
            const auto& pe = core_->peers()[e.index];
            c = core_contact(pe.key, pe.name);
        } else {
            c = mt_contact(heard_[e.index].node);
        }
        if (!c) {
            note("Contacts are full. Remove one first.", View::nearby);
            return;
        }
        selected_ = c->card.id;
        view_ = View::contact;
        action_ = 0;
    }
    static void age(std::uint64_t now, std::uint64_t at, char* out, std::size_t size) noexcept {
        if (!at || at > now) {
            fit(out, size, "%s", at ? "now" : "earlier");
            return;
        }
        const auto s = (now - at) / 1000;
        if (s < 60) fit(out, size, "now");
        else if (s < 3600) fit(out, size, "%um", static_cast<unsigned>(s / 60));
        else if (s < 86400) fit(out, size, "%uh", static_cast<unsigned>(s / 3600));
        else fit(out, size, "%ud", static_cast<unsigned>(s / 86400));
    }
    void draw_nearby(ui::Page& p) const noexcept {
        p.tone = tone_network;
        title(p, ui::ic::people, "People nearby");
        std::array<Nearby, nearby_max> list{};
        const auto n = nearby(list);
        {
            const auto at = menu(p, nearby_cursor_ == 0, ui::mint, ui::ic::send, "Announce me now");
            if (nearby_cursor_ == 0) p.anchor = at;
        }
        if (!n) {
            p.add(Role::text, "Nobody heard yet.");
            p.add(Role::muted, mc_running() ? "People appear when their device" : "People appear when their node");
            p.add(Role::muted, mc_running() ? "announces itself. Choose Announce" : "info arrives. Choose Announce");
            p.add(Role::muted, "me now so they can find you.");
        }
        for (std::size_t i = 0; i < n; ++i) {
            const bool focus = i + 1 == nearby_cursor_;
            char face[16], left[ui::line_bytes + 1], when[12], edge[24];
            avatar(face, sizeof face, list[i].name.chars.data());
            fit(left, sizeof left, "%s %s", face, list[i].name.chars.data());
            age(now_, list[i].at, when, sizeof when);
            if (list[i].contact) fit(edge, sizeof edge, "%c %s", ui::ic::check, when);
            else fit(edge, sizeof edge, "%s", when);
            const auto at = row(p, focus, left, edge);
            if (focus) p.anchor = at;
        }
        if (const auto* text = notice()) p.add_footer(Role::warn, text);
        else if (n) p.add_footer(Role::muted, mc_running() ? "MeshCore people you can message" : "Meshtastic people you can message");
        keys_hint(p, "message");
    }
    // Sends this device's advert (MeshCore) or node info (Meshtastic) now,
    // at most once a minute.
    static constexpr std::uint64_t announce_gap_ms = 60000;
    void announce_me() noexcept {
        if (!lora_running()) {
            note("Turn LoRa on first.", View::nearby);
            return;
        }
        if (announced_ && now_ < announced_at_ + announce_gap_ms) {
            note("Announced a moment ago. Try again in a minute.", View::nearby);
            return;
        }
        announced_ = true;
        announced_at_ = now_;
        if (mc_running()) {
            core_->advertise();
            note("Announced. MeshCore apps nearby can list you now.", View::nearby);
        } else {
            lora_->announce_now();
            note("Announced. Meshtastic apps nearby show your name.", View::nearby);
        }
    }
    static Failure lora_failure(mesh::Node::Failure f) noexcept {
        switch (f) {
            case mesh::Node::Failure::no_ack: return Failure::out_of_range;
            case mesh::Node::Failure::busy: return Failure::busy;
            case mesh::Node::Failure::rejected:
            case mesh::Node::Failure::no_key: return Failure::rejected;
            default: return Failure::link_lost;
        }
    }
    // Names heard in node info, for people who are not contacts.
    struct Heard {
        std::uint32_t node{};
        Name name{};
        std::uint64_t at{};  // when last heard (v0.1.233)
    };
    const Name* heard_name(std::uint32_t node) const noexcept {
        for (const auto& h : heard_)
            if (h.node == node && !h.name.empty()) return &h.name;
        return nullptr;
    }
    void remember_name(std::uint32_t node, const mesh::meshtastic::User& u) noexcept {
        Name n{};
        n.assign(std::string_view(u.long_name.chars.data(), std::min(u.long_name.size(), name_max)));
        if (n.empty()) n.assign(u.short_name.chars.data());
        if (n.empty()) return;
        for (auto& h : heard_)
            if (h.node == node) {
                h.name = n;
                h.at = now_;
                return;
            }
        heard_[heard_next_] = Heard{node, n, now_};
        heard_next_ = (heard_next_ + 1) % heard_.size();
    }
    void lora_event(const mesh::Node::Event& e) noexcept {
        using K = mesh::Node::EventKind;
        switch (e.kind) {
            case K::delivered: lora_result(e.token, true, Failure::none); break;
            case K::failed: lora_result(e.token, false, lora_failure(e.failure)); break;
            case K::heard:
                if (const auto* c = saved_.book.find_node(e.from)) heard(c->card.id, Network::meshtastic);
                break;
            case K::user: {
                remember_name(e.from, e.user);
                // A contact first known only by number gets their chosen name.
                if (const auto* c = saved_.book.find_node(e.from)) {
                    if (!c->paired() && c->card.name.chars[0] == '!' && heard_name(e.from)) {
                        Card card = c->card;
                        card.name = *heard_name(e.from);
                        saved_.book.put_remote(card);
                        persist();
                    }
                }
                break;
            }
            case K::text: lora_text(e); break;
        }
    }
    void lora_text(const mesh::Node::Event& e) noexcept {
        Frame f{};
        f.id = std::uint64_t{e.from} << 32 | e.id;
        f.sender = saved_.settings;
        if (e.to == mesh::meshtastic::broadcast) {
            char sender[12];
            const auto* n = heard_name(e.from);
            if (!n)
                if (const auto* c = saved_.book.find_node(e.from)) n = &c->card.name;
            if (n) fit(sender, sizeof sender, "%s", n->chars.data());
            else mesh::meshtastic::node_id(e.from, sender);
            char line[text_max + 1];
            fit(line, sizeof line, "%s: %s", sender, e.text.chars.data());
            f.text.assign(line);
            if (chat_.receive(everyone_id(), f, now_) == Chat::Arrival::added) ++arrivals_;
            return;
        }
        // A direct message from someone new: keep them as a contact.
        const auto* c = mt_contact(e.from);
        if (!c) {
            note("Contacts full: a Meshtastic message was not kept.", View::list);
            return;
        }
        const auto id = c->card.id;
        f.text = e.text;
        chat_.reachable(id, now_);
        if (repeated(id, f.text)) return;
        if (chat_.receive(id, f, now_) == Chat::Arrival::added) ++arrivals_;
    }

    // ---- join tags -------------------------------------------------------------
    void stop_tag() noexcept {
        if (nfc_ && (tag_stage_ == TagStage::reading || tag_stage_ == TagStage::writing)) nfc_->stop();
        if (tag_stage_ != TagStage::offer) tag_stage_ = TagStage::idle;
    }
    void tag_fail(const char* why) noexcept {
        if (nfc_) nfc_->stop();
        tag_stage_ = TagStage::failed;
        tag_message_ = why;
    }
    void begin_tag_read() noexcept {
        view_ = View::tag;
        if (!nfc_ || !nfc_->start_read()) {
            tag_fail("The NFC reader did not start.");
            return;
        }
        tag_stage_ = TagStage::reading;
        tag_since_ = now_;
    }
    void begin_make_tag() noexcept {
        view_ = View::tag;
        if (!saved_.settings.meshtastic.set()) {
            tag_fail("Choose your region first (My network).");
            return;
        }
        if (saved_.channel.public_key()) {
            include_key_ = false;
            write_tag();
        } else {
            tag_stage_ = TagStage::key_choice;
            key_cursor_ = 1;  // "No" first: keys are shared only on purpose
        }
    }
    Join own_join(bool include_key) const noexcept {
        Join j{};
        j.meshtastic = saved_.settings.meshtastic;
        j.meshcore = saved_.settings.meshcore;
        j.channel = saved_.channel;
        j.key = saved_.channel.public_key() ? Join::Key::public_key
                                            : include_key ? Join::Key::included : Join::Key::withheld;
        if (j.key == Join::Key::withheld) {
            j.channel.key_size = 1;  // never written; keeps the struct valid
            j.channel.key = {};
            j.channel.key[0] = 1;
        }
        if (saved_.has_identity) {
            j.has_contact = true;
            j.id = saved_.id;
            j.model = model_;
            j.node = node_number();
            j.name = saved_.name;
        }
        return j;
    }
    void write_tag() noexcept {
        char url[200];
        std::uint8_t ndef[220], image[232];
        const auto j = own_join(include_key_);
        const auto u = join_url(j, url, sizeof url);
        const auto n = u ? ndef_uri(std::string_view(url, u), ndef, sizeof ndef) : 0;
        const auto m = n ? type2_image(ndef, n, image, sizeof image) : 0;
        if (!m) {
            tag_fail("Could not prepare the tag data.");
            return;
        }
        if (!nfc_ || !nfc_->start_write(image, m)) {
            tag_fail("The NFC reader did not start.");
            return;
        }
        tag_bytes_ = m;
        tag_stage_ = TagStage::writing;
        tag_since_ = now_;
    }
    void service_tag() noexcept {
        if (!nfc_ || (tag_stage_ != TagStage::reading && tag_stage_ != TagStage::writing)) return;
        std::array<std::uint8_t, 888> area{};
        std::size_t size = 0;
        const auto r = nfc_->poll(area.data(), area.size(), size);
        switch (r) {
            case Nfc::Result::pending:
                if (now_ - tag_since_ >= tag_ms) tag_fail("No tag found. Hold it flat on the back.");
                return;
            case Nfc::Result::read: {
                nfc_->stop();
                const std::uint8_t* msg = nullptr;
                std::size_t len = 0;
                char url[300];
                std::optional<Join> j;
                if (type2_ndef(area.data(), size, msg, len) && ndef_first_uri(msg, len, url, sizeof url))
                    j = parse_join_url(url);
                if (!j) {
                    tag_fail("That is not a Meshable join tag.");
                    return;
                }
                offer_ = *j;
                tag_stage_ = TagStage::offer;
                ++codes_;  // lights the screen like a pairing code
                return;
            }
            case Nfc::Result::written:
                nfc_->stop();
                tag_stage_ = TagStage::written;
                return;
            case Nfc::Result::too_small: tag_fail("That tag is too small. Use NTAG215."); return;
            case Nfc::Result::locked: tag_fail("That tag is locked (read-only)."); return;
            case Nfc::Result::unavailable: tag_fail("The NFC reader is not available."); return;
            case Nfc::Result::failed: tag_fail("The tag moved away. Try again."); return;
        }
    }
    // Applies an accepted join: network first, then the contact.
    void apply_join(const Join& j) noexcept {
        bool network = false, contact = false;
        if (j.has_network()) {
            auto next = saved_.settings;
            next.meshtastic = j.meshtastic;
            if (j.meshcore.set()) next.meshcore = j.meshcore;
            if (apply_settings(next)) network = true;
            if (j.key != Join::Key::withheld && j.channel != saved_.channel) {
                saved_.channel = j.channel;
                network = true;
            }
            if (!saved_.lora) saved_.lora = true;
        }
        if (j.has_contact && j.id != saved_.id) {
            Card card{};
            card.id = j.id;
            card.model = j.model;
            card.name = j.name;
            card.node = j.node;
            card.settings.meshtastic = j.meshtastic;
            card.settings.meshcore = j.meshcore;
            const auto put = saved_.book.put_remote(card);
            if (put == ContactBook::Put::full) note("Contacts are full; contact not added.", View::list);
            contact = put == ContactBook::Put::added || put == ContactBook::Put::updated;
            if (contact)
                if (const auto idx = saved_.book.index_of(j.id)) {
                    selected_ = j.id;
                    cursor_ = *idx + (everyone_item() ? 1 : 0) + hashtag_count();
                }
        }
        saved_.setup_done = true;
        persist();
        publish();
        tag_stage_ = TagStage::idle;
        view_ = View::list;
        if (j.key == Join::Key::withheld) note("Contact added. Their network key was not on the tag.", View::list);
        else if (network && contact) note("Joined. You can message them now.", View::list);
        else if (network) note("Joined the network.", View::list);
        else if (contact) note("Contact added.", View::list);
        else note("Nothing new on that tag.", View::list);
    }
    void make_private_network() noexcept {
        mesh::meshtastic::Channel c{};
        c.key_size = 16;
        c.key = {};
        if (!link_->random(c.key.data(), 16)) {
            note("Could not make a key.", View::network);
            return;
        }
        // Channel name from the user's name: letters and digits, up to 11.
        char name[mesh::meshtastic::channel_name_max + 1]{};
        std::size_t k = 0;
        for (const char ch : std::string_view(saved_.name.chars.data()))
            if (k < mesh::meshtastic::channel_name_max &&
                ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
                name[k++] = ch;
        c.name.assign(k ? name : "Meshable");
        saved_.channel = c;
        persist();
        note("Private network made. Make a tag to invite.", View::network);
    }

    void tag_input(Key key, char c) noexcept {
        switch (tag_stage_) {
            case TagStage::offer:
                if (key == Key::select || (key == Key::character && c == 'y')) apply_join(offer_);
                else if (key == Key::back || (key == Key::character && c == 'n')) {
                    tag_stage_ = TagStage::idle;
                    view_ = network_item() ? View::network : View::list;
                }
                return;
            case TagStage::key_choice:
                if (key == Key::up || key == Key::down) {
                    move(key_cursor_, 2, key == Key::down);
                } else if (key == Key::character && (c == 'y' || c == 'n')) {
                    include_key_ = c == 'y';
                    write_tag();
                } else if (key == Key::select) {
                    include_key_ = key_cursor_ == 0;
                    write_tag();
                } else if (key == Key::back) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                }
                return;
            case TagStage::private_confirm:
                if (key == Key::select || (key == Key::character && c == 'y')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                    make_private_network();
                } else if (key == Key::back || (key == Key::character && c == 'n')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                }
                return;
            case TagStage::failed:
                if (key == Key::select) {
                    if (tag_message_ && std::strstr(tag_message_, "region")) view_ = View::network;
                    else if (tag_bytes_) write_tag();
                    else begin_tag_read();
                    return;
                }
                break;
            default: break;
        }
        if (key == Key::back || (key == Key::select && tag_stage_ == TagStage::written)) {
            stop_tag();
            tag_stage_ = TagStage::idle;
            view_ = network_item() ? View::network : View::list;
        }
    }

    // ---- network ---------------------------------------------------------------
    enum class NetItem : std::uint8_t { join, make, private_net, public_net, radio, lora, relay, nearby, channels };
    static constexpr std::size_t net_max = 9;
    std::size_t net_items(std::array<NetItem, net_max>& out) const noexcept {
        std::size_t n = 0;
        if (nfc_) {
            out[n++] = NetItem::join;
            out[n++] = NetItem::make;
        }
        // The Meshtastic channel and relaying mean nothing while LoRa runs
        // MeshCore (companions never relay).
        const bool mt = lora_ && !use_meshcore();
        if (mt) out[n++] = saved_.channel.public_key() ? NetItem::private_net : NetItem::public_net;
        out[n++] = NetItem::radio;
        if (lora_ || core_) out[n++] = NetItem::lora;
        if (mt) out[n++] = NetItem::relay;
        // v0.1.233: start a chat with anyone heard, and be found sooner.
        if (lora_running()) out[n++] = NetItem::nearby;
        if (use_meshcore()) out[n++] = NetItem::channels;  // v0.1.234
        return n;
    }
    void network_input(Key key) noexcept {
        std::array<NetItem, net_max> list{};
        const auto n = net_items(list);
        if (network_cursor_ >= n) network_cursor_ = n - 1;
        if (key == Key::up || key == Key::down) {
            move(network_cursor_, n, key == Key::down);
            return;
        }
        if (key == Key::back) {
            view_ = View::list;
            return;
        }
        if (key != Key::select) return;
        switch (list[network_cursor_]) {
            case NetItem::join: tag_bytes_ = 0; begin_tag_read(); break;
            case NetItem::make: begin_make_tag(); break;
            case NetItem::private_net:
                view_ = View::tag;
                tag_stage_ = TagStage::private_confirm;
                break;
            case NetItem::public_net:
                saved_.channel = mesh::meshtastic::Channel{};
                persist();
                note("Back on the public channel.", View::network);
                break;
            case NetItem::radio:
                view_ = View::settings;
                setting_ = 0;
                break;
            case NetItem::lora:
                saved_.lora = !saved_.lora;
                persist();
                break;
            case NetItem::nearby:
                view_ = View::nearby;
                nearby_cursor_ = 0;
                break;
            case NetItem::channels:
                view_ = View::channels;
                channels_cursor_ = 0;
                break;
            case NetItem::relay:
                saved_.relay = !saved_.relay;
                persist();
                note(saved_.relay ? "Relaying: messages you hear go one hop further. Uses more battery."
                                  : "Relaying off: only your own messages are sent.",
                     View::network);
                break;
        }
    }

    // ---- first-run setup -----------------------------------------------------
    void start_setup() noexcept {
        view_ = View::setup;
        setup_step_ = 0;
        name_draft_ = saved_.name;
        region_cursor_ = 0;
        for (std::size_t i = 0; i < meshtastic::regions.size(); ++i)
            if (meshtastic::regions[i].code == saved_.settings.meshtastic.region) region_cursor_ = i + 1;
    }
    void finish_setup() noexcept {
        saved_.setup_done = true;
        persist();
        view_ = View::list;
    }
    void setup_input(Key key, char c) noexcept {
        switch (setup_step_) {
            case 0:
                if (key == Key::select) setup_step_ = 1;
                else if (key == Key::back) finish_setup();
                return;
            case 1:
                if (key == Key::character && c >= 32 && c <= 126) {
                    const auto n = name_draft_.size();
                    if (n < name_max && !(n == 0 && c == ' ')) name_draft_.chars[n] = c;
                } else if (key == Key::erase) {
                    const auto n = name_draft_.size();
                    if (n) name_draft_.chars[n - 1] = 0;
                } else if (key == Key::select) {
                    // Kept even before the device ID exists (it needs the radio
                    // running); ensure_identity() then keeps this name.
                    if (!name_draft_.empty() && name_draft_ != saved_.name) {
                        saved_.name = name_draft_;
                        persist();
                        if (saved_.has_identity) publish();
                    }
                    setup_step_ = 2;
                } else if (key == Key::back) {
                    setup_step_ = 0;
                }
                return;
            case 2:
                if (key == Key::up || key == Key::down) {
                    move(region_cursor_, meshtastic::regions.size() + 1, key == Key::down);
                } else if (key == Key::select) {
                    auto next = saved_.settings;
                    if (region_cursor_ == 0) {
                        next.meshtastic = MeshtasticSettings{};
                    } else {
                        const auto& r = meshtastic::regions[region_cursor_ - 1];
                        if (!region_usable(r.code)) return;  // footer explains
                        next.meshtastic = MeshtasticSettings{r.code, r.default_preset, 0};
                    }
                    apply_settings(next);
                    setup_step_ = 3;
                    setup_cursor_ = 0;
                } else if (key == Key::back) {
                    setup_step_ = 1;
                }
                return;
            default: {
                const std::size_t n = nfc_ ? 3 : 2;
                if (key == Key::up || key == Key::down) {
                    move(setup_cursor_, n, key == Key::down);
                } else if (key == Key::back) {
                    setup_step_ = 2;
                } else if (key == Key::select) {
                    finish_setup();
                    if (setup_cursor_ == 1 && nfc_) {
                        tag_bytes_ = 0;
                        begin_tag_read();
                    } else if (setup_cursor_ == n - 1) {
                        begin_pairing();
                    }
                }
                return;
            }
        }
    }

    // Plain-language place names for the region picker.
    static const char* region_place(std::uint8_t code) noexcept {
        switch (code) {
            case 1: return "USA, Canada, Mexico";
            case 2: return "Europe 433 MHz";
            case 3: return "Europe 868 MHz";
            case 29: return "Europe 866 MHz";
            case 32: return "Europe 868 MHz narrow";
            case 4: return "China";
            case 5: return "Japan";
            case 6: return "Australia, NZ 915";
            case 22: return "Australia, NZ 433";
            case 9: return "Russia";
            case 7: return "South Korea";
            case 8: return "Taiwan";
            case 10: return "India";
            case 11: return "New Zealand 865";
            case 12: return "Thailand";
            case 14: return "Ukraine 433";
            case 16: return "Malaysia 433";
            case 17: return "Malaysia 919";
            case 18: return "Singapore";
            case 19: return "Philippines 433";
            case 20: return "Philippines 868";
            case 21: return "Philippines 915";
            case 23: return "Kazakhstan 433";
            case 24: return "Kazakhstan 863";
            case 25: return "Nepal";
            case 26: return "Brazil";
            case 13: return "Worldwide 2.4 GHz";
            case 27: return "Ham 2 m, ITU region 1";
            case 28: return "Ham 2 m, ITU region 2";
            case 33: return "Ham 2 m, ITU region 3";
            case 37: return "Ham 1.25 m, ITU reg 2";
            case 34: return "Ham 70 cm, ITU region 1";
            case 35: return "Ham 70 cm, ITU region 2";
            case 36: return "Ham 70 cm, ITU region 3";
            default: return "Unknown";
        }
    }

    void draw_setup(ui::Page& p) const noexcept {
        char text[64];
        switch (setup_step_) {
            case 0:
                p.tone = tone_setup;
                title(p, ui::ic::sun, "Welcome to Meshable");
                p.add(Role::strong, "Message people nearby without");
                p.add(Role::strong, "phones, cell service or internet.");
                p.gap();
                p.add(Role::text, "Two quick questions and you are set.");
                {
                    char one[24], two[24];
                    chip(one, sizeof one, ui::mk::tone, ui::ic::person, "1 Name");
                    chip(two, sizeof two, ui::mk::tone, ui::ic::globe, "2 Region");
                    ui::addf(p, Role::text, "%s %c%c%c %s", one, ui::mk::ink_muted, ui::ic::chevron, ui::mk::end, two);
                }
                fit(text, sizeof text, "%s: start  %s: skip", keys_.select, keys_.back);
                hint(p, text);
                return;
            case 1:
                p.tone = tone_setup;
                title(p, ui::ic::person, "1 of 2: Your name");
                p.add(Role::text, "What should people see as your name?");
                p.add(Role::muted, "Type it, then press Enter.");
                p.gap();
                fit(text, sizeof text, "> %s_", name_draft_.chars.data());
                p.add(Role::edit, text);
                fit(text, sizeof text, "%s: next  %s: back", keys_.select, keys_.back);
                hint(p, text);
                return;
            case 2: {
                p.tone = tone_setup;
                title(p, ui::ic::globe, "2 of 2: Where are you?");
                p.add(Role::muted, "Sets the legal radio band.");
                const auto count = meshtastic::regions.size() + 1;
                for (std::size_t i = 0; i < count; ++i) {
                    const bool focus = i == region_cursor_;
                    const char mark = focus ? '>' : ' ';
                    std::size_t at = 0;
                    if (i == 0) {
                        at = ui::addf(p, focus ? Role::focus : Role::text, "%c Not now (Bluetooth only)", mark);
                    } else {
                        const auto& r = meshtastic::regions[i - 1];
                        at = ui::addf(p, focus ? Role::focus : Role::text, "%c %s (%s)", mark, region_place(r.code), r.name);
                    }
                    if (focus) p.anchor = at;
                }
                if (region_cursor_ > 0 && !region_usable(meshtastic::regions[region_cursor_ - 1].code))
                    p.add_footer(Role::warn, "This device's radio has no 2.4 GHz.");
                else if (region_cursor_ > 0 && meshtastic::regions[region_cursor_ - 1].licensed)
                    p.add_footer(Role::warn, "Needs an amateur radio license.");
                fit(text, sizeof text, "%s: choose  %s: back", keys_.select, keys_.back);
                hint(p, text);
                return;
            }
            default: {
                p.tone = tone_setup;
                title(p, ui::ic::check, "You are ready");
                if (saved_.settings.meshtastic.set() && !lora_) {
                    ui::para(p, Role::text, "Region saved. This device sends over Bluetooth; LoRa comes in a later version.");
                } else if (saved_.settings.meshtastic.set()) {
                    fit(text, sizeof text, "You are on the public channel %s.", channel_label());
                    ui::para(p, Role::text, text);
                    ui::para(p, Role::muted, "Anyone nearby on Meshtastic can read it.");
                } else {
                    p.add(Role::text, "Bluetooth only for now. Set a region");
                    p.add(Role::text, "later in My network to use LoRa.");
                }
                const char* labels[3] = {"Start", nfc_ ? "Join with an NFC tag" : "Pair a nearby device",
                                         "Pair a nearby device"};
                const char icons[3] = {ui::ic::chat, nfc_ ? ui::ic::nfc : ui::ic::bt, ui::ic::bt};
                const std::uint8_t hues[3] = {ui::mint, nfc_ ? ui::pink : ui::sky, ui::sky};
                const std::size_t n = nfc_ ? 3 : 2;
                for (std::size_t i = 0; i < n; ++i) {
                    const bool focus = i == setup_cursor_;
                    const std::size_t k = i == n - 1 && n == 2 ? 2 : i;
                    const auto at = menu(p, focus, hues[k], icons[k], labels[k]);
                    if (focus) p.anchor = at;
                }
                keys_hint(p, "choose");
                return;
            }
        }
    }

    void draw_network_view(ui::Page& p) const noexcept {
        p.tone = tone_network;
        title(p, ui::ic::lora, "My network");
        std::array<NetItem, net_max> list{};
        const auto n = net_items(list);
        for (std::size_t i = 0; i < n; ++i) {
            const bool focus = i == network_cursor_;
            std::size_t at = 0;
            switch (list[i]) {
                case NetItem::join: at = menu(p, focus, ui::pink, ui::ic::nfc, "Join with an NFC tag"); break;
                case NetItem::make: at = menu(p, focus, ui::pink, ui::ic::plus, "Make a tag to invite people"); break;
                case NetItem::private_net: at = menu(p, focus, ui::violet, ui::ic::lock, "Start a private network"); break;
                case NetItem::public_net: at = menu(p, focus, ui::violet, ui::ic::globe, "Go back to the public channel"); break;
                case NetItem::radio: at = menu(p, focus, ui::amber, ui::ic::gear, "Region and radio settings"); break;
                case NetItem::lora:
                    at = menu(p, focus, ui::violet, ui::ic::power, saved_.lora ? "Turn LoRa off" : "Turn LoRa on");
                    break;
                case NetItem::nearby: {
                    std::array<Nearby, nearby_max> people{};
                    char words[ui::line_bytes + 1], ic[4], count[12];
                    tinted(ic, sizeof ic, ui::mint, ui::ic::people);
                    fit(words, sizeof words, "%s People nearby", ic);
                    fit(count, sizeof count, "%u", static_cast<unsigned>(nearby(people)));
                    at = row(p, focus, words, count);
                    break;
                }
                case NetItem::channels: {
                    char words[ui::line_bytes + 1], ic[4], count[12];
                    tinted(ic, sizeof ic, ui::violet, ui::ic::hash);
                    fit(words, sizeof words, "%s MeshCore channels", ic);
                    fit(count, sizeof count, "%u", static_cast<unsigned>(hashtag_count() + 1));
                    at = row(p, focus, words, count);
                    break;
                }
                case NetItem::relay: {
                    char words[ui::line_bytes + 1], state[16], ic[4];
                    chip(state, sizeof state, saved_.relay ? ui::mk::ok : ui::mk::key, 0, saved_.relay ? "ON" : "OFF");
                    tinted(ic, sizeof ic, ui::violet, ui::ic::link);
                    fit(words, sizeof words, "%s Help relay messages", ic);
                    // One more clear column: the scroll cue shares this row's edge.
                    char edge[20];
                    fit(edge, sizeof edge, "%s ", state);
                    at = row(p, focus, words, edge);
                    break;
                }
            }
            if (focus) p.anchor = at;
        }
        p.gap();
        if (const auto* text = notice()) warn_lines(p, text);
        {
            char kind[24], line[ui::line_bytes + 1];
            const bool open = saved_.channel.public_key();
            chip(kind, sizeof kind, open ? ui::mk::info : ui::mk::tone, open ? ui::ic::globe : ui::ic::lock,
                 open ? "public" : "private");
            fit(line, sizeof line, "Channel: %s %s", channel_label(), kind);
            p.add(Role::strong, line);
        }
        char settings[40];
        const bool core = use_meshcore();
        if (core) describe(saved_.settings.meshcore, settings, sizeof settings);
        else describe(saved_.settings.meshtastic, settings, sizeof settings);
        ui::addf(p, Role::text, "%s: %s", core ? "MeshCore" : "Radio", settings);
        if (lora_ || core_) {
            char lo[16];
            lora_badge(lo, sizeof lo);
            if (lora_running()) {
                char f[16];
                mhz((mc_running() ? core_->params() : lora_->params()).frequency_hz / 1000, f, sizeof f);
                ui::addf(p, Role::text, "%s at %s MHz", lo, f);
            } else {
                ui::addf(p, lora_state() == Lora::failed ? Role::warn : Role::muted, "%s", lo);
            }
            if (core && core_key_ready_) {
                ui::addf(p, Role::muted, "Your MeshCore ID: %02X%02X%02X%02X", core_pub_[0], core_pub_[1],
                         core_pub_[2], core_pub_[3]);
            } else if (lora_ && saved_.has_identity) {
                char id[10];
                mesh::meshtastic::node_id(node_number(), id);
                ui::addf(p, Role::muted, "Your Meshtastic ID: %s", id);
            }
        }
        keys_hint(p, "choose");
    }

    void draw_offer(ui::Page& p) const noexcept {
        const auto& j = offer_;
        p.tone = tone_tag;
        title(p, ui::ic::nfc, "Join from tag?");
        p.bottom = true;
        p.scroll = text_scroll();
        if (j.has_contact) ui::addf(p, Role::strong, "From %s", j.name.chars.data());
        if (j.has_network()) {
            char settings[40];
            describe(j.meshtastic, settings, sizeof settings);
            ui::addf(p, Role::text, "Network: %s",
                     mesh::meshtastic::effective_name(j.channel, j.meshtastic.preset));
            ui::addf(p, Role::text, "Radio: %s", settings);
            if (j.key == Join::Key::public_key) p.add(Role::muted, "Public channel: anyone can read it.");
            else if (j.key == Join::Key::included) p.add(Role::muted, "Private network key included.");
            else p.add(Role::warn, "Private key not on this tag.");
            if (const auto* r = meshtastic::region(j.meshtastic.region)) {
                char lo[12], hi[12];
                mhz(r->lower_khz, lo, sizeof lo);
                mhz(r->upper_khz, hi, sizeof hi);
                if (r->licensed) p.add(Role::warn, "Needs an amateur radio license.");
                if (j.meshtastic != saved_.settings.meshtastic)
                    ui::addf(p, Role::strong, "Uses %s-%s MHz. Only if legal here.", lo, hi);
            }
        }
        if (j.has_contact) p.add(Role::text, "Adds them to your contacts.");
        hint(p, "Y: join   N: cancel");
    }

    void draw_tag(ui::Page& p) const noexcept {
        char text[64];
        p.tone = tag_stage_ == TagStage::private_confirm ? tone_network : tone_tag;
        switch (tag_stage_) {
            case TagStage::offer: draw_offer(p); return;
            case TagStage::reading:
                title(p, ui::ic::nfc, "Join with a tag");
                p.add(Role::strong, "Hold the tag flat against the back");
                p.add(Role::strong, "of the Pager, near the middle.");
                p.gap();
                ui::addf(p, Role::text, "%c Looking for a tag...", ui::ic::clock);
                break;
            case TagStage::key_choice: {
                title(p, ui::ic::key, "Put your network key on the tag?");
                p.add(Role::text, "Yes: anyone holding the tag can join");
                p.add(Role::text, "and read your private network.");
                p.add(Role::text, "No: it shares your contact and radio");
                p.add(Role::text, "band, but not your private messages.");
                const char* labels[2] = {"Yes, include the key", "No, contact and band only"};
                for (std::size_t i = 0; i < 2; ++i) {
                    const bool focus = i == key_cursor_;
                    const auto at = i == 0 ? menu(p, focus, ui::amber, ui::ic::key, labels[i])
                                           : menu(p, focus, ui::pink, ui::ic::person, labels[i]);
                    if (focus) p.anchor = at;
                }
                keys_hint(p, "choose");
                return;
            }
            case TagStage::writing:
                title(p, ui::ic::nfc, "Make a tag");
                p.add(Role::strong, "Hold a blank NTAG tag flat against");
                p.add(Role::strong, "the back of the Pager.");
                p.gap();
                ui::addf(p, Role::text, "%c %s", ui::ic::clock,
                         include_key_ ? "Writing network, key and contact..." : "Writing network and contact...");
                p.add(Role::muted, "The tag's old content is replaced.");
                break;
            case TagStage::written:
                title(p, ui::ic::check, "Tag ready");
                p.add(Role::strong, "Anyone can tap it with a phone or a");
                p.add(Role::strong, "Pager to join and contact you.");
                if (include_key_) ui::addf(p, Role::warn, "%c Holds your private key: keep it safe.", ui::ic::key);
                keys_hint(p, "done");
                return;
            case TagStage::failed:
                title(p, ui::ic::alert, "Tag");
                warn_lines(p, tag_message_ ? tag_message_ : "That did not work.");
                keys_hint(p, "try again");
                return;
            case TagStage::private_confirm:
                title(p, ui::ic::lock, "Start a private network?");
                p.add(Role::text, "A new secret key is made on this");
                p.add(Role::text, "device. Only people you give a tag");
                p.add(Role::text, "with the key can read it.");
                p.add(Role::muted, "You leave the public channel.");
                hint(p, "Y: start   N: cancel");
                return;
            case TagStage::idle:
                title(p, ui::ic::nfc, "Tag");
                break;
        }
        fit(text, sizeof text, "%s: cancel", keys_.back);
        hint(p, text);
    }

    // ---- state -------------------------------------------------------------
    // Pointers, not references (v0.1.236): an identity change rebuilds the
    // app in place, which needs members without reference type.
    Link* link_;
    Store* store_;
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
    // Radios, tags and setup.
    mesh::Node* lora_{};
    Nfc* nfc_{};
    bool setup_enabled_{}, lora_failed_{}, include_key_{};
    mesh::NodeConfig lora_applied_{};
    std::array<Pending, 8> pending_{};
    std::array<Heard, 16> heard_{};
    std::size_t heard_next_{};
    Contact everyone_{};
    TagStage tag_stage_{TagStage::idle};
    const char* tag_message_{};
    std::uint64_t tag_since_{};
    std::size_t tag_bytes_{}, key_cursor_{}, network_cursor_{}, setup_step_{}, setup_cursor_{}, region_cursor_{};
    Join offer_{};
    Name name_draft_{};
    bool identity_radio_tried_{};
    // Meshtastic private key (v0.1.222); never shown, never in the record.
    mesh::x25519::Key mesh_key_{};
    bool mesh_key_ready_{}, key_load_tried_{}, key_radio_tried_{}, key_radio_on_{}, peers_restored_{};
    std::uint32_t peers_epoch_{};
    // Slow key work on a worker (v0.1.235).
    mesh::Worker* worker_{&mesh::inline_worker()};
    PubJob pub_job_{};
    mesh::x25519::Key mesh_pub_{};
    bool mesh_pub_ready_{};
    CoreKeyJob core_job_{};
    // MeshCore (v0.1.232); the private key is never shown or put in the record.
    mesh::CoreNode* core_{};
    mesh::CoreConfig core_applied_{};
    mesh::ed25519::PublicKey core_pub_{};
    mesh::ed25519::PrivateKey core_prv_{};
    bool core_key_ready_{}, core_failed_{}, core_restored_{};
    std::uint32_t core_epoch_{};
    std::uint64_t core_saved_at_{};
    std::array<std::uint8_t, mesh::CoreNode::saved_max> core_buf_{};
    std::array<char, 64> note_text_{};
    // Hashtag channels (v0.1.234).
    std::array<Contact, core_channels> hashtags_{};
    Name channel_draft_{};
    std::size_t channels_cursor_{};
    bool chans_loaded_{};
    // People nearby and announcing (v0.1.233).
    std::size_t nearby_cursor_{};
    bool announced_{};
    std::uint64_t announced_at_{};
    // SD-card identities (v0.1.236).
    Identity where_{Identity::device};
    bool switched_{};
    std::uint32_t wakes_{};
};

}  // namespace meshable::contacts
