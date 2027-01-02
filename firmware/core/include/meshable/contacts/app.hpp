#pragma once
// Contacts: pair two Meshable devices side by side or tap a join tag, keep
// each other as contacts with their radio settings, and send messages over
// Bluetooth and, when a LoRa radio is attached, over Meshtastic.
//
// Board-independent UI and policy. The host supplies a Link (Bluetooth),
// a Store (persistent record), key events and a 40-column screen of 4 to
// 15 rows (set_rows). Views are described once as ui::Page and laid out per
// device. One owner task calls service(), input() and draw(); nothing blocks.
#include "meshable/base/bytes.hpp"
#include "meshable/base/text.hpp"
#include "chat.hpp"
#include "check_pages.hpp"
#include "place_pages.hpp"
#include "tracker_news.hpp"
#include "core_channels.hpp"
#include "join.hpp"
#include "keys.hpp"
#include "look.hpp"
#include "nfc.hpp"
#include "off_page.hpp"
#include "radio_starts.hpp"
#include "self.hpp"
#include "records.hpp"
#include "time_pages.hpp"
#include "way.hpp"
#include "../mesh/meshcore_node.hpp"
#include "../place/continent.hpp"
#include "../sound/chime.hpp"
#include "../ui/page.hpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <initializer_list>
#include <new>
#include <utility>

namespace meshable::contacts {

// Capitals on a keyboard that has only small letters: for the next letter, or
// until switched off. The host decides, the text cursor shows it (v0.1.246).
enum class Capitals : std::uint8_t { off, next, locked };

// The visual language (look.hpp, way.hpp) is a private base: drawing helpers only.
class App final : private WayLook, private PlaceHost {
public:
    using Row = std::array<char, 41>;
    using Rows = std::array<Row, 13>;
    enum class Power : std::uint8_t { off, starting, on, failed };
    enum class View : std::uint8_t {
        list,
        pairing,
        compare,
        contact,
        remove,
        chat,
        settings,
        pick,
        setup,
        network,
        tag,
        nearby,
        channels,
        invite,
        way,        // which devices messages to a contact travel over (v0.1.250)
        channel,    // one private MeshCore channel: share or leave it (v0.1.250)
        clear,      // delete messages: one conversation's, or all (v0.1.252)
        time,       // what time it is, and the time zone (v0.1.253)
        check,      // what works on this device (v0.1.254)
        places,     // where we are, where others are, the map (v0.1.255)
        help,       // a tracker calls for help (v0.1.265)
        off,        // the screen, the power and the buttons (v0.1.267)
        unreadable  // saved data this version cannot read (v0.1.249)
    };
    // `starting`: wanted, but not running yet. `paused`: not started because
    // it seems to restart the device (v0.1.245).
    enum class Lora : std::uint8_t { absent, off, no_region, on, failed, starting, paused };
    enum class TagStage : std::uint8_t {
        idle,
        reading,
        offer,
        key_choice,
        writing,
        written,
        failed,
        private_confirm,
        leave_confirm,
        code  // the join link as a QR code (v0.1.249)
    };
    enum class Stage : std::uint8_t {
        idle,
        waiting_radio,
        searching,
        connecting,
        code,
        accepted,
        done,
        failed,
        not_found
    };

    // Timing policy (milliseconds).
    static constexpr std::uint64_t search_ms = 180000, connect_ms = 25000, accept_ms = 35000,
                                   settle_ms = 1500, fallback_ms = 8000, send_guard_ms = 30000,
                                   notice_ms = 6000, start_note_ms = 20000, tag_ms = 30000;

    App(Link& link, Store& store, Model model, Version firmware, KeyLabels keys) noexcept
        : link_(&link), store_(&store), model_(model), firmware_(firmware), keys_(keys) {}
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Optional last list item that hands control back to the host. A null
    // label hides the item; take_extra() reports a selection once.
    void set_extra(const char* label) noexcept { extra_ = label; }
    // A keyboard light the host controls (v0.1.245): its row shows the state,
    // take_key_light() reports a wish to change it once. The app stays open.
    enum class Toggle : std::uint8_t { absent, off, on };
    using KeyLight = Toggle;
    void set_key_light(KeyLight state) noexcept { key_light_ = state; }
    bool take_key_light() noexcept {
        const bool requested = key_light_requested_;
        key_light_requested_ = false;
        return requested;
    }
    // Characters go into a message, a name or a channel now.
    bool typing() const noexcept {
        return view_ == View::chat || view_ == View::channels ||
               (view_ == View::setup && setup_step_ == 1) ||
               (view_ == View::time && time_pages_.typing()) ||
               (view_ == View::check && check_pages_.typing()) ||
               (view_ == View::places && place_pages_.typing());
    }
    void show_capitals(Capitals c) noexcept { capitals_ = c; }
    // Sound (v0.1.246). The host owns the speaker: it plays what take_chime()
    // reports, tells the volume with set_sound(), whose row then shows it, and
    // changes it when take_sound() reports the wish. Every call reports once.
    enum class Sound : std::uint8_t { absent, ready, failed };
    void set_sound(Sound state, unsigned percent) noexcept {
        sound_ = state;
        volume_ = static_cast<std::uint8_t>(percent > 100 ? 100 : percent);
    }
    // Vibration, on a device that has a motor; take_vibration() asks to switch it.
    void set_vibration(Toggle state) noexcept { vibration_ = state; }
    bool take_vibration() noexcept {
        const bool requested = vibration_requested_;
        vibration_requested_ = false;
        return requested;
    }
    bool take_sound() noexcept {
        const bool requested = sound_requested_;
        sound_requested_ = false;
        return requested;
    }
    std::optional<sound::Chime> take_chime() noexcept {
        for (std::size_t i = 0; i < sound::chime_count; ++i) {
            const auto bit = static_cast<std::uint8_t>(1u << i);
            if (!(chimes_ & bit)) continue;
            chimes_ = static_cast<std::uint8_t>(chimes_ & ~bit);
            return static_cast<sound::Chime>(i);
        }
        return {};
    }
    // Switching off (v0.1.267). The host offers it when it can do it, turns the
    // screen dark when take_dark() says so, and ends the program when leaving()
    // is something and left() says that nothing is left to save.
    void offer_off(bool on) noexcept { off_offered_ = on; }
    // The page for it, from wherever its user is; back returns there.
    void open_off() noexcept {
        if (!off_offered_ || !begun_ || view_ == View::off) return;
        active_ = true;
        off_from_ = view_;
        view_ = View::off;
        off_page_.open();
    }
    bool take_dark() noexcept {
        const bool requested = dark_requested_;
        dark_requested_ = false;
        return requested;
    }
    Off leaving() const noexcept { return off_page_.leaving(); }
    bool left() const noexcept { return left_ && !store_->writing(); }
    bool take_extra() noexcept {
        const bool requested = extra_requested_;
        extra_requested_ = false;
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
    // The device's clock (v0.1.253). Without one, or while it is not set,
    // messages say how long ago they came.
    void attach_clock(clocks::Clock* clock) noexcept { clock_ = clock; }
    // The time for a status row, or nothing while it is not known.
    void clock_text(char* out, std::size_t size) const noexcept {
        const auto m = clock_ ? clock_->here(now_) : std::nullopt;
        if (m)
            clocks::time_words(*m, clock_->look().hours24, out, size);
        else if (size)
            out[0] = 0;
    }
    // ---- places (v0.1.255) --------------------------------------------------------
    // The finder is fed by whoever listens to the GPS receiver (clock/keeper.hpp);
    // the viewer draws maps from the card and outlives a change of identity.
    void attach_places(map::Viewer* viewer) noexcept {
        places_on_ = true;
        places_.viewer = viewer;
    }
    // Maps on their way (v0.1.258), which outlive a change of identity, too.
    // `device`: where the device keeps what belongs on no card.
    void attach_passing(map::Passing* passing, Store* device) noexcept {
        places_.passing = passing;
        device_store_ = device;
        home_known_ = lent_.known = false;  // read when needed: the store may open later
    }
    // The route its owner walks (v0.1.260), which outlives a change of identity
    // like the maps: somebody may have to find the way back.
    void attach_ways(places::WayKeeper* ways) noexcept {
        places_.ways = ways;
        way_seen_ = 0;
    }
    bool tracking() const noexcept { return places_.ways && places_.ways->way()->running(); }
    // Wi-Fi or a stream over Bluetooth is running, and why the screen should
    // tell: maps are on their way.
    bool passing_maps() const noexcept { return places_.passing && places_.passing->mover.busy(); }
    places::Finder& finder() noexcept { return places_.finder; }
    bool sharing_place() const noexcept { return places_.shares.size() != 0; }
    const PlaceData& place_data() const noexcept { return places_; }
    PlaceHost& place_host() noexcept { return *this; }
    // The map is on the screen: a trackball moves it, and so does a finger. A
    // device with a wheel leaves that to the letters.
    bool map_open() const noexcept {
        return view_ == View::places && active_ && place_pages_.map_open();
    }
    void map_pan(int dx, int dy) noexcept { place_pages_.map().pan(dx, dy); }
    // A finger at x, y of the picture; above it: the title, which leads back.
    void map_touch(int x, int y) noexcept {
        if (!place_pages_.touch(x, y, now_)) places_left();
    }
    // What picture rows of the last drawn screen show.
    const ui::Picture* picture() const noexcept {
        return map_open() ? place_pages_.map().painted() : nullptr;
    }
    // ---- the device check (v0.1.254) ------------------------------------------
    // The report the check shows and fills; check_service.hpp feeds it.
    void attach_checks(checks::Report* report) noexcept { checks_ = report; }
    // The user is trying this part now: the host makes it heard, felt or seen,
    // whatever the settings say.
    bool trying(checks::Part part) const noexcept {
        return view_ == View::check && active_ && check_pages_.trying(part);
    }
    bool take_check_chime() noexcept { return check_pages_.take(CheckPages::Wish::chime); }
    bool take_check_shake() noexcept { return check_pages_.take(CheckPages::Wish::shake); }
    bool take_check_done() noexcept { return check_pages_.take(CheckPages::Wish::tell); }
    // The keyboard light: as the host means it, or blinking while it is tried.
    bool key_light(bool wanted) const noexcept {
        return trying(checks::Part::light) ? now_ / 600 % 2 == 0 : wanted;
    }
    // A tap at this distance from the middle of the words to tap, in pixels.
    std::size_t check_column() const noexcept { return check_pages_.target_column(); }
    void check_touched(int x, int y) noexcept {
        if (checks_) check_pages_.touched(x, y, *checks_);
    }
    // What the report is made of.
    struct Traffic {
        std::uint32_t sent{}, heard{};
    };
    Traffic radio_traffic() const noexcept {
        if (core_ && core_->running())
            return {core_->stats().sent, core_->stats().received + core_->stats().ignored};
        if (lora_) return {lora_->stats().sent, lora_->stats().received + lora_->stats().ignored};
        return {};
    }
    struct Battery {
        unsigned percent{};
        bool external{};
    };
    std::optional<Battery> battery() const noexcept { return battery_; }
    Sound sound_state() const noexcept { return sound_; }
    unsigned volume() const noexcept { return volume_; }
    Toggle vibration_state() const noexcept { return vibration_; }
    KeyLight key_light_state() const noexcept { return key_light_; }
    bool reads_tags() const noexcept { return nfc_; }
    Identity identity() const noexcept { return where_; }
    const clocks::Clock* clock() const noexcept { return clock_; }

    // Device builds show a short first-run setup when the app first opens.
    void set_first_run_setup(bool on) noexcept { setup_enabled_ = on; }

    Lora lora_state() const noexcept {
        if (!lora_ && !core_) return Lora::absent;
        if (!saved_.lora) return Lora::off;
        const auto waiting = radio_ == Radio::paused ? Lora::paused : Lora::starting;
        if (use_meshcore()) {
            if (core_->running()) return Lora::on;
            return core_starts_.failed() ? Lora::failed : waiting;
        }
        if (!lora_ || !saved_.settings.meshtastic.set()) return Lora::no_region;
        if (lora_->running()) return Lora::on;
        return lora_starts_.failed() ? Lora::failed : waiting;
    }
    // ---- start-up (v0.1.245) -------------------------------------------------
    // The device starts its LoRa radio once the first screen is up: starting
    // it takes a moment and the most power, and until then the user sees
    // nothing. Keys are made meanwhile.
    void hold_radio(bool hold) noexcept {
        if (radio_ != Radio::paused) radio_ = hold ? Radio::held : Radio::free;
    }
    // The device restarted again and again right after starting: leave LoRa
    // off for now, so it stays usable. Turning LoRa on, or a normal restart,
    // tries again. Not saved.
    void pause_radio() noexcept { radio_ = Radio::paused; }
    // The battery, where the device can measure it (v0.1.248). Passing on what
    // others send costs power and current peaks a nearly empty battery may not
    // give, so it rests below 15% until charging or back above 20%. The
    // owner's own messages are sent as always.
    void set_battery(unsigned percent, bool external_power) noexcept {
        battery_low_ = !external_power && percent < (battery_low_ ? 20u : 15u);
        battery_ = Battery{percent, external_power};
    }
    bool battery_low() const noexcept override { return battery_low_; }
    // Shown on the first screen for a while, e.g. why the device restarted.
    // The text must outlive the app (a literal).
    void set_start_note(const char* text) noexcept { start_note_ = text; }
    // Bluetooth and LoRa status chips for a device status row (markup).
    void status_line(char* out, std::size_t size) const noexcept { status_chips(out, size); }
    // Short LoRa status for a device header.
    void lora_badge(char* out, std::size_t size) const noexcept {
        switch (lora_state()) {
            case Lora::on:
                fit(out, size, "LORA ON");
                break;
            case Lora::no_region:
                fit(out, size, "LORA SET UP");
                break;
            case Lora::failed:
                fit(out, size, "LORA ERROR");
                break;
            case Lora::starting:
                fit(out, size, "LORA ...");
                break;
            case Lora::paused:
                fit(out, size, "LORA PAUSED");
                break;
            default:
                fit(out, size, "LORA OFF");
                break;
        }
    }
    // How often the LoRa chip stopped answering or did not start (v0.1.250).
    unsigned radio_troubles() const noexcept {
        return lora_starts_.troubles() + core_starts_.troubles();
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
    const Trackers& trackers() const noexcept { return trackers_; }
    std::uint32_t node_number() const noexcept { return self::node_from(saved_.id); }
    // Shows what a join link offers, exactly as if read from a tag.
    bool offer_join(std::string_view url) noexcept {
        const auto j = parse_join_url(url);
        if (!j) return false;
        offer(*j, false);
        active_ = true;
        return true;
    }
    TagStage tag_stage() const noexcept { return tag_stage_; }
    // MeshCore channel chats: fifteen 0xFF bytes, then 0xFE down to 0xFB for
    // hashtag channels (v0.1.234, slots 1-4) and to 0xF7 for private ones
    // (v0.1.250, slots 5-8); slot 0 is Everyone (all 0xFF).
    static constexpr std::size_t core_channels = records::hashtag_slots + records::private_slots;
    static bool private_slot(std::size_t slot) noexcept { return slot > records::hashtag_slots; }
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
    // The joined channels the list shows (MeshCore only).
    std::size_t channel_count() const noexcept {
        if (!use_meshcore()) return 0;
        std::size_t n = 0;
        for (const auto& c : channels_)
            n += !c.card.name.empty();
        return n;
    }
    // The k-th joined channel's slot (1..8).
    std::size_t channel_at(std::size_t k) const noexcept {
        for (std::size_t i = 0; i < channels_.size(); ++i)
            if (!channels_[i].card.name.empty() && k-- == 0) return i + 1;
        return 0;
    }
    // A person or a channel of ours; never null.
    const char* name_of(const DeviceId& id) const noexcept {
        const auto* c = is_channel(id) ? channel_contact(id) : saved_.book.find(id);
        return c ? c->card.name.chars.data() : "";
    }
    const Contact* channel_contact(const DeviceId& id) const noexcept {
        const auto slot = channel_slot(id);
        if (slot == 0) return &everyone_;
        if (slot > channels_.size() || channels_[slot - 1].card.name.empty()) return nullptr;
        return &channels_[slot - 1];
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
        if (begun_ && view_ == View::list) first_screen();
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
        if (n != Network::meshtastic)
            return compare(saved_.settings.meshcore, c.card.settings.meshcore);
        const auto &ours = saved_.settings.meshtastic, &theirs = c.card.settings.meshtastic;
        if (ours == theirs) return compare(ours, theirs);
        // "Not chosen" is a slot too: the public channel's, or that of our name.
        return compare(on_slot(ours, saved_.channel), on_slot(theirs, Channel{}));
    }
    // The settings with the frequency slot they mean on this channel.
    static MeshtasticSettings on_slot(MeshtasticSettings s, const Channel& channel) noexcept {
        if (!s.slot)
            if (const auto p = mesh::meshtastic::params(s, channel)) s.slot = p->slot;
        return s;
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
        if (mt) {
            next.meshtastic = c->card.settings.meshtastic;
            if (!next.meshtastic.slot) public_slot(next.meshtastic);
        }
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
        if (leaving() != Off::nothing) return service_leaving();
        // v0.1.236: an SD card went in or came out; this rebuilds the app.
        if (store_->identity_waiting() && change_identity()) return;
        if (start_over_ && start_over()) return;
        if (!begun_) begin();
        if (store_->identity() != where_) {  // a card that could not be read went in or out
            where_ = store_->identity();
            if (where_ == Identity::card_unreadable)
                note("Could not read the SD card identity.", View::list);
        }
        Event e{};
        for (unsigned i = 0; i < 8 && link_->poll(e); ++i)
            handle(e);
        pairing_timers();
        if (in_flight_ && now_ - in_flight_since_ >= send_guard_ms) {
            bt_result(in_flight_, false, Failure::timeout);
            in_flight_ = 0;
        }
        service_lora();
        service_clock();
        service_tag();
        service_check();
        service_places();
        if ((power_ == Power::on && !in_flight_) || lora_running()) send_next();
        if (view_ == View::chat && active_) chat_.read(selected_);
        keep_place_news();
        look_for_news();
        keep_chats();
        const unsigned radios = (lora_running() ? 1u : 0u) | (power_ == Power::on ? 2u : 0u) |
                                (places_.passing && places_.passing->mover.on_wifi() ? 4u : 0u) |
                                (places_.finder.wanted(now_) ? 8u : 0u);
        radio_changes_ += radios != radios_;
        radios_ = radios;
    }
    // Changes with every radio that goes on or off: that is when the supply dips.
    std::uint32_t radio_changes() const noexcept { return radio_changes_; }

    void input(Key key, char c, std::uint64_t now) noexcept {
        now_ = now;
        const char lower = base::lower(c);
        const auto view = view_;
        const auto stage = stage_;
        if ((key == Key::up || key == Key::down) && text_view()) {
            scroll_text(key == Key::down);
            return;
        }
        // Nothing is chosen that is out of sight: the first press shows it.
        if (key == Key::select && choice_hidden()) {
            text_scroll_ = 0;
            return;
        }
        dispatch(key, c, lower);
        if (view_ != view || stage_ != stage) text_scroll_ = 0;
    }

private:
    void dispatch(Key key, char c, char lower) noexcept {
        switch (view_) {
            case View::list:
                list_input(key, lower);
                break;
            case View::pairing:
                pairing_input(key, lower);
                break;
            case View::compare:
                compare_input(key, lower);
                break;
            case View::contact:
                contact_input(key);
                break;
            case View::remove:
                remove_input(key, lower);
                break;
            case View::chat:
                chat_input(key, c);
                break;
            case View::settings:
                settings_input(key);
                break;
            case View::pick:
                pick_input(key);
                break;
            case View::setup:
                setup_input(key, c);
                break;
            case View::network:
                network_input(key);
                break;
            case View::tag:
                tag_input(key, lower);
                break;
            case View::nearby:
                nearby_input(key);
                break;
            case View::channels:
                channels_input(key, c);
                break;
            case View::invite:
                invite_input(key, lower);
                break;
            case View::way:
                way_input(key);
                break;
            case View::channel:
                channel_input(key);
                break;
            case View::clear:
                clear_input(key);
                break;
            case View::time:
                time_input(key, c);
                break;
            case View::check:
                check_input(key, c);
                break;
            case View::places:
                places_input(key, c, lower);
                break;
            case View::off:
                off_input(key);
                break;
            case View::help:
                help_input(key);
                break;
            case View::unreadable:
                unreadable_input(key);
                break;
        }
    }

public:
    // Describes the current view; ui::layout fits it to a device.
    void draw(ui::Page& page) const noexcept {
        page.clear();
        switch (view_) {
            case View::list:
                draw_list(page);
                break;
            case View::pairing:
                draw_pairing(page);
                break;
            case View::compare:
                draw_compare(page);
                break;
            case View::contact:
                draw_contact(page);
                break;
            case View::remove:
                draw_remove(page);
                break;
            case View::chat:
                draw_chat(page);
                break;
            case View::settings:
                draw_settings(page);
                break;
            case View::pick:
                draw_pick(page);
                break;
            case View::setup:
                draw_setup(page);
                break;
            case View::network:
                draw_network_view(page);
                break;
            case View::tag:
                draw_tag(page);
                break;
            case View::nearby:
                draw_nearby(page);
                break;
            case View::channels:
                draw_channels(page);
                break;
            case View::invite:
                draw_invite(page);
                break;
            case View::way:
                draw_way(page);
                break;
            case View::channel:
                draw_channel(page);
                break;
            case View::clear:
                draw_clear(page);
                break;
            case View::time:
                if (clock_) time_pages_.draw(page, *clock_, now_, keys_);
                break;
            case View::check:
                if (checks_) check_pages_.draw(page, *checks_, check_peers(), keys_);
                break;
            case View::places:
                place_pages_.draw(page, places_, *this, now_, keys_);
                break;
            case View::off:
                off_page_.draw(page, model_, battery_ && battery_->external, keys_);
                break;
            case View::help:
                draw_help(page);
                break;
            case View::unreadable:
                draw_unreadable(page);
                break;
        }
        page.scroll += text_scroll();
        if (sharing_place()) mark(page.title, ui::ic::pin);
        if (tracking()) mark(page.title, ui::ic::steps);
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
    // The last save went well, too (v0.1.254).
    bool saving() const noexcept { return store_ok_ && !save_failed_; }

private:
    struct Candidate {
        Address address{};
        Name name{};
    };
    enum class Item : std::uint8_t {
        new_message,
        new_place,
        contact,
        pair,
        settings,
        power,
        extra,
        light,
        sound,
        vibration,
        everyone,
        network,
        channel,
        time,
        check,
        places,
        off
    };

    // ---- lifecycle ---------------------------------------------------------
    void begin() noexcept {
        begun_ = true;
        where_ = store_->identity();
        const auto read = store_->load(saved_);
        if (read != StoreRead::ok) reset(saved_);
        switch (read) {
            case StoreRead::ok:
                break;
            case StoreRead::empty:
                break;
            case StoreRead::corrupt:
                note("Saved contacts were damaged; not loaded.", View::list);
                break;
            case StoreRead::error:
                store_ok_ = false;
                note("Device storage unavailable.", View::list);
                break;
            case StoreRead::newer:  // nothing is written over it before the user decides
                store_ok_ = false;
                ask_unreadable_ = true;
                break;
        }
        if (saved_.bluetooth) power_on();
        load_mine();
        load_chats();
        for (std::size_t i = 0; i < saved_.book.size();) {  // doubles saved before v0.1.251
            const Card card = saved_.book.at(i)->card;
            const bool met = one_person(card);
            if (met) persist();
            i = met ? 0 : i + 1;
        }
        know_trackers();
        // Not over a record that could not be read: it stays as it is until the
        // user does something that has to be saved.
        if ((read == StoreRead::ok || read == StoreRead::empty) &&
            (lora_ || nfc_ || setup_enabled_))
            ensure_identity();
        everyone_.card.id = everyone_id();
        everyone_.card.name.assign("Everyone");
        everyone_.card.node = mesh::meshtastic::broadcast;
        if (active_) first_screen();
        if (start_note_) {
            note(start_note_, View::list);
            notice_until_ = now_ + start_note_ms;
            start_note_ = nullptr;
        }
        if (switched_) {
            switched_ = false;
            ++wakes_;  // lights a dark screen: the user sees who they are now
            if (where_ == Identity::card)
                note(read == StoreRead::empty ? "New SD card: starting a new identity."
                                              : "Now using the identity on this SD card.",
                     View::list);
            else
                note(where_ == Identity::card_unreadable ? "Could not read the SD card identity."
                                                         : "SD card out: using the base identity.",
                     View::list);
        }
    }

    // ---- conversations on the card (v0.1.252) -----------------------------------
    // Messages of an SD card identity are kept on that card. Without a card
    // they are in memory only: nothing is put into internal flash silently.
    void load_chats() noexcept {
        if (chats_loaded_ || !saved_.has_identity || !store_->keeps_chats()) return;
        chats_loaded_ = true;
        const bool good = store_->load_chats(saved_.id, chat_, now_);
        kept_epoch_ = chat_.epoch() - !good;
        kept_erasures_ = chat_.erasures() - !good;
        // The contact may have been removed on a device without this version.
        chat_.keep_only([this](const DeviceId& id) {
            return is_channel(id) || saved_.book.find(id) != nullptr;
        });
        // Pieces of paths that a version before v263 took for messages.
        chat_.remove([this](const Entry& e) {
            return !is_channel(e.peer) && (is_tracker(e.peer) || for_devices(e.text.chars.data()));
        });
    }
    void keep_chats() noexcept {
        load_chats();  // an identity made just now
        if (!chats_loaded_ || !store_ok_ || chat_.epoch() == kept_epoch_) return;
        store_->keep_chats(saved_.id, chat_, chat_.erasures() != kept_erasures_);
        kept_epoch_ = chat_.epoch();
        kept_erasures_ = chat_.erasures();
    }

    // ---- identity change (v0.1.236) -------------------------------------------
    // Waits while key work is out on the worker (well under a second), then
    // saves what the radios learned, stops them and forgets what they hold,
    // switches the store and rebuilds the app from the new identity. Returns
    // true once switched.
    bool change_identity() noexcept {
        if (begun_ && !leave_identity()) return false;
        store_->switch_identity();
        if (begun_) {
            rebuild();
            switched_ = true;
        }
        return true;
    }
    // For the last time: what was said, and all that a change of identity saves.
    // Key work still out is not waited for longer than the host waits.
    void service_leaving() noexcept {
        if (left_) return;
        keep_chats();
        left_ = !begun_ || leave_identity();
    }
    bool leave_identity() noexcept {
        if (pub_job_.busy() || core_job_.busy() || (lora_ && lora_->working()) ||
            (core_ && core_->working()))
            return false;
        if (lora_ && lora_->running() && lora_->pki() && peers_restored_ &&
            lora_->key_epoch() != peers_epoch_)
            save_peers();
        if (names_changed_) save_names();
        if (core_ && core_restored_ && core_->epoch() != core_epoch_) save_core();
        if (core_ && core_restored_ && core_->places_epoch() != places_epoch_) save_places();
        if (lora_) (void)lora_->forget_identity();
        if (core_) (void)core_->forget_identity();
        stop_tag();
        check_pages_.leave();
        service_check();
        power_off();
        return true;
    }

    // ---- saved data this version cannot read (v0.1.249) -------------------------
    // The first thing shown: that question, then the setup, else the list.
    void first_screen() noexcept {
        if (ask_unreadable_) {
            view_ = View::unreadable;
            key_cursor_ = 0;
        } else if (setup_enabled_ && !saved_.setup_done)
            start_setup();
    }
    void unreadable_input(Key key) noexcept {
        if (moved(key, key_cursor_, 2)) return;
        if (key == Key::select && key_cursor_ == 1) {
            start_over_ = true;  // from the main loop: this object is built anew
        } else if (key == Key::select || key == Key::back) {
            ask_unreadable_ = false;
            view_ = View::list;
            first_screen();
        }
    }
    void draw_unreadable(ui::Page& p) const noexcept {
        p.tone = tone_danger;
        title(p, ui::ic::lock, "Saved data not readable");
        ui::para(p, Role::text,
                 where_ == Identity::card ? "This version cannot read the contacts and keys on "
                                            "this SD card. They are still there."
                                          : "This version cannot read the contacts and keys on "
                                            "this device. They are still there.");
        p.add(Role::muted, "The newest version may bring them back.");
        if (const auto* n = notice()) notice_lines(p, n);
        answers(p, {{ui::mint, ui::ic::check, "Go on, but save nothing"},
                    {ui::coral, ui::ic::cross, "Erase them and start new"}});
        keys_hint(p, "choose");
    }
    bool start_over() noexcept {
        if (!leave_identity()) return false;
        start_over_ = false;
        if (!store_->start_over()) {
            note("Could not erase the saved data.", View::unreadable);
            return false;
        }
        rebuild();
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
        const auto key_light = key_light_;
        const auto speaker = sound_;
        const auto vibration = vibration_;
        const auto volume = volume_, chimes = chimes_;
        const auto rows = rows_;
        auto* lora = lora_;
        auto* core = core_;
        auto* nfc = nfc_;
        auto* worker = worker_;
        auto* clock = clock_;
        auto* checks = checks_;
        auto* viewer = places_.viewer;
        auto* passing = places_.passing;
        auto* ways = places_.ways;
        auto* device_store = device_store_;
        const bool places_on = places_on_, off_offered = off_offered_;
        place_pages_.leave();
        const auto battery = battery_;
        const auto arrivals = arrivals_, codes = codes_, wakes = wakes_;
        const auto radio = radio_;
        const bool battery_low = battery_low_;
        const auto now = now_;
        this->~App();
        new (this) App(*link, *store, model, firmware, keys);
        active_ = active;
        setup_enabled_ = setup;
        extra_ = extra;
        key_light_ = key_light;
        sound_ = speaker;
        vibration_ = vibration;
        volume_ = volume;
        chimes_ = chimes;
        rows_ = rows;
        lora_ = lora;
        core_ = core;
        nfc_ = nfc;
        worker_ = worker;
        clock_ = clock;
        checks_ = checks;
        places_on_ = places_on;
        off_offered_ = off_offered;
        places_.viewer = viewer;
        places_.passing = passing;
        places_.ways = ways;
        device_store_ = device_store;
        battery_ = battery;
        arrivals_ = arrivals;
        codes_ = codes;
        wakes_ = wakes;
        radio_ = radio;
        battery_low_ = battery_low;
        now_ = now;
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
        save_failed_ = !store_->save(saved_);
        if (save_failed_) note("Could not save contacts.", View::list);
    }
    // Kept in memory only if this fails.
    void save_blob(const char* name, const std::uint8_t* data, std::size_t size) noexcept {
        if (store_ok_) (void)store_->save_blob(name, data, size);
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
        return self::card(saved_, model_, firmware_,
                          core_key_ready_ ? core_pub_ : mesh::ed25519::PublicKey{});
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

    // First start: a random device ID, and a readable default name built from
    // the Bluetooth address or, before Bluetooth ever ran, from the ID.
    Name default_name() const noexcept {
        char text[name_max + 1];
        const auto* from = self_.empty() ? saved_.id.data() : self_.bytes.data();
        fit(text, sizeof text, "%s %02X%02X",
            model_ == Model::tdeck_plus ? "T-Deck"
            : model_ == Model::pager    ? "Pager"
                                        : "Meshable",
            from[1], from[0]);
        Name name{};
        name.assign(text);
        return name;
    }
    void ensure_identity() noexcept {
        if (saved_.has_identity) return;
        DeviceId id{};
        if (!link_->random(id.data(), id.size()) || is_zero(id)) {
            note("Could not create a device ID.");
            return;
        }
        // A name chosen in setup (before the radio could make an ID) is kept.
        saved_.id = id;
        if (saved_.name.empty()) saved_.name = default_name();
        saved_.has_identity = true;
        persist();
    }

    bool apply_settings(const RadioSettings& next) noexcept {
        if (!valid(next)) return false;
        if (next.meshtastic != saved_.settings.meshtastic)
            saved_.book.forget_heard(Network::meshtastic);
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
            case EventKind::found:
                found(e);
                break;
            case EventKind::code:
                if (stage_ == Stage::searching || stage_ == Stage::connecting) {
                    peer_ = e.peer;
                    if (const auto* c = candidate(e.peer)) peer_name_ = c->name;
                    code_ = e.value % 1000000;
                    // A tracker shows nothing and is asked nothing: that somebody
                    // holds its button is its yes, and what comes of it is checked in
                    // paired() (owner, 2026-12-31).
                    if (tracker_named(peer_name_)) {
                        link_->confirm(e.peer, true);
                        stage(Stage::accepted);
                        break;
                    }
                    stage(Stage::code);
                    ++codes_;
                    ring(Chime::pairing);
                } else {
                    link_->confirm(e.peer, false);  // not ours to answer
                }
                break;
            case EventKind::paired:
                paired(e);
                break;
            case EventKind::pair_failed:
                if (stage_ != Stage::idle && stage_ != Stage::done && e.peer == peer_)
                    fail_pairing(e.failure);
                break;
            case EventKind::received:
                received(e);
                break;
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

    using Chime = sound::Chime;
    void ring(Chime c) noexcept {
        chimes_ = static_cast<std::uint8_t>(chimes_ | 1u << static_cast<unsigned>(c));
    }
    void arrived(Chime c) noexcept {
        ++arrivals_;
        ring(c);
    }
    // The same person met twice (v0.1.251): heard over LoRa first and listed
    // by number or key, and now known by their own card. One entry is left,
    // with the messages, the unsent words and the place on the screen.
    bool one_person(const Card& card) noexcept {
        auto& book = saved_.book;
        bool met = false;
        while (const auto heard = book.heard_as(card)) {
            const auto was = book.at(*heard)->card.id;
            if (auto* c = find_person(card.id)) {
                c->heard |= book.at(*heard)->heard;
                const auto row = first_person_row() + *heard;
                book.remove(*heard);
                if (cursor_ == row)
                    cursor_ = first_person_row() + *book.index_of(card.id);
                else if (cursor_ > row)
                    --cursor_;
            } else {
                book.at(*heard)->card.id = card.id;
            }
            chat_.move(was, card.id);
            if (selected_ == was) selected_ = card.id;
            if (draft_peer_ == was) draft_peer_ = card.id;
            if (other_draft_.peer == was) other_draft_.peer = card.id;
            if (draft_peer_ == other_draft_.peer && draft_.empty()) {
                draft_ = other_draft_.text;
                other_draft_ = Draft{};
            }
            met = true;
        }
        return met;
    }
    Contact* find_person(const DeviceId& id) noexcept {
        const auto i = saved_.book.index_of(id);
        return i ? saved_.book.at(*i) : nullptr;
    }
    // Paired before they used MeshCore, so their card had no key for it. A key
    // that is known stays: only pairing again replaces it.
    bool learn_core_key(Contact& c, const mesh::ed25519::PublicKey& key) noexcept {
        if (c.card.has_meshcore_key() || key == mesh::ed25519::PublicKey{}) return false;
        c.card.meshcore_key = key;
        const Card card = c.card;
        one_person(card);
        if (mc_running()) (void)core_->add_peer(key, card.name.view());
        return true;
    }
    void received(const Event& e) noexcept {
        auto* c = saved_.book.find(e.peer);
        if (!c) return;  // the link only accepts trusted peers; never show strangers
        const auto id = c->card.id;
        const bool newer = saved_.book.refresh(*c, e.frame.sender);
        if (learn_core_key(*c, e.frame.meshcore_key) || newer) persist();
        chat_.reachable(id, now_);
        if (path_in_message(id, e.frame.text)) return;
        const auto time = e.frame.meshcore_time;
        const auto on_meshcore = time ? core_number(time, e.frame.text) : 0;
        keep_message(id, e.frame, on_meshcore);
    }
    // Into the chat with them. A place that came as a message is on the map, and is
    // news about a place: nothing that waits to be read.
    void keep_message(const DeviceId& id, const Frame& f, std::uint32_t on_meshcore = 0) noexcept {
        if (chat_.receive(id, f, now_, on_meshcore) != Chat::Arrival::added) return;
        arrived(Chime::message);
        if (place_in_message(id, f.text)) chat_.read_one(id, f.id);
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
    // The longest message for this contact on the network running now
    // (v0.1.244): MeshCore carries 160 bytes, a channel's sender name included.
    std::size_t text_limit(const Contact& c) const noexcept {
        if (!mc_running()) return text_max;
        if (is_channel(c.card.id)) return core_->channel_room();
        return c.card.has_meshcore_key() && c.via != Via::bluetooth ? mesh::meshcore::max_text
                                                                    : text_max;
    }
    void note_limit(std::size_t limit) noexcept {
        char text[48];
        fit(text, sizeof text, "Longest message here: %u characters.",
            static_cast<unsigned>(limit));
        note_copy(text, view_);
    }
    // What this radio cannot do is refused at the picker rather than ending in
    // LORA ERROR: 2.4 GHz on an SX1262, the 2 m amateur bands on both chips,
    // the widest 2.4 GHz presets on an LR1121.
    bool region_usable(const meshtastic::Region& r) const noexcept {
        return !lora_ || lora_->can({r.code, r.default_preset, 0});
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
            case Via::bluetooth:
                r.bluetooth = bt;
                break;
            case Via::meshtastic:
                r.lora = lo;
                break;
            case Via::all:
                r.bluetooth = bt;
                r.lora = lo;
                break;
            case Via::automatic:
                if (bt)
                    r.bluetooth = true;
                else
                    r.lora = lo;
                break;
        }
        return r;
    }
    static std::uint32_t packet_id(std::uint64_t id) noexcept {
        const auto low = static_cast<std::uint32_t>(id);
        return low ? low : static_cast<std::uint32_t>(id >> 32) | 1u;
    }

    // Sends the oldest message that can go now. One that has to wait, for
    // Bluetooth to be on or free, does not hold up the others (v0.1.247).
    void send_next() noexcept {
        for (std::size_t i = 0; i < chat_.size(); ++i) {
            const auto& entry = *chat_.at(i);
            if (Chat::is_due(entry, now_) && send(entry)) return;
        }
    }
    // One attempt. False if nothing was done because the message must wait.
    bool send(const Entry& entry) noexcept {
        const bool channel = is_channel(entry.peer);
        const auto* c = channel ? channel_contact(entry.peer) : saved_.book.find(entry.peer);
        if (!c) return false;
        const auto token = entry.token;
        // Other words wait until a radio is on again. A place would be an old
        // one then, and look like where we are.
        if (tells_place(entry.text) && now_ - entry.created > Chat::give_up_ms)
            return chat_.not_delivered(token, Failure::out_of_range, now_);
        auto route = route_for(*c);
        // A network key goes to this contact alone, or not at all.
        if (route.lora && !channel && holds_key(entry.text) && !private_to(*c)) route.lora = false;
        if (route.bluetooth && in_flight_) return false;  // one Bluetooth message at a time
        if (!route.bluetooth && !route.lora) {
            // Nothing can carry it now. Bluetooth-only contacts keep the old
            // behaviour: they wait while Bluetooth is off (no attempt made).
            if (power_ != Power::on && !lora_running()) return false;
            if (c->paired() && c->via != Via::meshtastic && power_ != Power::on) return false;
            chat_.attempt(token, now_);
            chat_.not_delivered(token, Failure::out_of_range, now_);
            return true;
        }
        if (!entry.id) {
            std::uint64_t id = 0;
            if (!link_->random(reinterpret_cast<std::uint8_t*>(&id), sizeof id) || !id ||
                !chat_.assign(token, id)) {
                chat_.not_delivered(token, Failure::busy, now_);
                return true;
            }
        }
        Pending pend{token, false, false, c->via == Via::automatic && !channel, false};
        chat_.attempt(token, now_);
        if (route.bluetooth) {
            Frame f{};
            f.id = entry.id;
            f.text = entry.text;
            f.sender = saved_.settings;
            if (core_key_ready_) f.meshcore_key = core_pub_;
            if (mc_running() && c->card.has_meshcore_key())
                f.meshcore_time =
                    core_->time_of(c->card.meshcore_key, entry.text.view(), entry.token);
            if (link_->send(c->address, f, token)) {
                in_flight_ = token;
                in_flight_since_ = now_;
                pend.bt = true;
            }
        }
        // Written while another network ran: say so instead of trying forever.
        const bool fits = entry.text.size() <= text_limit(*c);
        if (route.lora && fits && send_lora(*c, entry)) pend.lora = pend.on_air = true;
        if (!pend.bt && !pend.lora) {
            chat_.not_delivered(token, route.lora && !fits ? Failure::too_long : Failure::busy,
                                now_);
            return true;
        }
        remember(pend);
        return true;
    }
    bool send_lora(const Contact& c, const Entry& entry) noexcept {
        if (!is_channel(c.card.id) && holds_key(entry.text) && !private_to(c)) return false;
        if (mc_running()) {
            if (is_channel(c.card.id))
                return core_->send_channel(channel_slot(c.card.id), entry.text.chars.data(),
                                           entry.token);
            if (!c.card.has_meshcore_key()) return false;
            return core_->send_text(c.card.meshcore_key, entry.text.chars.data(), entry.token);
        }
        const auto utc = clock_ ? clock_->at(now_) : 0;
        return lora_ && lora_->send_text(
                            c.card.id == everyone_id() ? mesh::meshtastic::broadcast : c.card.node,
                            entry.text.chars.data(), packet_id(entry.id), entry.token,
                            utc ? utc + static_cast<std::uint32_t>(meeting_ms / 1000) : 0);
    }

    // Outstanding sends per message: delivered when either path succeeds,
    // failed only when every path tried has failed.
    struct Pending {
        std::uint32_t token{};
        bool bt{}, lora{}, fallback{};
        bool on_air{};  // sent over LoRa, whatever came of it
    };
    // Index of the outstanding record for a token; pending_.size() if none.
    std::size_t pending_index(std::uint32_t token) const noexcept {
        for (std::size_t i = 0; i < pending_.size(); ++i)
            if (token && pending_[i].token == token) return i;
        return pending_.size();
    }
    void forget_pending(std::size_t i) noexcept { pending_[i] = Pending{}; }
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
    // A message got through. Nobody confirms one to a channel: it is on the air.
    void arrived_there(std::uint32_t token, bool proven) noexcept {
        const auto* e = static_cast<const Chat&>(chat_).find(token);
        if (e && is_channel(e->peer))
            chat_.sent(token);
        else
            chat_.delivered(token, proven);
    }
    // Bluetooth receipts come over the encrypted link of a paired device.
    void bt_result(std::uint32_t token, bool ok, Failure why) noexcept {
        if (share_answered(token, ok, true)) return;
        const auto i = pending_index(token);
        if (i == pending_.size()) {
            if (ok)
                arrived_there(token, true);
            else
                chat_.not_delivered(token, why, now_);
            return;
        }
        pending_[i].bt = false;
        if (ok) {
            arrived_there(token, true);
            forget_pending(i);
            return;
        }
        if (pending_[i].lora) return;  // still waiting for the LoRa path
        if (pending_[i].fallback && why == Failure::out_of_range) {
            // Auto: Bluetooth could not reach them; try Meshtastic now.
            const auto* e = static_cast<const Chat&>(chat_).find(token);
            const auto* c = e ? saved_.book.find(e->peer) : nullptr;
            if (c && e && lora_reaches(*c) && send_lora(*c, *e)) {
                pending_[i].lora = pending_[i].on_air = true;
                pending_[i].fallback = false;
                return;
            }
        }
        const bool on_air = pending_[i].on_air;
        forget_pending(i);
        chat_.not_delivered(token, why, now_, on_air);
    }
    // What a radio says became of something this device sent.
    void lora_result(std::uint32_t token, bool ok, bool proven, Failure why) noexcept {
        if (share_answered(token, ok)) return;
        if (ok)
            lora_delivered(token, proven);
        else
            lora_undelivered(token, why);
    }
    void lora_delivered(std::uint32_t token, bool proven) noexcept {
        arrived_there(token, proven);
        const auto i = pending_index(token);
        if (i != pending_.size()) forget_pending(i);
    }
    void lora_undelivered(std::uint32_t token, Failure why) noexcept {
        const auto i = pending_index(token);
        if (i == pending_.size()) {
            chat_.not_delivered(token, why, now_, true);
            return;
        }
        pending_[i].lora = false;
        if (pending_[i].bt) return;
        forget_pending(i);
        chat_.not_delivered(token, why, now_, true);
    }
    void lora_passed_on(std::uint32_t token) noexcept { (void)chat_.passed_on(token); }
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
        // Someone on a full list who is not paired yet can still be.
        if (saved_.book.full() && !saved_.book.anyone_unpaired()) {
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
                    const bool ours =
                        self_ < found_[0].address || tracker_named(found_[0].name);  // never dials
                    if ((ours && alone >= settle_ms) || alone >= fallback_ms)
                        connect(found_[0].address);
                }
                break;
            case Stage::connecting:
                if (now_ - stage_since_ >= connect_ms) fail_pairing(Failure::timeout);
                break;
            case Stage::accepted:
                if (now_ - stage_since_ >= accept_ms) fail_pairing(Failure::timeout);
                break;
            default:
                break;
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
        // Nobody compared a code because of its name: then it has to be a tracker.
        if (tracker_named(peer_name_) && e.card.model != Model::t1000e) {
            link_->forget(e.peer);
            fail_pairing(Failure::security);
            return;
        }
        one_person(e.card);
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
        if (const auto idx = saved_.book.index_of(e.card.id)) cursor_ = first_person_row() + *idx;
        stage(Stage::done);
        ring(Chime::paired);
        const auto* c = saved_.book.find(e.card.id);
        // Somebody new can be told something over MeshCore at once, not only after
        // the next start (v0.1.264).
        if (mc_running()) sync_core_peers();
        if (is_tracker(e.card.id)) {
            set_up_tracker(e.card.id);
        } else if (c && any_mismatch(*c)) {
            from_pairing_ = true;
            view_ = View::compare;
            stage(Stage::idle);
        }
    }

    // As a new one calls itself; while pairing nothing else is known of it.
    static bool tracker_named(const Name& name) noexcept {
        return name.view().substr(0, 8) == "T1000-E ";
    }

    // ---- list --------------------------------------------------------------
    // The channel chat appears once LoRa has a region; "My network" whenever
    // a LoRa radio or NFC reader is attached (it replaces "My radio settings").
    bool everyone_item() const noexcept {
        return use_meshcore() || (lora_ && saved_.settings.meshtastic.set());
    }
    bool network_item() const noexcept { return lora_ || nfc_; }
    // The channels come first in the list, then the people.
    std::size_t first_person_row() const noexcept {
        return news_rows() + (everyone_item() ? 1 : 0) + channel_count();
    }
    std::size_t items() const noexcept {
        return first_person_row() + saved_.book.size() + 3 + (clock_ ? 1 : 0) + (checks_ ? 1 : 0) +
               (places_on_ ? 1 : 0) + (extra_ ? 1 : 0) + (sound_ != Sound::absent ? 1 : 0) +
               (vibration_ != Toggle::absent ? 1 : 0) + (key_light_ != KeyLight::absent ? 1 : 0) +
               (off_offered_ ? 1 : 0);
    }
    // Above them what is new (owner, 2027-01-01): a message, which opens the chat with
    // who wrote last, and apart from it a place, which opens the map there.
    std::size_t news_rows() const noexcept {
        return std::size_t{news_.message} + std::size_t{news_.place};
    }
    struct NewRows {
        bool message{}, place{};
    };
    // The choice stays on its line when one comes or goes above it. At the very top it
    // stays there, so that a press opens what has just come.
    void look_for_news() noexcept {
        const NewRows now{chat_.newest_unread() != nullptr,
                          places_on_ && places_.news.newest(places_.people) != nullptr};
        if (now.message == news_.message && now.place == news_.place) return;
        const auto before = news_rows();
        const bool on_place = news_.place && cursor_ + 1 == before;
        news_ = now;
        if (cursor_ >= before && cursor_)
            cursor_ = cursor_ - before + news_rows();
        else
            cursor_ = on_place && news_rows() ? news_rows() - 1 : 0;
    }
    Item item(std::size_t i, std::size_t& contact) const noexcept {
        if (i < news_rows()) return i == 0 && news_.message ? Item::new_message : Item::new_place;
        i -= news_rows();
        if (everyone_item()) {
            if (i == 0) return Item::everyone;
            --i;
        }
        if (i < channel_count()) {
            contact = channel_at(i);
            return Item::channel;
        }
        i -= channel_count();
        if (i < saved_.book.size()) {
            contact = i;
            return Item::contact;
        }
        i -= saved_.book.size();
        if (places_on_ && i) {  // right below "Pair a nearby device"
            if (i == 1) return Item::places;
            --i;
        }
        if (i < 3)
            return i == 0   ? Item::pair
                   : i == 1 ? (network_item() ? Item::network : Item::settings)
                            : Item::power;
        i -= 3;
        if (clock_ && i-- == 0) return Item::time;
        if (checks_ && i-- == 0) return Item::check;
        if (extra_ && i-- == 0) return Item::extra;
        if (sound_ != Sound::absent && i-- == 0) return Item::sound;
        if (vibration_ != Toggle::absent && i-- == 0) return Item::vibration;
        return key_light_ != KeyLight::absent && i == 0 ? Item::light : Item::off;
    }
    // True for the keys that go through a list; `cursor` has moved then.
    bool moved(Key key, std::size_t& cursor, std::size_t count) noexcept {
        if (key != Key::up && key != Key::down) return false;
        move(cursor, count, key == Key::down);
        return true;
    }
    void move(std::size_t& cursor, std::size_t count, bool down) noexcept {
        if (!count) return;
        // What stands below the last choice is read by going on past it
        // (v0.1.248: on the Pager's few rows it could not be read at all).
        if (down && cursor + 1 < count)
            ++cursor;
        else if (down || text_scroll() > 0)
            scroll_text(down);
        else if (cursor)
            --cursor;
    }

    void list_input(Key key, char c) noexcept {
        if (cursor_ >= items()) cursor_ = items() - 1;
        if (moved(key, cursor_, items())) return;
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
            case Item::new_message:
                if (const auto* e = chat_.newest_unread()) {
                    selected_ = e->peer;
                    open_chat();
                    chat_straight_ = true;
                }
                break;
            case Item::new_place:
                if (const auto* s = places_.news.newest(places_.people)) open_there(s->who, false);
                break;
            case Item::contact:
                selected_ = saved_.book.at(index)->card.id;
                view_ = View::contact;
                action_ = 0;
                if (places_on_ && is_tracker(selected_)) {
                    view_ = View::places;
                    place_pages_.open(&selected_);
                }
                break;
            case Item::pair:
                begin_pairing();
                break;
            case Item::settings:
                view_ = View::settings;
                setting_ = 0;
                break;
            case Item::channel:
                selected_ = channel_id(index);
                open_chat();
                break;
            case Item::everyone:
                selected_ = everyone_id();
                open_chat();
                break;
            case Item::network:
                view_ = View::network;
                network_cursor_ = 0;
                break;
            case Item::power:
                set_bluetooth(power_ == Power::off || power_ == Power::failed);
                break;
            case Item::time:
                view_ = View::time;
                time_pages_.open(*clock_, saved_.settings.meshtastic.region);
                break;
            case Item::check:
                view_ = View::check;
                check_pages_.open(*checks_);
                break;
            case Item::places:
                view_ = View::places;
                place_pages_.open();
                break;
            case Item::extra:
                extra_requested_ = true;
                hide();
                break;
            case Item::light:
                key_light_requested_ = true;
                break;
            case Item::off:
                open_off();
                break;
            case Item::sound:
                sound_requested_ = true;
                break;
            case Item::vibration:
                vibration_requested_ = true;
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
                if (places_on_ && is_tracker(selected_)) {
                    view_ = View::places;
                    const auto* t = trackers_.find(selected_);
                    if (t && t->heard && t->state.profile.use != tracker::Use::none)
                        place_pages_.open(&selected_);  // told by another owner
                    else
                        place_pages_.open_use(selected_);
                }
            }
            return;
        }
        if (stage_ == Stage::searching && found_size_ > 1) {
            if (moved(key, cursor_pair_, found_size_)) return;
            if (key == Key::select) connect(found_[cursor_pair_].address);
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

    // Message, how to send (with a LoRa radio), networks to join or to share,
    // the way there (while LoRa runs), radio settings (compare, and switch
    // when possible), remove.
    enum class Action : std::uint8_t {
        message,
        send_by,
        join,
        channel,
        invite,
        way,
        settings,
        clear,
        remove,
        place,
        on_map
    };
    static constexpr std::size_t actions_max = 11;
    std::size_t actions(const Contact& c, std::array<Action, actions_max>& out) const noexcept {
        std::size_t n = 0;
        out[n++] = Action::message;
        if (lora_) out[n++] = Action::send_by;
        if (invited_by(c.card.id)) out[n++] = Action::join;
        if (channel_from(c.card.id)) out[n++] = Action::channel;
        if (can_invite(c)) out[n++] = Action::invite;
        if (lora_reaches(c)) out[n++] = Action::way;
        if (places_.people.find(c.card.id)) out[n++] = Action::on_map;
        if (places_on_) out[n++] = Action::place;
        out[n++] = Action::settings;
        if (chat_.count(c.card.id)) out[n++] = Action::clear;
        out[n++] = Action::remove;
        return n;
    }
    void contact_input(Key key) noexcept {
        const auto* c = current();
        if (!c || is_channel(c->card.id)) {
            view_ = View::list;
            return;
        }
        std::array<Action, actions_max> list{};
        const auto n = actions(*c, list);
        if (action_ >= n) action_ = n - 1;
        if (moved(key, action_, n)) return;
        if (key == Key::back) {
            view_ = View::list;
            return;
        }
        if (key != Key::select) return;
        switch (list[action_]) {
            case Action::message:
                open_chat();
                break;
            case Action::send_by: {
                auto idx = saved_.book.index_of(selected_);
                if (!idx) break;
                auto& contact = *saved_.book.at(*idx);
                contact.via = static_cast<Via>((static_cast<unsigned>(contact.via) + 1) % 4);
                persist();
                break;
            }
            case Action::join:
                if (const auto j = invited_by(selected_)) offer(*j, true);
                break;
            case Action::channel:
                if (const auto offered = channel_from(selected_)) join_private(*offered);
                break;
            case Action::invite:
                view_ = View::invite;
                key_cursor_ = invite_rows() - 1;  // "No" first: keys are shared only on purpose
                break;
            case Action::way:
                open_way();
                break;
            case Action::on_map:
                open_there(selected_, true);
                break;
            case Action::place:
                view_ = View::places;
                place_pages_.open(&selected_);
                break;
            case Action::settings:
                view_ = View::compare;
                break;
            case Action::clear:
                ask_clear(false);
                break;
            case Action::remove:
                view_ = View::remove;
                break;
        }
    }

    // ---- deleting messages (v0.1.252) --------------------------------------------
    // One conversation's, from the contact, or all, from the settings.
    void ask_clear(bool all) noexcept {
        view_ = View::clear;
        clear_all_ = all;
        key_cursor_ = 0;  // "Keep them" first: they cannot be brought back
    }
    void clear_input(Key key) noexcept {
        if (moved(key, key_cursor_, 2)) return;
        if (key != Key::select && key != Key::back) return;
        const auto back = clear_all_ ? View::settings : View::contact;
        view_ = back;
        if (key == Key::back || key_cursor_ == 0) return;
        if (clear_all_)
            chat_.clear();
        else
            chat_.clear(selected_);
        action_ = setting_ = 0;
        note("Messages deleted.", back);
    }
    void draw_clear(ui::Page& p) const noexcept {
        const auto* c = clear_all_ ? nullptr : current();
        p.tone = tone_danger;
        if (c) {
            char text[64];
            title(p, ui::ic::alert, "Delete these messages?");
            fit(text, sizeof text, "Your conversation with %s is deleted.",
                c->card.name.chars.data());
            ui::para(p, Role::text, text);
            ui::para(p, Role::muted, "What they have on their device stays there.");
        } else {
            title(p, ui::ic::alert, "Delete all messages?");
            ui::para(p, Role::text, "All conversations are deleted, with people and in channels.");
            p.add(Role::muted, "Contacts and channels stay.");
        }
        answers(p, {{ui::violet, ui::ic::chat, "Keep them"},
                    {ui::coral, ui::ic::cross, "Delete them"}});
        keys_hint(p, "choose");
    }

    // ---- the time (v0.1.253) -----------------------------------------------------
    // Brings what the mesh said to the clock, the clock's time to MeshCore,
    // which stamps every message with it, and to this run's messages.
    void service_clock() noexcept {
        if (!clock_) return;
        if (lora_)
            if (const auto told = lora_->take_time()) clock_->heard(told->from, told->utc, now_);
        const auto utc = clock_->at(now_);
        if (utc && core_) core_->set_time(utc);
        chat_.stamp(utc, now_);
    }
    void time_input(Key key, char c) noexcept {
        if (moved(key, time_pages_.cursor(), time_pages_.rows())) return;
        if (!clock_ || !time_pages_.input(key, c, *clock_, now_)) view_ = View::list;
    }
    // ---- places (v0.1.255) -----------------------------------------------------------
    // Everyone on a private network comes first, then the contacts.
    bool own_network() const noexcept {
        return mt_running() && !saved_.channel.public_key() && saved_.channel.valid();
    }
    std::size_t place_people() const noexcept override {
        return (own_network() ? 1 : 0) + saved_.book.size();
    }
    Person place_person(std::size_t i) const noexcept override {
        if (own_network() && i-- == 0)
            return {everyone_id(), channel_label(), true, true, true, false};
        const auto* c = saved_.book.at(i);
        if (!c) return {};
        // A tracker has nobody who could be told anything.
        const char* name = c->card.name.chars.data();
        if (is_tracker(c->card.id)) return {c->card.id, name, false, false, false, false, true};
        const bool mt = mt_running() && lora_->pki() && lora_reaches(*c),
                   any = mt || lora_reaches(*c) || (power_ == Power::on && c->paired());
        // A path only for a device we have met: others would show it as strange
        // signs in their chat.
        return {c->card.id, name, mt, any, false, any && c->paired() && places_.ways, c->paired()};
    }
    bool ask_place(const DeviceId& who) noexcept override {
        const auto* c = saved_.book.find(who);
        return c && mt_running() && lora_->ask_position(c->card.node);
    }
    // "My place: 41.87810, -87.62980": every app can show it, and a Meshable
    // device puts it on the map.
    static constexpr const char* place_prefix = "My place: ";
    static bool tells_place(const MessageText& text) noexcept {
        return std::strncmp(text.chars.data(), place_prefix, std::strlen(place_prefix)) == 0;
    }
    bool message_place(const DeviceId& who, unsigned bits) noexcept override {
        const auto* here = places_.finder.here(now_);
        if (!here) return false;
        bits = places_.mine.told(here->at, bits);
        char at[40], line[text_max + 1];
        places::point_words(places::coarse(here->at, bits), at, sizeof at);
        if (bits >= 32)
            fit(line, sizeof line, "%s%s", place_prefix, at);
        else
            fit(line, sizeof line, "%s%s (about %u m)", place_prefix, at,
                static_cast<unsigned>(places::about_m(bits)));
        MessageText text{};
        text.assign(line);
        return chat_.queue(who, text, 0, now_).has_value();
    }
    // ---- meeting points (v0.1.256) -----------------------------------------------
    // They are messages, so nothing else is kept of them: the pages read them
    // out of the conversations with contacts and of the own private network.
    // Lines of strangers on a public channel stay lines.
    static constexpr std::uint64_t meeting_ms = 7ull * 24 * 3600 * 1000;
    static bool meeting_in(const Entry& e, places::Meeting& what, Name& from) noexcept {
        auto line = e.text.view();
        if (is_channel(e.peer)) {  // "Ann: Meeting point ..."
            const auto colon = line.find(": ");
            if (colon == line.npos || !from.assign(line.substr(0, colon))) return false;
            line.remove_prefix(colon + 2);
        }
        return places::read_meeting(line, what);
    }
    std::size_t meetings(Told* out, std::size_t room) const noexcept override {
        std::size_t n = 0;
        const auto utc = clock_ ? clock_->at(now_) : 0;
        for (std::size_t i = chat_.size(); i-- > 0 && n < room;) {
            const auto& e = *chat_.at(i);
            if (e.direction != Direction::incoming) continue;
            const auto* c = saved_.book.find(e.peer);
            if (!c && !(e.peer == everyone_id() && own_network())) continue;
            Told t{};
            t.who = e.peer;
            if (c) t.from = c->card.name;
            if (!meeting_in(e, t.what, t.from)) continue;
            t.dated = !e.earlier || (utc && e.when);
            t.ago = !e.earlier                ? now_ - e.created
                    : t.dated && utc > e.when ? std::uint64_t{utc - e.when} * 1000
                                              : 0;
            if (t.ago > meeting_ms) continue;
            // The last word on a name counts, be it that it is off.
            bool newer = false;
            for (std::size_t k = 0; k < n; ++k)
                newer = newer || (out[k].who == t.who && out[k].from == t.from &&
                                  std::strcmp(out[k].what.name, t.what.name) == 0);
            if (!newer) out[n++] = t;
        }
        std::size_t kept = 0;
        for (std::size_t i = 0; i < n; ++i)
            if (out[i].what.at.valid()) out[kept++] = out[i];
        return kept;
    }
    bool tell(const DeviceId& who, const places::Meeting& what) noexcept override {
        MessageText text{};
        places::write_meeting(what, text.chars.data(), text.chars.size());
        return chat_.queue(who, text, 0, now_).has_value();
    }
    // Calls `each(peer)` for everybody whose last word from us on this point is
    // that there is one.
    template <class Each>
    void told_of(const char* name, Each each) const noexcept {
        std::array<DeviceId, Chat::capacity> asked{};
        std::size_t n = 0;
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto& e = *chat_.at(i);
            places::Meeting m{};
            if (e.direction != Direction::outgoing || !places::read_meeting(e.text.view(), m) ||
                std::strcmp(m.name, name) != 0 ||
                std::find(asked.begin(), asked.begin() + static_cast<std::ptrdiff_t>(n), e.peer) !=
                    asked.begin() + static_cast<std::ptrdiff_t>(n))
                continue;
            asked[n++] = e.peer;
            if (m.at.valid() && e.status != Status::failed) each(e.peer);
        }
    }
    std::size_t know(const char* name) const noexcept override {
        std::size_t n = 0;
        told_of(name, [&n](const DeviceId&) { ++n; });
        return n;
    }
    void take_back(const char* name) noexcept override {
        places::Meeting off{};
        off.call(name);
        std::array<DeviceId, 8> who{};
        std::size_t n = 0;
        told_of(name, [&](const DeviceId& id) {
            if (n < who.size()) who[n++] = id;
        });
        for (std::size_t i = 0; i < n; ++i)
            (void)tell(who[i], off);
    }
    void forget(const Told& what) noexcept override {
        chat_.remove([&what](const Entry& e) {
            places::Meeting m{};
            Name from = what.from;
            return e.direction == Direction::incoming && e.peer == what.who &&
                   meeting_in(e, m, from) && from == what.from &&
                   std::strcmp(m.name, what.what.name) == 0;
        });
    }
    void keep(const MyPlaces& mine) noexcept override {
        std::uint8_t b[records::my_places_max];
        save_blob(records::my_places, b, mine.encode(b, sizeof b));
    }
    void load_mine() noexcept {
        std::uint8_t b[records::my_places_max];
        std::size_t n = sizeof b;
        if (store_->load_blob(records::my_places, b, n)) places_.mine.decode(b, n);
        n = sizeof b;
        if (store_->load_blob(records::place_news, b, n)) places_.news.decode(b, n, saved_.book);
    }
    // "Ann 2026-12-30 1005", the time they set out.
    void path_name(const TheirPath& p, char* out, std::size_t size) const noexcept override {
        const auto* c = saved_.book.find(p.who);
        const char* who = c ? c->card.name.chars.data() : "Path";
        const auto m = clock_ ? clock_->here_at(p.since()) : std::nullopt;
        if (m)
            fit(out, size, "%.20s %04d-%02u-%02u %02u%02u", who, static_cast<int>(m->date.year),
                m->date.month, m->date.day, m->hour, m->minute);
        else
            fit(out, size, "%.20s %lu", who, static_cast<unsigned long>(p.id % 1000));
    }
    std::uint32_t dice() noexcept override {
        std::uint32_t v = 0;
        (void)link_->random(reinterpret_cast<std::uint8_t*>(&v), sizeof v);
        return v;
    }

    // ---- maps for others and from them (v0.1.258) ----------------------------------
    // Who gets one is told by a message, so it goes whichever way messages go;
    // the map itself goes over Wi-Fi, or over Bluetooth to a paired contact.
    static constexpr std::uint64_t invite_ms = 15ull * 60 * 1000, invite_wait_ms = 25000;
    bool can_tell(const Contact& c) const noexcept {
        return lora_reaches(c) || (power_ == Power::on && c.paired());
    }
    std::size_t readers() const noexcept override {
        std::size_t n = 0;
        for (std::size_t i = 0; i < saved_.book.size(); ++i)
            n += can_tell(*saved_.book.at(i));
        return n;
    }
    Reader reader(std::size_t i) const noexcept override {
        for (std::size_t k = 0; k < saved_.book.size(); ++k) {
            const auto& c = *saved_.book.at(k);
            if (can_tell(c) && i-- == 0)
                return {c.card.id, c.card.name.chars.data(),
                        power_ == Power::on && c.paired() && link_->has_lanes()};
        }
        return {};
    }
    bool open_way(const map::Shelf& what, bool page) noexcept {
        std::uint8_t dice[12];
        auto& m = places_.passing->mover;
        if (!m.has_wifi() || !link_->random(dice, sizeof dice)) return false;
        m.give(what, page, dice);
        invite_ = 0;
        return true;
    }
    bool offer_openly(const map::Shelf& what, bool page) noexcept override {
        return places_.passing && open_way(what, page);
    }
    bool offer(const DeviceId& who, const map::Item& what, bool bluetooth) noexcept override {
        const auto* c = saved_.book.find(who);
        if (!places_.passing || !c || !can_tell(*c)) return false;
        auto& m = places_.passing->mover;
        auto& one = shelf_work_;
        one = {};
        one.at[one.size++] = what;
        map::Invite i{};
        i.name = map::title_of(what);
        i.bluetooth = bluetooth;
        map::size_words(what.bytes, i.size, sizeof i.size);
        if (bluetooth) {
            auto* way = link_->lanes(c->address, true);
            if (!way) return false;
            lanes_on_ = true;
            m.give(one, *way);
        } else {
            if (!open_way(one, false)) return false;
            fit(i.network, sizeof i.network, "%s", m.network());
            fit(i.key, sizeof i.key, "%s", m.key());
        }
        char line[text_max + 1];
        map::write_invite(i, line, sizeof line);
        MessageText text{};
        const auto token = std::strlen(line) <= text_limit(*c) && text.assign(line)
                               ? chat_.queue(who, text, 0, now_)
                               : std::nullopt;
        if (!token) {
            m.stop();
            return false;
        }
        invite_ = *token;
        invited_at_ = now_;
        return true;
    }
    // The contact who sent this, not longer ago than `ms` and since the start.
    const Contact* just_wrote(const Entry& e, std::uint64_t ms) const noexcept {
        return e.direction == Direction::incoming && !e.earlier && now_ - e.created <= ms
                   ? saved_.book.find(e.peer)
                   : nullptr;
    }
    // Whether a message gives us a map, now. Only from contacts, and as long as
    // their device waits.
    bool gives_map(const Entry& e, Invited& o) const noexcept {
        const auto* c = just_wrote(e, invite_ms);
        if (!c || e.created < taken_until_ || !map::read_invite(e.text.chars.data(), o.what))
            return false;
        if (o.what.bluetooth ? !(power_ == Power::on && c->paired() && link_->has_lanes())
                             : !places_.passing || !places_.passing->mover.has_wifi())
            return false;
        o.who = e.peer;
        o.name = c->card.name.chars.data();
        return true;
    }
    std::size_t invites(Invited* out, std::size_t room) const noexcept override {
        std::size_t n = 0;
        for (std::size_t i = chat_.size(); i-- > 0 && n < room;) {
            Invited o{};
            if (!gives_map(*chat_.at(i), o)) continue;
            bool newer = false;
            for (std::size_t k = 0; k < n; ++k)
                newer = newer || out[k].who == o.who;
            if (!newer) out[n++] = o;
        }
        return n;
    }
    // Asking for maps (v0.1.260): messages, too, so whoever reads them understands.
    static constexpr std::uint64_t asking_ms = 60ull * 60 * 1000;
    bool ask(const DeviceId& who, const map::Request& what) noexcept override {
        const auto* c = saved_.book.find(who);
        if (!c || !can_tell(*c)) return false;
        char line[map::Request::line_max];
        map::write_request(what, line, sizeof line);
        MessageText text{};
        return text.assign(line) && chat_.queue(who, text, 0, now_);
    }
    bool wants_map(const Entry& e, Asking& o) const noexcept {
        const auto* c = just_wrote(e, asking_ms);
        if (!c || !places_.passing || !map::read_request(e.text.chars.data(), o.what)) return false;
        o.who = e.peer;
        o.name = c->card.name.chars.data();
        return true;
    }
    std::size_t askings(Asking* out, std::size_t room) const noexcept override {
        std::size_t n = 0;
        for (std::size_t i = chat_.size(); i-- > 0 && n < room;) {
            Asking o{};
            if (!wants_map(*chat_.at(i), o)) continue;
            // Their last word, and not answered with a map since.
            bool over = false;
            for (std::size_t k = i + 1; k < chat_.size() && !over; ++k) {
                const auto& e = *chat_.at(k);
                map::Invite given{};
                map::Request again{};
                over = e.peer == o.who && (e.direction == Direction::outgoing
                                               ? map::read_invite(e.text.chars.data(), given)
                                               : map::read_request(e.text.chars.data(), again));
            }
            if (!over) out[n++] = o;
        }
        return n;
    }
    bool their_place(const DeviceId& who, places::Point& out) const noexcept override {
        const auto* there = places_.people.find(who);
        if (there) out = there->at;
        return there != nullptr;
    }
    // The open chat ends with a map to get, or with somebody who asks for one.
    bool map_waiting(Invited* get, Asking* give) const noexcept {
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto& e = *chat_.at(i);
            if (e.peer != selected_) continue;
            if (get) return gives_map(e, *get);
            return wants_map(e, *give);
        }
        return false;
    }
    bool accept(const Invited& i) noexcept override {
        const auto* c = saved_.book.find(i.who);
        if (!places_.passing || !c) return false;
        auto& m = places_.passing->mover;
        invite_ = 0;
        if (i.what.bluetooth) {
            auto* way = link_->lanes(c->address, false);
            if (!way) return false;
            lanes_on_ = true;
            m.get(*way, i.what.name);
        } else {
            m.get(i.what.network, i.what.key, false, &i.what.name);
        }
        return true;
    }
    const HomeWifi& home() const noexcept override {
        if (!home_known_) load_home();
        return home_;
    }
    // Name and key, each with its length; in the device's own memory.
    static constexpr const char* home_record = "homewifi";
    void keep_home(const HomeWifi& wifi) noexcept override {
        home_ = wifi;
        home_known_ = true;
        std::uint8_t b[sizeof wifi.name + sizeof wifi.key + 1]{1};
        std::memcpy(b + 1, wifi.name, sizeof wifi.name);
        std::memcpy(b + 1 + sizeof wifi.name, wifi.key, sizeof wifi.key);
        if (device_store_) (void)device_store_->save_blob(home_record, b, sizeof b);
    }
    void load_home() const noexcept {
        home_known_ = true;
        std::uint8_t b[sizeof home_.name + sizeof home_.key + 1]{};
        std::size_t n = sizeof b;
        home_ = {};
        if (!device_store_ || !device_store_->load_blob(home_record, b, n) || n != sizeof b ||
            b[0] != 1)
            return;
        std::memcpy(home_.name, b + 1, sizeof home_.name - 1);
        std::memcpy(home_.key, b + 1 + sizeof home_.name, sizeof home_.key - 1);
    }
    const char* continent() const noexcept override {
        if (const auto* here = places_.finder.here(now_)) return places::continent_of(here->at);
        const auto* by_radio = places::continent_of_region(saved_.settings.meshtastic.region);
        return by_radio ? by_radio : "";
    }
    // Every loop, whatever page is open.
    void service_passing() noexcept {
        if (!places_.passing) return;
        auto& pass = *places_.passing;
        auto& m = pass.mover;
        // The message goes first: over Bluetooth it could not go afterwards.
        if (invite_) {
            const auto* e = std::as_const(chat_).find(invite_);
            if (!e || e->status == Status::delivered || e->status == Status::failed ||
                now_ - invited_at_ > invite_wait_ms)
                invite_ = 0;
        }
        const bool wifi = m.on_wifi();
        if (wifi && !invite_ && power_ != Power::off && power_ != Power::failed) {
            power_off();
            bluetooth_waits_ = true;
        }
        m.service(now_, !invite_ && (!wifi || power_ == Power::off || power_ == Power::failed));
        if (bluetooth_waits_ && !m.on_wifi()) {
            bluetooth_waits_ = false;
            if (saved_.bluetooth) power_on();
        }
        if (lanes_on_ && !m.busy()) {
            lanes_on_ = false;
            link_->end_lanes();
        }
        // What came is on the map at once, and is given on, too.
        auto* viewer = places_.viewer;
        const bool streets = pass.streets.take_change();
        if (pass.share.take_change() || streets) {
            if (viewer) viewer->changed();
            shelf_new_ = true;
        }
        if (shelf_new_ && viewer && viewer->maps() == map::Viewer::Maps::some) {
            viewer->shelf(shelf_work_);
            if (m.goal() == map::Mover::Goal::give_page) m.maps(shelf_work_);
            shelf_new_ = false;
        }
        const auto stage = m.stage();
        if (stage != passing_stage_ && stage == map::Mover::Stage::done &&
            m.goal() != map::Mover::Goal::give && m.goal() != map::Mover::Goal::give_page) {
            taken_until_ = now_;
            note("The map is on the card. See Places.", View::list);
            arrived(Chime::message);
        }
        passing_stage_ = stage;
        if (battery_low_ && m.busy()) m.stop();
    }

    bool place_in_message(const DeviceId& who, const MessageText& text) noexcept {
        const char* words = text.chars.data();
        places::Point at{};
        if (!tells_place(text) || !places::read_point(words + std::strlen(place_prefix), at))
            return false;
        unsigned about = 0;
        if (const char* t = std::strstr(words, "(about "))
            about =
                static_cast<unsigned>(std::min<std::uint64_t>(base::read_number(t += 7), 999999));
        seen_at(who, at, about, 0, true);
        return places_on_;
    }
    // Onto the map, and a word when that is worth one (place_news.hpp).
    void seen_there(const DeviceId& who, places::Point at, std::uint32_t about, std::uint64_t age,
                    bool told = false) noexcept {
        if (places_.people.put(who, at, about, age, now_, told) &&
            places_.news.put(who, at, about, told, places_.miles, met(who)))
            arrived(Chime::message);
    }
    bool met(const DeviceId& who) const noexcept {
        const auto* c = saved_.book.find(who);
        return c && c->paired();
    }
    // The same, when it was heard of with the time of day.
    void seen_there_at(const DeviceId& who, places::Point at, std::uint32_t when) noexcept {
        const auto utc = utc_now();
        seen_there(who, at, 0, utc && when && utc > when ? std::uint64_t{utc - when} * 1000 : 0);
    }
    void keep_place_news() noexcept {
        if (view_ == View::places || !places_.news.take_unsaved()) return;
        std::uint8_t b[records::place_news_max];
        save_blob(records::place_news, b, places_.news.encode(b, sizeof b));
    }
    // Where they are now, and so a bit more of the way they take.
    void seen_at(const DeviceId& who, places::Point at, std::uint32_t about, std::uint64_t age,
                 bool told) noexcept {
        seen_there(who, at, about, age, told);
        const auto utc = clock_ ? clock_->at(now_) : 0;
        if (about <= 100 && !told)
            places_.paths.put(who, at, utc ? utc - static_cast<std::uint32_t>(age / 1000) : 0,
                              now_);
    }
    // ---- paths (v0.1.263) --------------------------------------------------------
    // A piece of somebody's path comes as a line of text, whichever way messages
    // come. It is no message: it goes to the map, not into the chat.
    bool path_in_message(const DeviceId& who, const MessageText& text) noexcept {
        if (!places_on_) return for_devices(text.chars.data());
        if (auto* s = places_.shares.lent(who)) s->telling.reached(now_);
        if (tracker::Line l{}; tracker::read(text.chars.data(), l)) {
            // What owners say has small numbers, what trackers say has large ones.
            if (l.kind < tracker::Kind::state)
                lent_order(who, l);
            else
                tracker_said(who, l);
            return true;
        }
        places::PathAsk ask{};
        if (places::read_path_ask(text.chars.data(), ask)) {
            places_.shares.path_asked(who, ask);
            return true;
        }
        places::PathNote n{};
        if (!places::read_path_note(text.chars.data(), n)) return false;
        if (tracker(who)) trackers_.word(who, now_);
        const auto news = places_.paths.put(who, n, now_);
        if (news == PeoplePaths::News::none) return true;
        const auto& last = n.points[n.size - 1];
        seen_there_at(who, last.at, last.when);
        if (news == PeoplePaths::News::begun && !tracker(who)) {
            const auto* c = saved_.book.find(who);
            char line[64];
            fit(line, sizeof line, "%s shows you a path. See Places.",
                c ? c->card.name.chars.data() : "Someone");
            note_copy(line, View::list);
            arrived(Chime::message);
        }
        // Who walks behind them is led on, as far as nothing is missing.
        const auto* p = places_.paths.find(who);
        if (p && places_.ways && places_.followed == who) {
            auto& way = *places_.ways->way();
            if (way.copy() && way.id() == PlaceData::way_id(n.id) &&
                way.state() == places::Way::State::following)
                for (std::size_t i = 0; i < p->size; ++i)
                    if (const auto& s = p->steps[i];
                        s.when > way[way.size() - 1].when && s.when <= p->complete)
                        way.more(s.at, s.when, s.gap);
        }
        return true;
    }
    // What became of a place or path that was sent. False: it was something else.
    bool share_answered(std::uint32_t token, bool ok, bool near = false) noexcept {
        if (!Shares::ours(token)) return false;
        places_.shares.answered(token, ok, now_, near);
        lent_answered(token, ok);
        trackers_.answered(token, ok, now_);
        if (asking_.on() && asking_.token == token) {
            asking_.token = 0;
            asking_.next = now_ + 300;
            if (ok || ++asking_.tries == 3) asking_ = {};
        }
        return true;
    }
    // Tells everybody who may know it how the own path goes on, and asks for what
    // is missing of theirs.
    void service_paths(const clocks::Fix* here) noexcept {
        places_.paths.service(now_);
        places_.shares.paths([&](Share& s) noexcept { tell_path(s, here); });
        for (std::size_t i = 0; i < PeoplePaths::capacity; ++i)
            if (const auto& p = places_.paths[i];
                places_.paths.ask_due(p, looks_at_path(p.who), now_) &&
                // A tracker sends what is missing by itself, one piece after the other.
                !(tracker(p.who) && now_ - p.heard < fills_ms))
                ask_path(p.who, p.id, p.complete, quiet(p.who) && !looks_at_path(p.who));
    }
    // A tracker told to send nothing by itself (v0.1.269): it is not missed, and
    // asked by Bluetooth alone unless somebody looks at its page.
    bool quiet(const DeviceId& who) const noexcept {
        const auto* t = tracker(who);
        return t && t->heard && !t->state.profile.sends();
    }
    bool looks_at_path(const DeviceId& who) const noexcept {
        return active_ && view_ == View::places && place_pages_.looks_at(who);
    }
    // A page with their path is opened: what is new since it was closed?
    void path_opened(const DeviceId& who) noexcept override {
        const auto* p = places_.paths.find(who);
        if (p ? places_.paths.ask_on_open(*p, now_) : is_tracker(who)) path_asked(who);
    }
    void path_asked(const DeviceId& who) noexcept override { ask_path(who, false); }
    void ask_path(const DeviceId& who, bool near) noexcept {
        const auto* p = places_.paths.find(who);
        // This device was off and knows nothing any more: the last day.
        const auto utc = utc_now();
        const auto day = tracker(who) && utc > 86400 ? utc - 86400 : 0;
        ask_path(who, p ? p->id : 0, p && p->complete ? p->complete : day, near);
    }
    static constexpr std::uint64_t fills_ms = 3ull * 60 * 1000;

    // ---- trackers without a screen (v0.1.264) --------------------------------------
    bool is_tracker(const DeviceId& who) const noexcept {
        const auto* c = saved_.book.find(who);
        return c && c->card.model == Model::t1000e && c->paired();
    }
    // Paired by a version that did not know this kind of device yet: it was kept as
    // an unknown one. Seen on the first real trackers (owner, 2026-12-31).
    void know_trackers() noexcept {
        bool some = false;
        for (std::size_t i = 0; i < saved_.book.size(); ++i) {
            auto& c = *saved_.book.at(i);
            if (c.card.model != Model::unknown || !c.paired() || !tracker_named(c.card.name))
                continue;
            c.card.model = Model::t1000e;
            trackers_.order(c.card.id, tracker::line(tracker::Kind::look), now_ + 5000);
            some = true;
        }
        if (some) persist();
    }
    // Lines that only devices read. They are no messages, whoever sends them.
    static bool for_devices(const char* text) noexcept {
        tracker::Line l{};
        places::PathAsk ask{};
        places::PathNote n{};
        return places::read_path_note(text, n) || places::read_path_ask(text, ask) ||
               tracker::read(text, l);
    }
    const TrackerView* tracker(const DeviceId& who) const noexcept override {
        static constexpr TrackerView none{};
        const bool made = is_tracker(who);
        const auto* t = trackers_.find(who);
        return t && (made || (t->state.lent && t->tracks())) ? t : made ? &none : nullptr;
    }
    void order(const DeviceId& who, const tracker::Line& what) noexcept override {
        trackers_.order(who, what);
    }
    tracker::Profile own_radio(const tracker::Profile& as) const noexcept override {
        auto p = as;
        p.radio = saved_.settings;
        p.meshcore = saved_.meshcore;
        return p;
    }
    std::uint32_t utc_now() const noexcept override { return clock_ ? clock_->at(now_) : 0; }
    void moment_words(std::uint32_t utc, bool file, char* out,
                      std::size_t size) const noexcept override {
        const auto m = clock_ ? clock_->here_at(utc) : std::nullopt;
        *out = 0;
        if (m)
            fit(out, size, file ? "%04d-%02u-%02u %02u%02u" : "%04d-%02u-%02u %02u:%02u",
                static_cast<int>(m->date.year), m->date.month, m->date.day, m->hour, m->minute);
    }
    void when_words(std::uint32_t utc, char* out, std::size_t size) const noexcept override {
        *out = 0;
        const auto m = clock_ ? clock_->here_at(utc) : std::nullopt;
        const auto today = clock_ ? clock_->here(now_) : std::nullopt;
        if (!m || !today) return;
        char day[24] = "", time[12];
        const bool hours24 = clock_->look().hours24;
        if (m->days != today->days) clocks::day_words(*m, *today, hours24, day, sizeof day);
        clocks::time_words(*m, hours24, time, sizeof time);
        fit(out, size, "%s%s%s", day, *day ? " " : "", time);
    }
    void ring_tracker(const DeviceId& who, bool on) noexcept override {
        trackers_.ring(who, on, now_);
    }
    bool bluetooth_on() const noexcept override { return power_ == Power::on; }
    void give_up(const DeviceId& who) noexcept override {
        trackers_.order(who, tracker::line(tracker::Kind::leave));
        note("It is removed as soon as it knows of it.", View::list);
    }
    void route_taken(const DeviceId& who) noexcept override { trackers_.of(who).giving = 0; }
    // ---- what it says by itself (v0.1.265) --------------------------------------------
    int nearness(const DeviceId& who) const noexcept override {
        const auto* c = power_ == Power::on ? saved_.book.find(who) : nullptr;
        return c && c->paired() ? link_->nearness(c->address) : 0;
    }
    places::Point owner_at() const noexcept override {
        const auto* here = places_.finder.here(now_, Shares::fresh_ms);
        return here ? here->at : places::Point{};
    }
    std::size_t news_of(const DeviceId& who) const noexcept override { return chat_.unread(who); }
    void open_news(const DeviceId& who) noexcept override {
        selected_ = who;
        open_chat();
    }
    // In the list of contacts: where it is rather than how to write to it.
    template <std::size_t L, std::size_t R>
    void tracker_row(const Contact& c, const char* face, char (&left)[L],
                     char (&right)[R]) const noexcept {
        fit(left, L, "%s %s %c%c%c", face, c.card.name.chars.data(), ui::mk::ink_muted, ui::ic::pin,
            ui::mk::end);
        const auto* t = trackers_.find(c.card.id);
        const auto* there = places_.people.find(c.card.id);
        if (*right) return;  // what it told comes first
        if (t && t->alarm == TrackerView::Alarm::rings)
            fit(right, R, "ringing");
        else if (t && t->lost)
            fit(right, R, "out of reach");
        else if (there)
            clocks::age_words((now_ - there->when) / 1000, right, R);
    }
    // Anything of them was heard, over either network.
    void follows_word(const DeviceId& who) noexcept {
        if (tracker(who)) trackers_.word(who, now_);
        if (auto* s = places_.shares.lent(who)) s->telling.reached(now_);
    }
    void tracker_said(const DeviceId& who, const tracker::Line& l) noexcept {
        tracker::State s{};
        const bool lent = tracker::take(l, s) && s.lent && saved_.book.find(who);
        if (!lent && !tracker(who)) return;  // nobody we follow
        trackers_.word(who, now_);
        (void)trackers_.said(who, l, now_);
        if (tracker::News n{}; tracker::take(l, n)) tracker_news(who, n);
        if (l.kind == tracker::Kind::state && !lent && is_tracker(who)) learn_tracker(who, s);
        // One from before v0.1.268 can only beep.
        if (l.kind == tracker::Kind::sorry &&
            static_cast<tracker::Kind>(l.at(0)) == tracker::Kind::alarm)
            trackers_.order(who, tracker::line(tracker::Kind::call));
    }
    // What is not heard of a tracker (v0.1.268). Its owner is told when they want to
    // know. Whoever is silent is called now and then, with what is missing of its
    // places: that is what it answers as soon as it is back.
    static constexpr std::uint64_t lost_ms = 35ull * 60 * 1000, lost_saver_ms = 95ull * 60 * 1000;
    void watch_trackers() noexcept {
        for (std::size_t i = 0; i < saved_.book.size(); ++i) {
            const auto& c = *saved_.book.at(i);
            if (!is_tracker(c.card.id)) continue;
            auto& t = trackers_.of(c.card.id);
            const auto& p = t.state.profile;
            const auto limit =
                p.saver ? lost_saver_ms : std::max<std::uint64_t>(lost_ms, p.every_s * 3000ull);
            char line[64];
            if (t.word && now_ - t.word < limit) {
                if (t.lost) {
                    t.lost = false;
                    fit(line, sizeof line, "%s is back in reach.", c.card.name.chars.data());
                    note_copy(line, View::list);
                    arrived(Chime::message);
                }
                continue;
            }
            const bool silent = quiet(c.card.id);
            if (t.word && !t.lost && p.away && !silent) {
                t.lost = true;
                fit(line, sizeof line, "%s is out of reach.", c.card.name.chars.data());
                note_copy(line, View::list);
                arrived(Chime::astray);
            }
            if (!t.call_at) t.call_at = now_ + (t.word ? 0 : 20000 + 15000 * i);
            if (now_ < t.call_at || asking_.on()) continue;
            if (power_ != Power::on && (silent || !lora_reaches(c))) continue;
            constexpr std::uint8_t minutes[] = {5, 5, 10, 15};
            t.call_at =
                now_ + minutes[std::min<std::size_t>(t.called, std::size(minutes) - 1)] * 60000ull;
            // Silent, and since this device is on it has not said how it is set.
            const bool unknown = !t.heard && t.called % 2 == (t.word ? 0 : 1);
            ++t.called;
            if (unknown)
                trackers_.order(c.card.id, tracker::line(tracker::Kind::look));
            else
                ask_path(c.card.id, silent);
        }
    }

    // ---- this device as a tracker (v0.1.268) -------------------------------------------
    // Trackers are always in this mode; any other device is while its owner wants it.
    // One contact follows it. It tells them its places as a tracker does, answers how
    // it is, and rings when they look for it. Kept on the device, over a restart.
    struct Lent {
        DeviceId who{};
        std::uint32_t id{};  // the number of its path
        bool known{};        // the record was read
        tracker::LineText text{};
        std::uint32_t token{};
        unsigned tries{};
        std::uint64_t next{}, state_at{};
        bool on() const noexcept { return !is_zero(who); }
    };
    static constexpr const char* lent_record = "lent";
    static constexpr std::size_t id_size = std::tuple_size<DeviceId>::value,
                                 lent_size = 1 + 2 * id_size + 4;
    DeviceId lent_to() const noexcept override { return lent_.who; }
    bool lend(const DeviceId& who) noexcept override {
        if (is_zero(who)) {
            if (!lent_.on()) return true;
            places_.shares.stop(lent_.who);
            lent_tell(lent_state(false));
            lent_leaves_ = lent_.who;
            lent_.who = {};
            keep_lent();
            return true;
        }
        lent_.id = (dice() & places::PathNote::id_max) | 1u;
        if (!places_.shares.lend(who, lent_.id, utc_now(), true, now_)) return false;
        lent_leaves_ = {};
        lent_.who = who;
        lent_.state_at = 0;
        keep_lent();
        return true;
    }
    void keep_lent() const noexcept {
        if (!device_store_) return;
        std::uint8_t b[lent_size]{1};
        std::copy_n(saved_.id.begin(), id_size, b + 1);
        std::copy_n(lent_.who.begin(), id_size, b + 1 + id_size);
        for (std::size_t i = 0; i < 4; ++i)
            b[1 + 2 * id_size + i] = static_cast<std::uint8_t>(lent_.id >> 8 * i);
        (void)device_store_->save_blob(lent_record, b, sizeof b);
    }
    // After a start, for the identity that switched it on.
    void load_lent() noexcept {
        lent_.known = true;
        std::uint8_t b[lent_size]{};
        std::size_t n = sizeof b;
        if (!device_store_ || !device_store_->load_blob(lent_record, b, n) || n != sizeof b ||
            b[0] != 1 || !std::equal(saved_.id.begin(), saved_.id.end(), b + 1))
            return;
        DeviceId who{};
        std::copy_n(b + 1 + id_size, id_size, who.begin());
        if (is_zero(who) || !saved_.book.find(who)) return;
        std::uint32_t id = 0;
        for (std::size_t i = 0; i < 4; ++i)
            id |= std::uint32_t{b[1 + 2 * id_size + i]} << 8 * i;
        if (!places_.shares.lend(who, id, 0, false, now_)) return;
        lent_.who = who;
        lent_.id = id;
    }
    tracker::Line lent_state(bool on) const noexcept {
        tracker::State s{};
        s.profile = own_radio({});
        s.profile.track = on;
        s.lent = true;
        s.rings = help_.rings_here(now_);
        s.level = battery_ ? battery_->percent + 1u : 0;
        s.charging = battery_ && battery_->external;
        s.moving = true;  // nothing here feels whether it is
        if (places_.finder.here(now_))
            s.fix_age_s = static_cast<std::uint32_t>(places_.finder.age(now_) / 1000) + 1;
        s.patch = firmware_.patch;
        return tracker::line(s);
    }
    void lent_tell(const tracker::Line& l) noexcept {
        if (!tracker::write(l, lent_.text)) return;
        lent_.tries = 1;
        lent_.token = 0;
        lent_.next = now_;
    }
    void lent_order(const DeviceId& who, const tracker::Line& l) noexcept {
        if (!lent_.on() || who != lent_.who) return;
        using tracker::Kind;
        if (l.kind == Kind::alarm || l.kind == Kind::call) {
            const bool on = l.kind == Kind::call || l.at(0);
            if (on && !help_.rings_here(now_)) {
                help_.begin(who, 1, now_);
                help_.mine = true;
                view_ = View::help;
                active_ = true;
                arrived(Chime::alarm);
            } else if (!on && help_.on() && help_.mine) {
                help_ = {};
                view_ = View::list;
            }
        } else if (l.kind != Kind::look) {
            return;
        }
        if (auto* s = places_.shares.lent(who)) s->telling.urge(now_);
        lent_tell(lent_state(true));
    }
    void service_lent() noexcept {
        if (!lent_.known) load_lent();
        if (lent_.on()) {
            if (!saved_.book.find(lent_.who) || !places_.shares.lent(lent_.who)) {
                lent_.who = {};
                keep_lent();
                return;
            }
            // The way they get is tracked from now on, unless another one is open.
            if (places_.ways && places_.ways->way()->state() == places::Way::State::none)
                places_.ways->way()->start(dice(), now_);
            if (now_ >= lent_.state_at) {
                lent_.state_at = now_ + 15ull * 60 * 1000;
                if (!lent_.tries) lent_tell(lent_state(true));
            }
        }
        if (!lent_.tries || lent_.token || now_ < lent_.next) return;
        const auto* c = saved_.book.find(lent_.on() ? lent_.who : lent_leaves_);
        if (!c || lent_.tries > 6) {
            lent_.tries = 0;
            return;
        }
        const bool near = power_ == Power::on && !(lent_.tries % 2 == 0 && lora_reaches(*c));
        const auto token = places_.shares.next_token();
        if (carry_path(*c, lent_.text, token, near))
            lent_.token = token;
        else
            ++lent_.tries;
        lent_.next = now_ + 2000;
    }
    void lent_answered(std::uint32_t token, bool ok) noexcept {
        if (!token || lent_.token != token) return;
        lent_.token = 0;
        lent_.tries = ok ? 0 : lent_.tries + 1;
        lent_.next = now_ + 3000;
    }
    void tracker_news(const DeviceId& who, const tracker::News& n) noexcept {
        using tracker::What;
        const auto* c = saved_.book.find(who);
        auto& t = trackers_.of(who);
        if (n.placed) seen_there_at(who, n.at, n.when);
        const bool again = t.news == n.number;
        if (!c || (again && n.what != What::help)) return;
        t.news = n.number;
        if (!again) {
            char words[text_max + 1], at[40];
            news_words(n, places_.miles, words, sizeof words);
            // Where that was is news about a place, and on the map. Who needs help has it
            // in the words, too: they can be read to somebody.
            if (n.placed && n.what == What::help) {
                places::point_words(n.at, at, sizeof at);
                const auto size = std::strlen(words);
                fit(words + size, sizeof words - size, " %s", at);
            }
            Frame f{};
            f.id = n.number;
            (void)f.text.assign(words);
            if (chat_.receive(who, f, now_, 0) == Chat::Arrival::duplicate) return;
            if (n.what != What::help) {
                fit(words, sizeof words, "%s: %s", c->card.name.chars.data(), f.text.chars.data());
                note_copy(words, View::list);
            }
            arrived(n.what == What::help ? Chime::alarm
                    : urgent(n.what)     ? Chime::astray
                                         : Chime::message);
        }
        if (n.what != What::help || (help_.on() && help_.who == who && help_.number == n.number))
            return;
        // Asked again although its owner has seen it: then it did not hear that.
        if (again) return tell_seen(who, n.number);
        help_.begin(who, n.number, now_);
        view_ = View::help;
    }
    void tell_seen(const DeviceId& who, std::uint32_t number) noexcept {
        auto l = tracker::line(tracker::Kind::seen);
        (void)l.add(number);
        trackers_.order(who, l);
    }
    void help_input(Key key) noexcept {
        if (key != Key::select && key != Key::back) return;
        const auto who = help_.who;
        if (help_.mine) {  // this device was looked for, and somebody has it
            help_ = {};
            view_ = View::list;
            tracker::News n{dice() | 1u, tracker::What::found, 0, utc_now(), {}, false};
            return lent_tell(tracker::line(n));
        }
        tell_seen(who, help_.number);
        help_ = {};
        selected_ = who;
        view_ = View::places;
        place_pages_.open(&who);
    }
    void draw_help(ui::Page& p) const noexcept {
        const auto* c = saved_.book.find(help_.who);
        const auto* there = places_.people.find(help_.who);
        const auto* here = places_.finder.here(now_, Shares::fresh_ms);
        char where[64] = "";
        if (there && here) {
            char far[16];
            places::distance_words(places::distance(here->at, there->at), places_.miles, far,
                                   sizeof far);
            fit(where, sizeof where, "%s %s of here", far,
                places::direction(places::bearing(here->at, there->at)));
        } else if (there) {
            places::point_words(there->at, where, sizeof where);
        }
        help_.draw(p, c ? c->card.name.chars.data() : "Your tracker", where, now_, keys_);
    }
    // What its radio is set to now and what it is called, as a card would say it.
    void learn_tracker(const DeviceId& who, const tracker::State& s) noexcept {
        auto* c = find_person(who);
        if (!c) return;
        const bool renamed = !s.name.empty() && !(s.name == c->card.name);
        if (renamed) c->card.name = s.name;
        if (saved_.book.refresh(*c, s.profile.radio) || renamed) persist();
    }
    // A new one gets the settings of this device, so that both hear each other.
    void set_up_tracker(const DeviceId& who) noexcept {
        auto l = tracker::line(tracker::Kind::set);
        tracker::put(l, own_radio({}));
        (void)l.add(utc_now());
        trackers_.order(who, l, now_ + 1500);
    }
    void service_trackers() noexcept {
        if (help_.rings(now_)) arrived(Chime::alarm);
        trackers_.service(now_, [&](const DeviceId& who, const char* line,
                                    unsigned tries) noexcept {
            const auto* c = saved_.book.find(who);
            if (!c) return std::uint32_t{0};
            const bool near = power_ == Power::on && !(tries % 2 && lora_reaches(*c));
            const auto token = places_.shares.next_token();
            const bool gone = carry_path(*c, line, token, near) ||
                              (!near && power_ == Power::on && carry_path(*c, line, token, true));
            return gone ? token : std::uint32_t{0};
        });
        if (const auto* t = trackers_.left()) {
            const auto who = t->who;
            trackers_.forget(who);
            if (remove_person(who)) note("The tracker is removed.", View::list);
        }
    }
    void ask_path(const DeviceId& who, std::uint32_t id, std::uint32_t since,
                  bool near = false) noexcept {
        places_.paths.asked(who, since, now_);
        asking_ = {who, {id, since}, 0, 0, now_, now_ + 60000, near};
    }
    // The question goes out, the other way when one does not reach them.
    void service_ask() noexcept {
        auto& a = asking_;
        const auto* c = a.on() && !a.token && now_ >= a.next ? saved_.book.find(a.who) : nullptr;
        if (!c) return;
        char line[places::PathAsk::line_max + 1];
        places::write_path_ask(a.what, line);
        const bool near = a.near || (route_for(*c).bluetooth && !(a.tries % 2 && lora_reaches(*c)));
        const auto token = places_.shares.next_token();
        if (carry_path(*c, line, token, near))
            a.token = token;
        else
            a.next = now_ + 500;
        if (!a.token && now_ >= a.until) a = {};
    }
    struct PathQuestion {
        DeviceId who{};
        places::PathAsk what{};
        std::uint32_t token{};
        unsigned tries{};
        std::uint64_t next{}, until{};
        bool near{};  // by Bluetooth or not at all
        bool on() const noexcept { return !is_zero(who); }
    };
    void tell_path(Share& s, const clocks::Fix* here) noexcept {
        const auto* c = saved_.book.find(s.who);
        if (!c) return;
        const auto* way = places_.ways ? places_.ways->way() : nullptr;
        using State = places::Way::State;
        const bool walks = way && way->state() == State::recording;
        const bool near = route_for(*c).bluetooth && !(s.telling.far() && lora_reaches(*c));
        char line[places::PathNote::line_max + 1];
        const auto next = [&](const auto& trail) noexcept {
            return s.telling.next(
                trail, places_.mine, now_,
                s.lent ? tracker::Profile{}.every_s * 1000ull : PathTelling::gap_ms,
                s.lent && battery_ ? battery_->percent + 1u : 0, line);
        };
        const bool any =
            walks || (s.once && way && way->state() != State::none) ? next(WayTrail{*way})
            : here && !s.once ? next(PlaceTrail{here->at, clock_ ? clock_->at(now_) : 0})
                              : false;
        if (s.telling.over()) s.until = std::min(s.until, now_ + Shares::done_ms);
        if (!any) return;
        const auto token = places_.shares.next_token();
        if (carry_path(*c, line, token, near))
            places_.shares.path_sent(s, token, now_);
        else
            s.telling.not_now(now_);
    }
    bool carry_path(const Contact& c, const char* line, std::uint32_t token, bool near) noexcept {
        if (near) {
            Frame f{};
            if (in_flight_ || !f.text.assign(line) ||
                !link_->random(reinterpret_cast<std::uint8_t*>(&f.id), sizeof f.id) || !f.id)
                return false;
            f.sender = saved_.settings;
            if (core_key_ready_) f.meshcore_key = core_pub_;
            if (!link_->send(c.address, f, token)) return false;
            in_flight_ = token;
            in_flight_since_ = now_;
            return true;
        }
        if (!lora_reaches(c)) return false;
        if (mc_running()) return core_->send_text(c.card.meshcore_key, line, token);
        // Sealed for them alone, or not at all.
        return lora_->pki() && lora_->send_text(c.card.node, line, dice() | 1u, token);
    }
    // What LoRa brought. Only contacts' places are kept; everyone else's on the
    // channel are none of our business.
    void take_places() noexcept {
        while (const auto heard = lora_ ? lora_->take_place() : std::nullopt) {
            const auto* c = saved_.book.find_node(heard->from);
            if (!c) continue;
            const auto& p = heard->position;
            std::uint64_t age = 0;
            const auto utc = clock_ ? clock_->at(now_) : 0;
            if (utc && p.time && utc > p.time) age = std::uint64_t{utc - p.time} * 1000;
            seen_at(c->card.id, p.at, places::about_m(p.bits), age, false);
            if (heard->asked && !(places_.asked(now_) && places_.asked_by == c->card.id)) {
                places_.asked_by = c->card.id;
                places_.asked_at = now_ ? now_ : 1;
                note("Someone asks where you are. See Places.", View::list);
                arrived(Chime::message);
            }
        }
    }
    void service_places() noexcept {
        if (!places_on_) return;
        if (view_ != View::places || !active_)
            place_pages_.leave();
        else
            place_pages_.service(places_, *this, now_);
        places_.miles = clock_ && clock_->look().units != clocks::Units::unset
                            ? clock_->look().units == clocks::Units::miles
                            : saved_.settings.meshtastic.region == 1;
        take_places();
        service_passing();
        auto& shares = places_.shares;
        shares.service(now_);
        if (shares.running() || tracking()) places_.finder.need(now_);
        places_.finder.service(now_);
        places_.people.service(now_);
        const auto* here = places_.finder.here(now_, Shares::fresh_ms);
        if (here) service_way(*here);
        service_paths(here);
        service_ask();
        service_trackers();
        watch_trackers();
        service_lent();
        if (!here || !shares.running()) return;
        if (auto* s = shares.due(here->at, now_, places_.mine)) send_place(*s, *here);
    }
    // Every new place goes to the way, on whatever page its owner is.
    void service_way(const clocks::Fix& here) noexcept {
        if (!tracking() || places_.finder.when() == way_seen_) return;
        way_seen_ = places_.finder.when();
        auto& way = *places_.ways->way();
        const auto utc = clock_ ? clock_->at(now_) : 0;
        if (!*way.name())
            if (const auto m = clock_ ? clock_->here(now_) : std::nullopt) {
                char name[32];
                fit(name, sizeof name, "%04d-%02u-%02u %02u%02u", static_cast<int>(m->date.year),
                    m->date.month, m->date.day, m->hour, m->minute);
                way.call(name);
            }
        switch (way.take(here, now_, utc)) {
            case places::Way::Event::astray:
                note("You have left your route.");
                arrived(Chime::astray);
                break;
            case places::Way::Event::turned:
                note("You walk the wrong way. Turn round.");
                arrived(Chime::astray);
                break;
            case places::Way::Event::arrived:
                note(WayPage::there(way));
                arrived(Chime::paired);
                break;
            case places::Way::Event::back_on:
                note("You are on your route again.");
                ring(Chime::channel);
                break;
            case places::Way::Event::none:
                break;
        }
    }
    void send_place(Share& s, const clocks::Fix& here) noexcept {
        const auto* c = s.group ? nullptr : saved_.book.find(s.who);
        mesh::meshtastic::Position p{};
        p.at = here.at;
        p.height_m = here.height_m;
        p.has_height = true;
        // When it was, not what time it is: it may wait for a free channel or go
        // out twice, and a device without a clock would take it for the time if
        // it said that it came from GPS.
        p.time = clock_ ? clock_->at(now_) : 0;
        p.source = 0;
        p.bits = static_cast<std::uint8_t>(places_.mine.told(here.at, s.bits));
        const auto token = s.group ? 0 : places_.shares.next_token();
        // A network that is no longer private gets nothing.
        const bool ok =
            mt_running() && (s.group ? own_network() : c && c->card.node) &&
            lora_->send_position(s.group ? mesh::meshtastic::broadcast : c->card.node, p, token);
        if (ok)
            places_.shares.told(s, here.at, token, now_, places_.mine);
        else
            places_.shares.not_now(s, now_);
    }
    void places_input(Key key, char typed, char c) noexcept {
        if (place_pages_.typing()) c = typed;
        // The other kind of distances.
        if (key == Key::character && c == 'u' && clock_ && !place_pages_.typing()) {
            auto look = clock_->look();
            look.units = places_.miles ? clocks::Units::metric : clocks::Units::miles;
            clock_->change(look);
            return;
        }
        if (!place_pages_.input(key, c, places_, *this, rows_, now_)) places_left();
    }
    void open_there(const DeviceId& who, bool from_person) noexcept {
        selected_ = who;
        view_ = View::places;
        place_pages_.open_there(who, from_person, places_, rows_, now_);
    }
    void places_left() noexcept {
        view_ = place_pages_.from_person() && !is_tracker(selected_) ? View::contact : View::list;
    }
    // In front of every page's title: a pin while the place is being shared,
    // footsteps while the route is tracked.
    static void mark(ui::Line& title, char icon) noexcept {
        char text[ui::line_bytes + 1];
        fit(text, sizeof text, "%c%c%c %s", ui::mk::danger, icon, ui::mk::end, title.text.data());
        title.set(title.role, text);
    }
    // ---- the device check (v0.1.254) ---------------------------------------------
    // Contacts that can be asked over LoRa for a sign of life: a trace route,
    // which Meshtastic devices answer by themselves. MeshCore has nothing like
    // it for a person, so there only what was heard counts.
    CheckPages::Peers check_peers() const noexcept {
        CheckPages::Peers out{};
        for (std::size_t i = 0; i < saved_.book.size() && out.size < out.name.size(); ++i)
            if (const auto& c = *saved_.book.at(i); askable(c))
                out.name[out.size++] = c.card.name.chars.data();
        return out;
    }
    bool askable(const Contact& c) const noexcept { return mt_running() && lora_reaches(c); }
    void off_input(Key key) noexcept {
        if (moved(key, off_page_.cursor(), off_page_.rows())) return;
        text_scroll_ = 0;
        Off what{};
        if (!off_page_.input(key, what)) {
            view_ = off_from_;
        } else if (what == Off::dark) {
            view_ = off_from_;
            dark_requested_ = true;
        } else if (what != Off::nothing) {
            off_page_.leave(what);
        }
    }
    void check_input(Key key, char c) noexcept {
        if (!checks_) {
            view_ = View::list;
            return;
        }
        const auto peers = check_peers();
        if (!check_pages_.rolling() && moved(key, check_pages_.cursor(), check_pages_.rows(peers)))
            return;
        if (!check_pages_.input(key, c, *checks_, peers, now_)) view_ = View::list;
    }
    void service_check() noexcept {
        using Wish = CheckPages::Wish;
        if (!checks_) return;
        if (view_ != View::check) check_pages_.leave();
        check_pages_.service(now_);
        if (check_pages_.take(Wish::stop_tag) && nfc_) {
            nfc_->stop();
            check_tag_ = false;
        }
        if (check_pages_.take(Wish::read_tag) && nfc_) {
            check_tag_ = nfc_->start_read();
            if (!check_tag_) check_pages_.tag(Nfc::Result::unavailable, *checks_);
        }
        if (check_tag_) {
            std::array<std::uint8_t, 888> area{};
            std::size_t size = 0;
            const auto r = nfc_->poll(area.data(), area.size(), size);
            if (r != Nfc::Result::pending) {
                nfc_->stop();
                check_tag_ = false;
                check_pages_.tag(r, *checks_);
            }
        }
        if (check_pages_.take(Wish::ask)) {
            check_node_ = 0;
            std::size_t left = check_pages_.peer();
            for (std::size_t i = 0; i < saved_.book.size() && !check_node_; ++i)
                if (const auto& c = *saved_.book.at(i); askable(c) && left-- == 0)
                    check_node_ = c.card.node;
            check_asked_ = false;
        }
        if (check_node_) ask_for_check();
    }
    // Asks as soon as the node allows it, then waits for what comes of it.
    void ask_for_check() noexcept {
        using State = mesh::Node::Trace::State;
        if (!trying(checks::Part::radio) || !mt_running()) {
            check_node_ = 0;
            check_pages_.answered(false, nullptr, *checks_);
            return;
        }
        if (!check_asked_) {
            check_asked_ = lora_->trace(check_node_);
            return;
        }
        const auto& t = lora_->tracing();
        if (t.node == check_node_ && t.state == State::waiting) return;
        const bool known = t.node == check_node_ && t.state == State::known;
        const auto heard =
            known ? t.route.back.heard(t.route.back.nodes) : mesh::meshtastic::signal_unknown;
        const auto node = std::exchange(check_node_, 0u);
        check_pages_.answered(known || (t.node == node && t.state == State::reached),
                              heard == mesh::meshtastic::signal_unknown ? nullptr : &heard,
                              *checks_);
    }
    // When a message was written or came: "19:35" or "7:35 PM" where the clock
    // and the zone are known, else how long ago ("5 min"). Nothing when it is
    // from before a restart and nobody knew the time then.
    void when_words(const Entry& e, char* out, std::size_t size) const noexcept {
        const auto here = clock_ ? clock_->here_at(e.when) : std::nullopt;
        const auto utc = clock_ ? clock_->at(now_) : 0;
        if (size) out[0] = 0;
        if (here)
            clocks::time_words(*here, clock_->look().hours24, out, size);
        else if (!e.earlier)
            clocks::age_words((now_ - e.created) / 1000, out, size);
        else if (e.when && utc >= e.when)
            clocks::age_words(utc - e.when, out, size);
    }
    // The line above the first message of a day, unless that day is today.
    // `before`: the message above it, if any.
    bool day_line(const Entry* before, const Entry& e, char* out, std::size_t size) const noexcept {
        const auto today = clock_ ? clock_->here(now_) : std::nullopt;
        const auto day = clock_ ? clock_->here_at(e.when) : std::nullopt;
        if (!today || !day) return false;
        const auto last = before ? clock_->here_at(before->when) : std::nullopt;
        if (last ? last->days == day->days : day->days == today->days) return false;
        char words[24];
        clocks::day_words(*day, *today, clock_->look().hours24, words, sizeof words);
        const auto pad = (ui::page_cols - std::strlen(words)) / 2;
        fit(out, size, "%*s%s", static_cast<int>(pad), "", words);
        return true;
    }

    // ---- the way to a contact (v0.1.250) ---------------------------------------
    // Meshtastic: a trace route. Each device on the way writes itself down
    // with the signal it heard; the last answer stays until the next question.
    // MeshCore: the route it learned, which its messages take, and how well
    // the repeaters on it hear each other (a trace packet, v0.1.251).
    void open_way() noexcept {
        view_ = View::way;
        const auto* c = current();
        way_wanted_ =
            c && lora_reaches(*c) && (mc_running() ? !core_way_fresh(*c) : !way_known(*c));
    }
    // Signals change as people walk; a look a minute later asks once more.
    bool core_way_fresh(const Contact& c) const noexcept {
        return core_->traced(c.card.meshcore_key) && now_ < core_->tracing().at + 60'000;
    }
    // The last question was about this contact.
    bool way_known(const Contact& c) const noexcept {
        const auto& t = lora_->tracing();
        return t.state != mesh::Node::Trace::State::none && t.node == c.card.node;
    }
    // Asks as soon as the node allows it, for as long as the view is open.
    void ask_way() noexcept {
        if (view_ != View::way) way_wanted_ = false;
        const auto* c = way_wanted_ ? current() : nullptr;
        if (c && (mc_running() ? core_->trace(c->card.meshcore_key) : lora_->trace(c->card.node)))
            way_wanted_ = false;
    }
    void way_input(Key key) noexcept {
        const auto* c = current();
        if (key == Key::back || !c || !lora_reaches(*c)) {
            view_ = c ? View::contact : View::list;
            return;
        }
        if (key != Key::select) return;
        if (!mc_running())
            way_wanted_ = lora_->tracing().state != mesh::Node::Trace::State::waiting;
        else if (core_->forget_route(c->card.meshcore_key))
            note("The next message finds the way again.", View::way);
    }
    void draw_way(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[ui::line_bytes + 1];
        p.tone = ui::hue_of(c->card.name.chars.data());
        fit(text, sizeof text, "The way to %s", c->card.name.chars.data());
        title(p, ui::ic::link, text);
        const bool ask = !lora_reaches(*c) ? lost_way(p)
                         : mc_running()    ? core_way(p, *c)
                                           : traced_way(p, *c);
        if (const auto* n = notice()) notice_lines(p, n);
        if (ask) {
            only_choice(p, ui::cyan, ui::ic::link, mc_running() ? "Find a new way" : "Ask again");
            keys_hint(p, "choose");
        } else {
            fit(text, sizeof text, "%s: back", keys_.back);
            hint(p, text);
        }
    }
    // Each draws the page and says whether there is something to choose.
    static bool lost_way(ui::Page& p) noexcept {
        ui::para(p, Role::text, "LoRa is not running, so there is no way to show.");
        return false;
    }
    bool traced_way(ui::Page& p, const Contact& c) const noexcept {
        using State = mesh::Node::Trace::State;
        const auto& t = lora_->tracing();
        if (way_wanted_) {
            if (const auto ms = lora_->trace_wait_ms())
                ui::addf(p, Role::strong, "Asking in %u s.", static_cast<unsigned>(ms / 1000 + 1));
            ui::para(p, Role::muted,
                     "One question every 30 seconds keeps the channel free for messages.");
            return false;
        }
        if (!way_known(c)) return true;
        if (t.state == State::waiting) {
            p.add(Role::strong, "Asking them...");
            ui::para(p, Role::text,
                     "Every device on the way writes itself down. This takes up to a minute.");
            return false;
        }
        if (t.state == State::known) {
            const unsigned sf = lora_->params().spreading_factor;
            traced_stops(p, "There", t.route.there, sf, c.card.name.chars.data());
            traced_stops(p, "Back", t.route.back, sf, nullptr);
            p.add(Role::muted, "Signal: how it heard the one above it.");
        } else if (t.state == State::silent) {
            p.add(Role::warn, "No answer.");
            ui::para(p, Role::text,
                     "They are switched off or out of reach, or nobody in between passes "
                     "messages on.");
        } else {
            p.add(Role::strong, "They were reached.");
            ui::para(p, Role::text, "But their device does not say which way that was.");
        }
        char when[12];
        age(now_, t.at, when, sizeof when);
        ui::addf(p, Role::muted, "Asked %s%s.", when, std::strcmp(when, "now") ? " ago" : "");
        return true;
    }
    // `end`: whose name closes the list; none for this device.
    void traced_stops(ui::Page& p, const char* word, const mesh::meshtastic::Way& way, unsigned sf,
                      const char* end) const noexcept {
        heading(p, word, way.nodes);
        char face[16], id[12];
        for (std::size_t i = 0; i < way.nodes; ++i) {
            const auto node = way.node[i];
            const auto* c = saved_.book.find_node(node);
            const auto* name = c ? &c->card.name : heard_name(node);
            if (!name) mesh::meshtastic::node_id(node, id);
            const char* words = node == mesh::meshtastic::node_unknown ? "unknown device"
                                : name                                 ? name->chars.data()
                                                                       : id;
            if (name)
                avatar(face, sizeof face, words);
            else
                unknown_face(face, sizeof face);
            stop(p, face, words, way.heard(i), sf);
        }
        avatar(face, sizeof face, end ? end : saved_.name.chars.data());
        stop(p, face, end ? end : "You", way.heard(way.nodes), sf);
    }
    bool core_way(ui::Page& p, const Contact& c) const noexcept {
        const auto* pe = core_->find(c.card.meshcore_key);
        if (!pe || !pe->route_known()) {
            p.add(Role::strong, "Not known yet.");
            ui::para(p, Role::text,
                     "The next message goes to everyone in reach. The answer brings the way it "
                     "took.");
            return false;
        }
        using State = mesh::CoreNode::Trace::State;
        const std::size_t count = pe->out_len & 63u;
        const auto* t = core_->traced(pe->key) ? &core_->tracing() : nullptr;
        const bool known = t && t->state == State::known;
        const auto none = mesh::meshtastic::signal_unknown;
        heading(p, "There", static_cast<unsigned>(count));
        for (std::size_t i = 0; i < count; ++i)
            core_stop(p, *pe, i, known ? t->there[i] : none);
        char face[16];
        avatar(face, sizeof face, c.card.name.chars.data());
        core_step(p, face, c.card.name.chars.data(), none);
        if (!count) return true;
        if (known) {
            heading(p, "Back", static_cast<unsigned>(count));
            for (std::size_t i = count; i-- > 0;)
                core_stop(p, *pe, i, i + 1 == count ? none : t->back[count - 2 - i]);
            avatar(face, sizeof face, saved_.name.chars.data());
            core_step(p, face, "You", t->here);
            ui::para(p, Role::muted,
                     "Signal: how it heard the one above it. Only repeaters measure it.");
        } else if (t && t->state == State::waiting) {
            p.add(Role::text, "Asking the repeaters for signals...");
        } else if (t) {
            p.add(Role::muted, "The repeaters sent no signals.");
        }
        ui::para(p, Role::muted,
                 "MeshCore gives only the start of each repeater's ID, so a name can be wrong.");
        return true;
    }
    // Repeater `i` on the route: known by the first byte or bytes of its key only.
    void core_stop(ui::Page& p, const mesh::CoreNode::Peer& pe, std::size_t i,
                   std::int8_t signal) const noexcept {
        const std::size_t bytes = (pe.out_len >> 6) + 1u;
        const auto* hash = pe.out.data() + i * bytes;
        char face[16], id[8];
        std::size_t n = 0;
        for (std::size_t k = 0; k < bytes; ++k)
            n += static_cast<std::size_t>(std::snprintf(id + n, sizeof id - n, "%02X", hash[k]));
        fit(face, sizeof face, "%c%s%c", ui::mk::key, id, ui::mk::end);
        const auto name = core_->name_of(hash, bytes);
        core_step(p, face, name.empty() ? "a repeater" : name.chars.data(), signal);
    }
    void core_step(ui::Page& p, const char* face, const char* name,
                   std::int8_t signal) const noexcept {
        if (signal != mesh::meshtastic::signal_unknown)
            return stop(p, face, name, signal, core_->params().spreading_factor);
        char left[ui::line_bytes + 1];
        fit(left, sizeof left, "%s %s", face, name);
        row(p, false, left, "");
    }

    // ---- invitations (v0.1.247) ----------------------------------------------
    // A private network is shared with a contact as a message that holds its
    // join link, key included. It only travels over a way nobody else can
    // read: the paired Bluetooth link, or LoRa sealed for that contact.
    static std::optional<Join> invitation(const MessageText& text) noexcept {
        if (text.empty() || text.chars[0] != 'h') return std::nullopt;
        auto j = parse_join_url(text.view());
        if (j && !j->has_network()) j.reset();
        return j;
    }
    static bool holds_key(const MessageText& text) noexcept {
        const auto j = invitation(text);
        return (j && j->key == Join::Key::included) || channel_invitation(text);
    }
    // The same for one MeshCore channel, in the form the MeshCore apps read.
    static std::optional<PrivateChannel> channel_invitation(const MessageText& text) noexcept {
        return text.chars[0] == 'm' ? parse_channel_link(text.view()) : std::nullopt;
    }
    // LoRa runs a Meshtastic channel that only people with its key can read.
    // On amateur bands nothing may be encrypted, so no channel is private there.
    bool licensed_region() const noexcept {
        const auto* region = meshtastic::region(saved_.settings.meshtastic.region);
        return region && region->licensed;
    }
    bool private_channel() const noexcept {
        return !saved_.channel.public_key() && !licensed_region();
    }
    bool can_invite(const Contact& c) const noexcept {
        if (use_meshcore()) return private_count() && (c.paired() || private_to(c));
        return lora_ && saved_.settings.meshtastic.set() && private_channel() &&
               (c.paired() || private_to(c));
    }
    // The newest thing this contact wrote that `read` understands.
    template <class Read>
    auto newest_from(const DeviceId& id,
                     Read read) const noexcept -> decltype(read(MessageText{})) {
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto* e = chat_.at(i);
            if (e->peer != id || e->direction != Direction::incoming) continue;
            if (auto found = read(e->text)) return found;
        }
        return std::nullopt;
    }
    // The open chat ends with something of theirs that `read` understands.
    template <class Read>
    bool ends_with(Read read) const noexcept {
        for (std::size_t i = chat_.size(); i-- > 0;) {
            const auto* e = chat_.at(i);
            if (e->peer == selected_) return e->direction == Direction::incoming && read(e->text);
        }
        return false;
    }
    // The newest invitation from this contact to a network we are not on.
    std::optional<Join> invited_by(const DeviceId& id) const noexcept {
        if (!lora_ || is_channel(id)) return std::nullopt;
        const auto j = newest_from(id, invitation);
        return j && !joined(*j) ? j : std::nullopt;
    }
    // The newest channel this contact invited us to, while we are not in it.
    std::optional<PrivateChannel> channel_from(const DeviceId& id) const noexcept {
        if (!core_ || is_channel(id)) return std::nullopt;
        const auto c = newest_from(id, channel_invitation);
        return c && !in_channel(*c) ? c : std::nullopt;
    }
    bool joined(const Join& j) const noexcept {
        return !use_meshcore() && j.meshtastic == saved_.settings.meshtastic &&
               j.channel == saved_.channel;
    }
    void offer(const Join& j, bool invited) noexcept {
        offer_ = j;
        offer_from_ = Name{};
        if (invited)
            if (const auto* c = current()) offer_from_ = c->card.name;
        key_cursor_ = 0;
        view_ = View::tag;
        tag_stage_ = TagStage::offer;
    }
    // On Meshtastic there is one network to share, on MeshCore every private
    // channel; "No" is the last row.
    std::size_t invite_rows() const noexcept { return use_meshcore() ? private_count() + 1 : 2; }
    void invite_input(Key key, char c) noexcept {
        const auto rows = invite_rows();
        if (key_cursor_ >= rows) key_cursor_ = rows - 1;
        if (moved(key, key_cursor_, rows)) return;
        const bool yes = (key == Key::select && key_cursor_ + 1 < rows) ||
                         (key == Key::character && c == 'y' && rows == 2);
        const bool no = (key == Key::select && key_cursor_ + 1 == rows) || key == Key::back ||
                        (key == Key::character && c == 'n');
        if (yes)
            send_invitation();
        else if (no)
            view_ = View::contact;
    }
    void send_invitation() noexcept {
        view_ = View::contact;
        const auto* c = current();
        if (!c || !can_invite(*c)) return note("Your network cannot be shared now.");
        MessageText text{};
        std::size_t n = 0;
        if (use_meshcore()) {
            const auto slot = private_at(key_cursor_ + 1 < invite_rows() ? key_cursor_ : 0);
            if (slot) n = channel_link(keys_of(slot), text.chars.data(), text.chars.size());
        } else {
            Join j{};
            j.meshtastic = saved_.settings.meshtastic;
            j.channel = saved_.channel;
            j.key = Join::Key::included;
            n = join_url(j, text.chars.data(), text.chars.size());
        }
        if (!n || !chat_.queue(selected_, text, 0, now_)) {
            text = MessageText{};
            return note(n ? "Too many unsent messages." : "Your network cannot be shared now.");
        }
        open_chat();
        note_unreachable(*c);
    }
    // The answers to a question, one row each; key_cursor_ is the highlighted one.
    struct Choice {
        std::uint8_t hue;
        char icon;
        const char* words;
    };
    void answers(ui::Page& p, std::initializer_list<Choice> list) const noexcept {
        choices(p, key_cursor_, list);
    }
    static void choices(ui::Page& p, std::size_t cursor,
                        std::initializer_list<Choice> list) noexcept {
        std::size_t i = 0;
        for (const auto& choice : list) {
            const bool focus = i++ == cursor;
            const auto at = menu(p, focus, choice.hue, choice.icon, choice.words);
            if (focus) p.anchor = at;
        }
    }
    void draw_invite(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[96];
        p.tone = tone_network;
        fit(text, sizeof text, "Invite %s?", c->card.name.chars.data());
        title(p, ui::ic::lock, text);
        if (use_meshcore()) return draw_channel_choice(p);
        fit(text, sizeof text, "They get the key to your network %s and can read everything on it.",
            channel_label());
        ui::para(p, Role::text, text);
        p.add(Role::muted, "It goes to them alone, encrypted.");
        answers(p, {{ui::violet, ui::ic::send, "Yes, send the invitation"},
                    {ui::coral, ui::ic::cross, "No"}});
        keys_hint(p, "choose");
    }

    // Everything about them is gone, too. False: they are no contact.
    bool remove_person(const DeviceId id) noexcept {
        const auto index = saved_.book.index_of(id);
        if (!index) return false;
        const auto address = saved_.book.at(*index)->address;
        places_.people.forget(id);
        places_.news.forget(id);
        places_.paths.forget(id);
        places_.shares.stop(id);
        trackers_.forget(id);
        saved_.book.remove(*index);
        chat_.erase(id);
        forget_draft(id);
        persist();
        trust();
        if (power_ == Power::on && !address.empty()) link_->forget(address);
        return true;
    }
    void remove_input(Key key, char c) noexcept {
        if (key == Key::character && c == 'y') {
            const bool known = remove_person(selected_);
            view_ = View::list;
            cursor_ = 0;
            if (known) note("Contact removed.");
        } else if (key == Key::back || key == Key::select || (key == Key::character && c == 'n')) {
            view_ = View::contact;
        }
    }

    // ---- chat --------------------------------------------------------------
    // Unsent words belong to the chat they were typed in (v0.1.248: they
    // followed into the next one opened, a private line into the public
    // channel). One other chat's are kept as well, for a look elsewhere.
    struct Draft {
        DeviceId peer{};
        MessageText text{};
    };
    void open_chat() noexcept {
        if (draft_peer_ != selected_) {
            const Draft left{draft_peer_, draft_};
            draft_ = other_draft_.peer == selected_ ? other_draft_.text : MessageText{};
            if (!left.text.empty() || other_draft_.peer == selected_) other_draft_ = left;
            draft_peer_ = selected_;
        }
        view_ = View::chat;
        chat_straight_ = false;
        scroll_ = 0;
        chat_.read(selected_);
    }
    void forget_draft(const DeviceId& peer) noexcept {
        if (draft_peer_ == peer) draft_ = MessageText{};
        if (other_draft_.peer == peer) other_draft_ = Draft{};
    }
    void chat_input(Key key, char c) noexcept {
        const auto* to = current();
        if (!to) {
            view_ = View::list;
            return;
        }
        if (is_tracker(selected_) && key != Key::back && key != Key::up && key != Key::down) {
            if (key == Key::select && places_on_) open_there(selected_, false);
            return;
        }
        const auto limit = text_limit(*to);
        switch (key) {
            case Key::back:
                view_ = is_channel(selected_) || chat_straight_ ? View::list
                        : is_tracker(selected_)                 ? View::places
                                                                : View::contact;
                if (view_ == View::places) place_pages_.open(&selected_);
                return;
            case Key::up:
                ++scroll_;
                return;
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
                if (c < 32 || c > 126 || (n == 0 && c == ' ')) return;
                if (n >= limit) return note_limit(limit);
                draft_.chars[n] = c;
                return;
            }
            case Key::select:
                break;
        }
        scroll_ = 0;
        if (draft_.empty()) {
            if (const auto j = invitation_waiting()) return offer(*j, true);
            if (const auto offered = channel_waiting()) return join_private(*offered);
            if (answer_map()) return;
            if (const auto* failed = last_failed()) {
                // They would take it for where we are now.
                if (tells_place(failed->text))
                    return note("Share your place again: that one is old.");
                chat_.retry(failed->token, now_);
            }
            return;
        }
        if (draft_.size() > limit) return note_limit(limit);  // the network changed
        if (!chat_.queue(selected_, draft_, 0, now_)) {
            note("Too many unsent messages.");
            return;
        }
        draft_ = MessageText{};
        if (const auto* who = current()) note_unreachable(*who);
    }
    // Says why a message just written has to wait, if it has to.
    void note_unreachable(const Contact& c) noexcept {
        const auto r = route_for(c);
        if (r.bluetooth || r.lora) return;
        if (is_channel(c.card.id))
            note("LoRa is off. Message waits.");
        else if (c.paired() && power_ == Power::off)
            note("Bluetooth is off. Message waits.");
        else
            note("No way to reach them right now.");
    }
    // One press in the chat gets the map they give, or opens ours for them.
    bool answer_map() noexcept {
        Invited get{};
        Asking give{};
        if (!places_on_) return false;
        if (map_waiting(&get, nullptr))
            place_pages_.get_map(get, places_, *this, now_);
        else if (map_waiting(nullptr, &give))
            place_pages_.give_map(give);
        else
            return false;
        view_ = View::places;
        return true;
    }
    // The open chat ends with an invitation nobody has answered yet.
    std::optional<Join> invitation_waiting() const noexcept {
        return ends_with(invitation) ? invited_by(selected_) : std::nullopt;
    }
    std::optional<PrivateChannel> channel_waiting() const noexcept {
        return ends_with(channel_invitation) ? channel_from(selected_) : std::nullopt;
    }
    // The text cursor: ^ for one capital, ^^ until CAPS is pressed again.
    const char* caret() const noexcept {
        return capitals_ == Capitals::off ? "_" : capitals_ == Capitals::next ? "^" : "^^";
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
    // Region, preset and MeshCore settings; which network LoRa uses, where
    // there are two; and last, while there are messages, deleting them all.
    std::size_t radio_rows() const noexcept { return core_ ? 4 : 3; }
    std::size_t setting_rows() const noexcept { return radio_rows() + (chat_.size() ? 1 : 0); }
    void settings_input(Key key) noexcept {
        if (setting_ >= setting_rows()) setting_ = setting_rows() - 1;
        if (moved(key, setting_, setting_rows())) return;
        if (key == Key::back) {
            view_ = network_item() ? View::network : View::list;
        } else if (key == Key::select) {
            if (setting_ == radio_rows()) return ask_clear(true);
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
        if (moved(key, pick_, choices())) return;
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
                if (!region_usable(r)) return;  // footer explains
                if (next.meshtastic.region != r.code) {
                    next.meshtastic.region = r.code;
                    if (!meshtastic::allows(r, next.meshtastic.preset))
                        next.meshtastic.preset = r.default_preset;
                    public_slot(next.meshtastic);
                }
            }
        } else if (setting_ == 1) {
            const auto* r = meshtastic::region(next.meshtastic.region);
            if (!r) return;
            const auto list = meshtastic::presets(r->profile);
            if (pick_ < list.size && next.meshtastic.preset != list.codes[pick_]) {
                next.meshtastic.preset = list.codes[pick_];
                public_slot(next.meshtastic);
                if (lora_ && !lora_->can(next.meshtastic)) return;  // footer explains
            }
        } else {
            if (pick_ == 0)
                next.meshcore = MeshCoreSettings{};
            else if (pick_ <= meshcore::presets.size())
                next.meshcore = meshcore::presets[pick_ - 1].settings;
        }
        view_ = View::settings;
        if (!apply_settings(next)) {
            note("Those settings are not valid.");
            return;
        }
        // The network just set up is the one LoRa uses; clearing one hands
        // the radio to the other if that is set up.
        if (setting_ == 2)
            use_network(next.meshcore.set());
        else if (setting_ == 0)
            use_network(!next.meshtastic.set() && next.meshcore.set());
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

    void keys_hint(ui::Page& p, const char* select_word) const noexcept {
        char text[64];
        fit(text, sizeof text, "%s: %s  %s: back", keys_.select, select_word, keys_.back);
        p.hint.set(Role::hint, text);
    }
    // ---- visual language (v0.1.218) ---------------------------------------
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
        const char lo_kind = ls == Lora::on       ? ui::mk::ok
                             : ls == Lora::failed ? ui::mk::danger
                             : ls == Lora::no_region || ls == Lora::paused || ls == Lora::starting
                                 ? ui::mk::warn
                                 : ui::mk::key;
        char words[16];
        lora_badge(words, sizeof words);
        chip(lo, sizeof lo, lo_kind, ui::ic::lora, words);
        fit(out, size, "%s %s", bt, lo);
    }
    // Text views scroll with up/down; lists move their cursor instead.
    bool text_view() const noexcept {
        return view_ == View::compare || view_ == View::remove || view_ == View::way ||
               (view_ == View::pairing && !(stage_ == Stage::searching && found_size_ > 1));
    }
    int text_scroll() const noexcept {
        return scroll_view_ == view_ && scroll_stage_ == stage_ ? text_scroll_ : 0;
    }
    bool choice_hidden() const noexcept {
        if (text_scroll() <= 0 || text_view()) return false;
        draw(scratch_);
        const auto w = ui::window(scratch_, rows_);
        return scratch_.anchor != ui::Page::none && w.kept > w.view &&
               w.keep[w.start] > scratch_.anchor;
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
            p.add(power_ == Power::on       ? Role::strong
                  : power_ == Power::failed ? Role::warn
                                            : Role::text,
                  power_ == Power::on         ? "Bluetooth ON - contacts can reach you"
                  : power_ == Power::starting ? "Bluetooth starting..."
                  : power_ == Power::failed   ? "Bluetooth failed - restart the device"
                                              : "Bluetooth OFF");
        }
        if (const auto* n = notice()) notice_lines(p, n);
        if (!saved_.book.size())
            p.add(Role::muted, nfc_ ? "No contacts yet. Pair or tap a tag."
                                    : "No contacts yet. Pair one below.");
        else
            p.gap();
        const std::size_t count = items();
        const std::size_t cursor = cursor_ < count ? cursor_ : count - 1;
        for (std::size_t i = 0; i < count; ++i) {
            const bool focus = i == cursor;
            std::size_t index = 0, at = ui::Page::none;
            char left[ui::line_bytes + 1], right[24];
            switch (item(i, index)) {
                case Item::new_message: {
                    const auto* e = chat_.newest_unread();
                    fit(left, sizeof left, "New message: %s", e ? name_of(e->peer) : "");
                    unread_chip(right, sizeof right, chat_.unread());
                    at = menu(p, focus, ui::coral, ui::ic::chat, left, right);
                    break;
                }
                case Item::new_place: {
                    const auto* s = places_.news.newest(places_.people);
                    fit(left, sizeof left, "New place: %s", s ? name_of(s->who) : "");
                    clocks::age_words(s ? (now_ - s->when) / 1000 : 0, right, sizeof right);
                    at = menu(p, focus, ui::green, ui::ic::pin, left, right);
                    break;
                }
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
                    if (is_tracker(c.card.id)) tracker_row(c, face, left, right);
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::pair:
                    at = menu(p, focus, ui::sky, ui::ic::plus, "Pair a nearby device");
                    break;
                case Item::settings:
                    at = menu(p, focus, ui::amber, ui::ic::gear, "My radio settings");
                    break;
                case Item::network:
                    at = menu(p, focus, ui::violet, ui::ic::lora, "My network and tags");
                    break;
                case Item::everyone: {
                    // The channel: # and a globe (public) or a lock (private), in violet.
                    fit(left, sizeof left, "%c%c%c%c %s", ui::mk::avatar(ui::violet), ui::ic::hash,
                        private_channel() ? ui::ic::lock : ui::ic::globe, ui::mk::end,
                        channel_label());
                    unread_chip(right, sizeof right, chat_.unread(everyone_id()));
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::channel: {
                    // A channel: # in violet (and a lock), then its name.
                    const auto& hc = channels_[index - 1];
                    channel_row(left, sizeof left, index);
                    unread_chip(right, sizeof right, chat_.unread(hc.card.id));
                    at = row(p, focus, left, right);
                    break;
                }
                case Item::power:
                    at = menu(p, focus, ui::sky, ui::ic::bt,
                              power_ == Power::off || power_ == Power::failed
                                  ? "Turn Bluetooth on"
                                  : "Turn Bluetooth off");
                    break;
                case Item::time:
                    clock_text(right, sizeof right);
                    at =
                        menu(p, focus, ui::amber, ui::ic::clock, "Time", *right ? right : "set up");
                    break;
                case Item::places: {
                    const auto n = places_.shares.size();
                    fit(right, sizeof right, "%s", n ? "sharing" : tracking() ? "tracking" : "");
                    at = menu(p, focus, ui::green, ui::ic::pin, "Places and map", right);
                    break;
                }
                case Item::check:
                    at = menu(p, focus, ui::amber, ui::ic::checks, "Check this device");
                    break;
                case Item::extra:
                    at = menu(p, focus, ui::amber, ui::ic::tools, extra_);
                    break;
                case Item::sound:
                    if (sound_ == Sound::failed)
                        fit(right, sizeof right, "not working");
                    else if (volume_)
                        fit(right, sizeof right, "%u%%", static_cast<unsigned>(volume_));
                    else
                        fit(right, sizeof right, "off");
                    at = menu(p, focus, ui::amber, ui::ic::bell, "Sound", right);
                    break;
                case Item::vibration:
                    at = menu(p, focus, ui::amber, ui::ic::shake, "Vibration",
                              vibration_ == Toggle::on ? "on" : "off");
                    break;
                case Item::light:
                    at = menu(p, focus, ui::amber, ui::ic::sun,
                              key_light_ == KeyLight::on ? "Turn keyboard light off"
                                                         : "Turn keyboard light on");
                    break;
                case Item::off:
                    at = menu(p, focus, ui::coral, ui::ic::power, "Screen, power, buttons");
                    break;
            }
            if (focus) p.anchor = at;
        }
        if (saved_.book.size() && any_list_mismatch())
            p.add_footer(Role::warn, "! = radio settings differ");
        // Some rows open something, others change it on the spot.
        std::size_t unused = 0;
        const auto at = item(cursor, unused);
        const bool changes =
            at == Item::sound || at == Item::vibration || at == Item::light || at == Item::power;
        char text[64];
        fit(text, sizeof text, "%s: move  %s: %s  %s: back", keys_.move, keys_.select,
            changes ? "change" : "open", keys_.back);
        hint(p, text);
    }
    bool any_list_mismatch() const noexcept {
        for (std::size_t i = 0; i < saved_.book.size(); ++i)
            if (any_mismatch(*saved_.book.at(i))) return true;
        return false;
    }

    void draw_pairing(ui::Page& p) const noexcept {
        p.tone = tone_pair;
        title(p, ui::ic::bt, "Pair a nearby device");
        if (saved_.has_identity)
            ui::addf(p, Role::muted, "This device: %s", saved_.name.chars.data());
        p.gap();
        char text[64];
        switch (stage_) {
            case Stage::waiting_radio:
                p.add(Role::text, "Turning Bluetooth on...");
                break;
            case Stage::searching:
                p.add(Role::text, "Open Pair on the other device too.");
                p.add(Role::text, "A tracker: hold its button 3 seconds.");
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
                p.add(Role::text, tracker_named(peer_name_) ? "It has no screen: there is no code."
                                                            : "A code appears on both screens.");
                break;
            case Stage::code:
                ui::addf(p, Role::text, "Pairing with %s",
                         peer_name_.empty() ? "a nearby device" : peer_name_.chars.data());
                p.gap();
                p.add(Role::text, "Does the other screen show this code?");
                p.gap();
                // The code as one large chip, centred: the thing to compare.
                ui::addf(p, Role::text, "              %c %03u %03u %c", ui::mk::info,
                         static_cast<unsigned>(code_ / 1000), static_cast<unsigned>(code_ % 1000),
                         ui::mk::end);
                p.gap();
                p.add(Role::warn, "Only say yes if both codes match.");
                fit(text, sizeof text, "Y or %s: yes   N or %s: no", keys_.select, keys_.back);
                hint(p, text);
                return;
            case Stage::accepted:
                if (tracker_named(peer_name_)) {
                    ui::addf(p, Role::strong, "%c Found your tracker.", ui::ic::check);
                    p.gap();
                    ui::addf(p, Role::text, "%s", peer_name_.chars.data());
                    break;
                }
                ui::addf(p, Role::strong, "%c Code confirmed.", ui::ic::check);
                p.gap();
                p.add(Role::text, "Confirm the code on the other device.");
                break;
            case Stage::done:
                ui::addf(p, Role::text, "%c%c%c Paired with %s.", ui::mk::ink_ok, ui::ic::check,
                         ui::mk::end, peer_name_.chars.data());
                p.add(Role::text, "Saved to contacts.");
                p.gap();
                p.add(Role::text, is_tracker(selected_) ? "It obeys this device from now on."
                                                        : "You can message them now.");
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
                    ui::addf(p, Role::warn, "Contacts are full (%u).",
                             static_cast<unsigned>(ContactBook::capacity));
                    p.add(Role::text, "Remove one to pair a new device.");
                } else {
                    p.add(Role::warn, "Pairing did not finish:");
                    ui::addf(p, Role::warn, "%s.", failure_text(failure_));
                    keys_hint(p, "try again");
                    return;
                }
                break;
            case Stage::idle:
                break;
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
            case Match::same:
                ui::addf(p, Role::text, "%s: same (%s)", label, ours);
                return;
            case Match::heard:
                ui::addf(p, Role::strong, "%s: working", label);
                return;
            case Match::unset:
                ui::addf(p, Role::muted, "%s: not set on either", label);
                return;
            case Match::unsupported:
                ui::addf(p, Role::warn, "%s: theirs not understood", label);
                return;
            default:
                break;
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
        fit(text, sizeof text, "%s: %s", differ ? "Settings differ" : "Settings",
            c->card.name.chars.data());
        title(p, differ ? ui::ic::alert : ui::ic::gear, text);
        // The question and its legal notice stay in view; Up reveals the details.
        p.bottom = true;
        p.add(Role::muted, from_pairing_ ? "Contact saved. LoRa needs a match."
                                         : "LoRa needs the same settings.");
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

    void draw_contact(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        // Their own colour runs through their screens.
        p.tone = ui::hue_of(c->card.name.chars.data());
        title(p, ui::ic::person, c->card.name.chars.data());
        // Actions first, so the primary one is always in view.
        std::array<Action, actions_max> list{};
        const auto count = actions(*c, list);
        const auto cursor = action_ < count ? action_ : count - 1;
        for (std::size_t i = 0; i < count; ++i) {
            const bool focus = i == cursor;
            std::size_t at = 0;
            char words[40];
            switch (list[i]) {
                case Action::message:
                    unread_chip(words, sizeof words, chat_.unread(c->card.id));
                    at = menu(p, focus, p.tone, ui::ic::chat, "Messages", words);
                    break;
                case Action::on_map: {
                    const auto* s = places_.people.find(c->card.id);
                    clocks::age_words(s ? (now_ - s->when) / 1000 : 0, words, sizeof words);
                    at = menu(p, focus, ui::sky, ui::ic::map, "Show them on the map", words);
                    break;
                }
                case Action::send_by:
                    fit(words, sizeof words, "Send by: %s", via_name(c->via));
                    at = menu(p, focus, ui::violet, ui::ic::send, words);
                    break;
                case Action::join:
                    at = menu(p, focus, ui::mint, ui::ic::lock, "Join their network");
                    break;
                case Action::channel:
                    fit(words, sizeof words, "Join their channel %s",
                        channel_from(c->card.id)->name.chars.data());
                    at = menu(p, focus, ui::mint, ui::ic::lock, words);
                    break;
                case Action::invite:
                    at = menu(p, focus, ui::violet, ui::ic::lock,
                              use_meshcore() ? "Invite to my channel" : "Invite to my network");
                    break;
                case Action::way:
                    at = menu(p, focus, ui::cyan, ui::ic::link, "Show the way");
                    break;
                case Action::place:
                    at = menu(p, focus, ui::green, ui::ic::pin,
                              places_.people.find(c->card.id) ? "Where they are" : "Places");
                    break;
                case Action::settings:
                    at = menu(p, focus, ui::amber, ui::ic::gear,
                              can_adopt(*c) ? "Switch to their settings" : "Radio settings");
                    break;
                case Action::clear:
                    at = menu(p, focus, ui::coral, ui::ic::chat, "Delete messages");
                    break;
                case Action::remove:
                    at = menu(p, focus, ui::coral, ui::ic::cross, "Remove contact");
                    break;
            }
            if (focus) p.anchor = at;
        }
        p.gap();
        const auto mt = match(*c, Network::meshtastic), mc = match(*c, Network::meshcore);
        // Someone known only from one network (a message or an advert) shows
        // only that network; paired devices show both.
        const bool show_mt = c->paired() || c->card.node,
                   show_mc = c->paired() || c->card.has_meshcore_key();
        if (show_mt)
            ui::addf(p, *match_text(mt) == '!' ? Role::warn : Role::text, "Meshtastic: %s",
                     match_text(mt));
        if (show_mc)
            ui::addf(p, *match_text(mc) == '!' ? Role::warn : Role::text, "MeshCore: %s",
                     match_text(mc));
        if (c->paired())
            ui::addf(p, Role::muted, "%s, Meshable %u.%u.%u, paired", model_name(c->card.model),
                     static_cast<unsigned>(c->card.firmware.major),
                     static_cast<unsigned>(c->card.firmware.minor),
                     static_cast<unsigned>(c->card.firmware.patch));
        else if (c->card.model == Model::unknown && (c->card.node || c->card.has_meshcore_key()))
            ui::addf(p, Role::muted, "%s node, not paired",
                     c->card.node ? "Meshtastic" : "MeshCore");
        else
            ui::addf(p, Role::muted, "%s, not paired", model_name(c->card.model));
        if (core_ && c->card.has_meshcore_key()) {
            const auto& k = c->card.meshcore_key;
            ui::addf(p, Role::muted, "MeshCore ID %02X%02X%02X%02X", k[0], k[1], k[2], k[3]);
            // How messages to them travel (v0.1.234), once a route is learned.
            if (const auto* pe = mc_running() ? core_->find(k) : nullptr) {
                const unsigned hops = pe->out_len & 63u;
                if (!pe->route_known())
                    p.add(Role::muted, "Route: not learned yet");
                else if (!hops)
                    p.add(Role::text, "Route: in range, direct");
                else
                    ui::addf(p, Role::text, "Route: over %u other device%s", hops,
                             hops == 1 ? "" : "s");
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
        if (const auto* text = notice()) notice_lines(p, text);
        keys_hint(p, "choose");
    }

    void draw_remove(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        p.tone = tone_danger;
        fit(text, sizeof text, "Remove %s?", c->card.name.chars.data());
        title(p, ui::ic::alert, text);
        p.gap();
        p.add(Role::warn, "Deletes the contact, the Bluetooth");
        p.add(Role::warn, "pairing and your chat with them.");
        p.add(Role::muted, "They keep you until they remove you.");
        fit(text, sizeof text, "Y: remove   N or %s: keep", keys_.back);
        hint(p, text);
    }

    // What a bubble says: an invitation is not shown as the link it is.
    static const char* bubble_text(const Entry& e, bool channel) noexcept {
        if (!channel && channel_invitation(e.text))
            return e.direction == Direction::outgoing ? "Invitation to my channel"
                                                      : "Invitation to their channel";
        if (channel || !invitation(e.text)) return e.text.chars.data();
        return e.direction == Direction::outgoing ? "Invitation to my network"
                                                  : "Invitation to their network";
    }
    // One message as the lines it takes: its day where that changes, then the
    // bubble with the time beside it.
    void message_lines(std::size_t i, bool channel, Wrapped& w) const noexcept {
        w = Wrapped{};
        const auto& e = *chat_.at(i);
        const Entry* before = nullptr;
        for (std::size_t k = i; !before && k-- > 0;)
            if (chat_.at(k)->peer == e.peer) before = chat_.at(k);
        w.day = day_line(before, e, w.rows[0].data(), w.rows[0].size());
        w.count = w.day ? 1 : 0;
        char when[12];
        when_words(e, when, sizeof when);
        wrap(e, bubble_text(e, channel), when, channel, w);
    }
    void draw_chat(ui::Page& p) const noexcept {
        const auto* c = current();
        if (!c) return;
        char text[64];
        const bool channel = is_channel(c->card.id);
        if (channel) {
            p.tone = tone_network;
            const bool shared = c->card.id == everyone_id(),
                       own = private_slot(channel_slot(c->card.id)),
                       closed = own || (shared && !use_meshcore() && private_channel());
            fit(text, sizeof text, "%s - %s", shared ? channel_label() : c->card.name.chars.data(),
                own      ? "private channel"
                : closed ? "private network"
                : shared ? "everyone nearby"
                         : "topic channel");
            title(p, closed ? ui::ic::lock : ui::ic::hash, text);
        } else {
            p.tone = ui::hue_of(c->card.name.chars.data());
            fit(text, sizeof text, "%s%s", c->card.name.chars.data(),
                any_mismatch(*c) ? "   ! LoRa settings differ" : "");
            title(p, private_to(*c) ? ui::ic::lock : ui::ic::chat,
                  text);  // lock: private over LoRa
        }
        // Newest at the bottom. Find where the latest `keep` lines begin, then
        // add them oldest to newest, re-wrapping one message at a time.
        constexpr std::size_t keep = 24;
        constexpr std::size_t none = static_cast<std::size_t>(-1);
        std::size_t used = 0, skipped = 0, first = none, last = none, drop = 0;
        Wrapped w{};
        for (std::size_t i = chat_.size(); i-- > 0 && used < keep;) {
            if (chat_.at(i)->peer != c->card.id) continue;
            if (skipped < scroll_) {
                ++skipped;
                continue;
            }
            message_lines(i, channel, w);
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
        const bool tag = is_tracker(c->card.id);
        if (chat_.count(c->card.id) == 0)
            p.add(Role::muted, tag ? "It has told nothing yet." : "No messages yet. Say hello.");
        for (std::size_t i = first; first != none && i <= last; ++i) {
            if (chat_.at(i)->peer != c->card.id) continue;
            message_lines(i, channel, w);
            for (std::size_t k = i == first ? drop : 0; k < w.count; ++k)
                p.add(w.day && k == 0 ? Role::muted : Role::text, w.rows[k].data());
        }
        p.bottom = true;
        p.pack_bottom = true;
        const auto* said = notice();
        if (tag) {  // it tells, and has no screen to read anything on
            if (said) notice_lines(p, said);
            fit(text, sizeof text, "%s: map  %s: back  %s: older", keys_.send, keys_.back,
                keys_.older);
            return hint(p, text);
        }
        if (said) {
            notice_lines(p, said);
        } else if (invitation_waiting()) {
            fit(text, sizeof text, "%s: see their invitation", keys_.send);
            p.add_footer(Role::strong, text);
        } else if (const auto offered = channel_waiting()) {
            fit(text, sizeof text, "%s: join %s", keys_.send, offered->name.chars.data());
            p.add_footer(Role::strong, text);
        } else if (const char* map_words = map_footer()) {
            fit(text, sizeof text, "%s: %s", keys_.send, map_words);
            p.add_footer(Role::strong, text);
        } else if (latest_out && !Chat::finished(*latest_out) && holds_key(latest_out->text) &&
                   !route_for(*c).bluetooth && !private_to(*c)) {
            p.add_footer(Role::warn, "Waits until only they can read it.");
        } else if (latest_out && latest_out->status == Status::waiting) {
            fit(text, sizeof text, "Not delivered yet - %s",
                latest_out->failure == Failure::out_of_range ? "out of range" : "retrying");
            p.add_footer(Role::warn, text);
        } else if (latest_out && latest_out->status == Status::sending && latest_out->passed_on) {
            p.add_footer(Role::muted, "Another device is passing it on.");
        } else if (latest_out && latest_out->status == Status::failed) {
            p.add_footer(Role::warn, latest_out->failure == Failure::too_long
                                         ? "Not sent: too long for MeshCore."
                                     : latest_out->failure == Failure::security ||
                                             latest_out->failure == Failure::rejected
                                         ? "Not sent: pair with them again."
                                     : tells_place(latest_out->text)
                                         ? "Not sent. Share your place again."
                                         : "Not sent. Send empty to retry.");
        } else if (is_channel(c->card.id) && c->card.id != everyone_id()) {
            if (!lora_running())
                p.add_footer(Role::warn, "LoRa is off - set your region first");
            else
                p.add_footer(Role::muted, private_slot(channel_slot(c->card.id))
                                              ? "Only people with its key can read this"
                                              : "Anyone who knows the name can read");
        } else if (c->card.id == everyone_id()) {
            if (!lora_running())
                p.add_footer(Role::warn, "LoRa is off - set your region first");
            else if (!private_channel())
                p.add_footer(Role::muted, "Public: anyone nearby can read this");
            else
                p.add_footer(Role::muted, "Private: only invited people can read");
        } else if (latest_out && latest_out->status == Status::delivered && !latest_out->proven) {
            p.add_footer(Role::muted, "Delivered. Their receipt is not signed.");
        } else if (!route_for(*c).bluetooth && !route_for(*c).lora) {
            p.add_footer(Role::warn, c->paired() && power_ != Power::on
                                         ? "Bluetooth is off - turn it on to send"
                                         : "Not reachable now - message waits");
        }
        const auto n = draft_.size();
        const auto start = n > 36 ? n - 36 : 0;
        if (!n && keys_.typing)
            fit(text, sizeof text, "> %s  %c%s%c", caret(), ui::mk::ink_muted, keys_.typing,
                ui::mk::end);
        else
            fit(text, sizeof text, "> %s%s", draft_.chars.data() + start, caret());
        p.add_footer(Role::edit, text);
        fit(text, sizeof text, "%s: send  %s: back  %s: older", keys_.send, keys_.back,
            keys_.older);
        hint(p, text);
    }

    const char* map_footer() const noexcept {
        Invited get{};
        Asking give{};
        return !places_on_                   ? nullptr
               : map_waiting(&get, nullptr)  ? "get this map"
               : map_waiting(nullptr, &give) ? "give them a map"
                                             : nullptr;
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
        for (std::size_t i = 0; i < setting_rows(); ++i) {
            const bool focus = setting_ == i;
            const char mark = focus ? '>' : ' ';
            const auto role = focus ? Role::focus : Role::text;
            const auto at =
                i == radio_rows() ? ui::addf(p, role, "%c Delete all messages", mark)
                : i == 0
                    ? ui::addf(p, role, "%c Meshtastic region: %s", mark, r ? r->name : "Not set")
                : i == 1 ? ui::addf(p, role, "%c Meshtastic preset: %s", mark,
                                    r ? meshtastic::preset_name(s.meshtastic.preset) : "-")
                : i == 2 ? ui::addf(p, role, "%c MeshCore: %s", mark, mc)
                         : ui::addf(p, focus ? Role::focus : Role::strong, "%c LoRa uses: %s", mark,
                                    use_meshcore() ? "MeshCore" : "Meshtastic");
            if (focus) p.anchor = at;
        }
        p.gap();
        if (const auto* n = notice()) notice_lines(p, n);
        if (where_ == Identity::card)
            p.add(Role::muted, "Identity: on this SD card");
        else if (where_ == Identity::card_unreadable)
            p.add(Role::warn, "SD card identity unreadable");
        p.add(Role::muted, store_->keeps_chats() ? "Messages: kept on this SD card"
                                                 : "Messages: kept until a restart");
        if (!store_ok_) p.add(Role::warn, "Nothing is saved: storage unreadable");
        p.add(Role::muted, "Choose the region where you are.");
        p.add(Role::muted, "Contacts see changes when you next");
        p.add(Role::muted, "message them.");
        if (!lora_ && !core_)
            p.add(Role::muted, "LoRa sending is not in this version.");
        else if (mc_running()) {
            char f[16];
            mhz(core_->params().frequency_hz / 1000, f, sizeof f);
            ui::addf(p, Role::muted, "LoRa on: MeshCore %s MHz", f);
        } else if (const auto* lp = mt_running() ? &lora_->params() : nullptr) {
            char f[16];
            mhz(lp->frequency_hz / 1000, f, sizeof f);
            ui::addf(p, Role::muted, "LoRa on: %s MHz, slot %u", f,
                     static_cast<unsigned>(lp->slot));
        }
        keys_hint(p, "change");
    }

    void draw_pick(ui::Page& p) const noexcept {
        const auto count = choices();
        const char* titles[] = {"Meshtastic region", "Meshtastic preset", "MeshCore settings"};
        p.tone = tone_settings;
        title(p, ui::ic::gear, titles[setting_]);
        p.add(Role::muted, setting_ == 0 ? "Choose where you use the radio."
                                         : "Both devices must use the same.");
        for (std::size_t i = 0; i < count; ++i) {
            char label[40];
            choice_label(i, label, sizeof label);
            const bool focus = i == pick_;
            const auto at =
                ui::addf(p, focus ? Role::focus : Role::text, "%c %s", focus ? '>' : ' ', label);
            if (focus) p.anchor = at;
        }
        if (setting_ == 0 && pick_ > 0 && pick_ <= meshtastic::regions.size()) {
            const auto& reg = meshtastic::regions[pick_ - 1];
            char lo[12], hi[12], text[40];
            mhz(reg.lower_khz, lo, sizeof lo);
            mhz(reg.upper_khz, hi, sizeof hi);
            fit(text, sizeof text, "%s-%s MHz%s", lo, hi,
                !region_usable(reg) ? " - not on this radio"
                : reg.licensed      ? " - license needed"
                                    : "");
            p.add_footer(reg.licensed || !region_usable(reg) ? Role::warn : Role::muted, text);
        }
        if (setting_ == 1 && lora_)
            if (const auto* r = meshtastic::region(saved_.settings.meshtastic.region)) {
                const auto list = meshtastic::presets(r->profile);
                if (pick_ < list.size && !lora_->can({r->code, list.codes[pick_], 0}))
                    p.add_footer(Role::warn, "Not possible on this radio.");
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
            const auto list =
                r ? meshtastic::presets(r->profile) : meshtastic::PresetList{nullptr, 0};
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
        if (mc_running())
            return c.card.has_meshcore_key();  // MeshCore messages are always end to end
        return lora_ && lora_->running() && lora_->pki() && c.card.node &&
               c.card.node != mesh::meshtastic::broadcast && lora_->knows_key(c.card.node);
    }
    // ---- Meshtastic key pair (v0.1.222) -----------------------------------------
    // Loaded from the store, or made once from random numbers. A device that
    // has those only while Bluetooth runs switches it on for that, and off
    // again afterwards. Without the key LoRa works, without private messages.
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
        // Still used for this run if saving fails.
        if (store_ok_) (void)store_->save_secret(mesh_key_);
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
            if (worker_->submit(pub_job_) && pub_job_.done())
                return ensure_mesh_pub();  // the inline worker
        }
        return false;
    }
    // ---- learned Meshtastic keys across restarts (v0.1.223) ---------------------
    void restore_peers() noexcept {
        self::restore_peers(*store_, *lora_);
        peers_epoch_ = lora_->key_epoch();
    }
    void save_peers() noexcept {
        std::uint8_t buf[records::mesh_peers_max];
        save_blob(records::mesh_peers, buf, self::peers_record(*lora_, buf));
        peers_epoch_ = lora_->key_epoch();
    }
    mesh::NodeConfig lora_config() const noexcept {
        return self::node_config(saved_, model_, mesh_key_ready_ ? &mesh_key_ : nullptr,
                                 mesh_pub_ready_ ? &mesh_pub_ : nullptr);
    }
    // Starts the node with `cfg` when it should run and is allowed to try.
    // True when it has just started.
    template <class NodeT, class Config>
    bool keep_running(NodeT& node, const Config& cfg, Config& applied, bool changed,
                      RadioStarts& starts) noexcept {
        if (changed) starts.forgive();
        if ((node.running() && !changed) || radio_ != Radio::free || !starts.may(now_))
            return false;
        applied = cfg;
        const bool ok = node.start(cfg, now_);
        if (!ok && !starts.failed()) note("LoRa could not start with these settings.", View::list);
        starts.started(ok, now_);
        return ok;
    }
    // One step of the node, which stops by itself when its chip does.
    template <class NodeT>
    void service_radio(NodeT& node, RadioStarts& starts) noexcept {
        const bool ran = node.running();
        node.service(now_);
        if (ran && !node.running()) starts.stopped(now_);
    }
    void service_lora() noexcept {
        if (!lora_ && !core_) return;
        if (core_ && !chans_loaded_) load_channels();
        // One radio: stop the network not in use before starting the other.
        const bool core_wanted = saved_.lora && use_meshcore();
        if (core_wanted) {
            if (lora_ && lora_->running()) lora_->stop();
            lora_starts_.forgive();
            service_core(true);
            return;
        }
        service_core(false);
        if (!lora_) return;
        // The Meshtastic node number comes from the device ID. If a device
        // has random numbers only while a radio runs, start Bluetooth once so
        // LoRa is not left waiting after setup. It can be turned off again
        // afterwards; the ID is kept.
        if (saved_.lora && saved_.settings.meshtastic.set() && !saved_.has_identity) {
            ensure_identity();
            if (!saved_.has_identity && power_ == Power::off && !identity_radio_tried_) {
                identity_radio_tried_ = true;
                power_on();
            }
        }
        const bool wanted =
            saved_.lora && saved_.settings.meshtastic.set() && saved_.has_identity && node_number();
        if (wanted) {
            ensure_mesh_key();
            // Start once the public key is back from the worker (about 0.2 s),
            // so private messages work from the first packet.
            if (mesh_key_ready_ && !mesh_pub_ready_ && !ensure_mesh_pub()) return;
        }
        if (!wanted) {
            if (lora_->running()) lora_->stop();
            lora_starts_.forgive();
        } else {
            const auto cfg = lora_config();
            (void)keep_running(*lora_, cfg, lora_applied_, !self::same(cfg, lora_applied_),
                               lora_starts_);
        }
        // Relaying changes without restarting the radio (never in licensed regions).
        if (lora_->running() && lora_->relaying() != saved_.relay && !lora_applied_.licensed)
            lora_->set_relay(saved_.relay);
        lora_->hold_relay(battery_low_);
        // Learned keys: restored once the node runs with a key, saved when new.
        if (lora_->running() && lora_->pki()) {
            if (!peers_restored_) {
                peers_restored_ = true;
                restore_peers();
                restore_names();
            } else if (lora_->key_epoch() != peers_epoch_) {
                save_peers();
            }
        }
        if (names_changed_ && now_ >= (names_saved_at_ ? names_saved_at_ + names_ms : 60'000))
            save_names();
        service_radio(*lora_, lora_starts_);
        mesh::Node::Event e{};
        for (unsigned i = 0; i < 8 && lora_->poll(e); ++i)
            lora_event(e);
        ask_way();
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
        void run() noexcept override { ok = self::core_identity(secret, pub, prv); }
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
            if (core_key_ready_) publish();  // for the devices that pair from now on
            return;
        }
        if (core_job_.idle()) {
            core_job_.secret = mesh_key_;
            if (worker_->submit(core_job_) && core_job_.done())
                ensure_core_key();  // the inline worker
        }
    }
    mesh::CoreConfig core_config() const noexcept {
        return self::core_config(saved_, core_pub_, core_prv_);
    }
    void restore_core() noexcept {
        std::size_t n = core_buf_.size();
        if (store_->load_blob(records::core_peers, core_buf_.data(), n))
            (void)core_->restore(core_buf_.data(), n);
        core_epoch_ = core_->epoch();
        n = core_buf_.size();
        if (store_->load_blob(records::core_places, core_buf_.data(), n))
            core_->restore_places(core_buf_.data(), n);
        places_epoch_ = core_->places_epoch();
    }
    void save_places() noexcept {
        const auto n = core_->save_places(core_buf_.data(), core_buf_.size());
        if (n) save_blob(records::core_places, core_buf_.data(), n);
        places_epoch_ = core_->places_epoch();
        places_saved_at_ = now_;
    }
    void save_core() noexcept {
        const auto n = core_->save(core_buf_.data(), core_buf_.size());
        if (n) save_blob(records::core_peers, core_buf_.data(), n);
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
            core_starts_.forgive();
            return;
        }
        // The identity needs the key secret, made the first time as for Meshtastic.
        ensure_mesh_key();
        ensure_core_key();
        if (!core_key_ready_) return;
        if (!core_restored_) {
            core_restored_ = true;
            restore_core();  // before the first start, so the clock continues
        }
        const auto cfg = core_config();
        if (keep_running(*core_, cfg, core_applied_, !self::same(cfg, core_applied_), core_starts_))
            sync_core_peers();
        if (core_->running() && core_->epoch() != core_epoch_ && now_ >= core_saved_at_ + 30000)
            save_core();
        // Names of repeaters come and go; every ten minutes is soon enough.
        if (core_->places_epoch() != places_epoch_ &&
            now_ >= (places_saved_at_ ? places_saved_at_ + names_ms : 60'000))
            save_places();
        if (core_->config().relay != saved_.relay) core_->set_relay(saved_.relay);
        core_->hold_relay(battery_low_);
        service_radio(*core_, core_starts_);
        mesh::CoreNode::Event e{};
        for (unsigned i = 0; i < 8 && core_->poll(e); ++i)
            core_event(e);
        ask_way();
    }
    static Failure core_failure(mesh::CoreNode::Failure f) noexcept {
        switch (f) {
            case mesh::CoreNode::Failure::no_ack:
                return Failure::out_of_range;
            case mesh::CoreNode::Failure::busy:
                return Failure::busy;
            case mesh::CoreNode::Failure::unknown:
                return Failure::rejected;
            default:
                return Failure::link_lost;
        }
    }
    // A contact for someone first known on MeshCore.
    const Contact* core_contact(const mesh::ed25519::PublicKey& key,
                                const contacts::Text<31>& heard) noexcept {
        if (const auto* c = saved_.book.find_meshcore(key)) return c;
        Card card{};
        card.id = heard_id(key);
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
            case K::delivered:  // the number in it needs the message, which only they can read
            case K::failed:
                lora_result(e.token, e.kind == K::delivered, true, core_failure(e.failure));
                break;
            case K::passed_on:
                lora_passed_on(e.token);
                break;
            case K::peer: {
                const auto* c = saved_.book.find_meshcore(e.from);
                if (c) {
                    if (!c->paired() && !e.name.empty() &&
                        c->card.name.view() != e.name.view().substr(0, name_max)) {
                        Card card = c->card;
                        card.name.assign(e.name.view().substr(0, name_max));
                        saved_.book.put_remote(card);
                        persist();
                    }
                    heard(c->card.id, Network::meshcore);
                    follows_word(c->card.id);
                    seen_there(c->card.id, e.at, 0, 0);
                    chat_.reachable(c->card.id, now_);  // what waits for them goes now
                } else if (e.is_new &&
                           saved_.book.size() + core_free_places <= ContactBook::capacity) {
                    if (const auto* added = core_contact(e.from, e.name))
                        heard(added->card.id, Network::meshcore);
                }
                break;
            }
            case K::channel: {
                const auto chat_id = channel_id(e.channel);
                if (!channel_contact(chat_id)) break;  // left since
                Frame f{};
                f.sender = saved_.settings;
                mesh::meshtastic::assign_lossy(
                    f.text, reinterpret_cast<const std::uint8_t*>(e.text.chars.data()),
                    e.text.size());
                f.id = std::uint64_t{0x4d43u} << 48 | core_number(e.timestamp, f.text);
                if (chat_.receive(chat_id, f, now_) == Chat::Arrival::added)
                    arrived(Chime::channel);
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
                f.sender = saved_.settings;
                f.text = e.text;
                f.id = std::uint64_t{base::little32(e.from.data())} << 32 |
                       core_number(e.timestamp, f.text);
                chat_.reachable(id, now_);
                if (path_in_message(id, f.text)) break;
                keep_message(id, f);
                break;
            }
        }
    }
    // What tells one MeshCore message of a sender or channel from another: its
    // time and its words, since two can have the same second.
    static std::uint32_t core_number(std::uint32_t time, const MessageText& text) noexcept {
        const auto words =
            crc32(reinterpret_cast<const std::uint8_t*>(text.chars.data()), text.size());
        return words ^ time * 0x9e3779b1u;
    }

    // ---- MeshCore channels (hashtag v0.1.234, private v0.1.250) -------------------------
    // Names are saved in record "corechans" (records.hpp): "MCH" 1, then for
    // slots 1-4 a length byte and the name (with "#"); keys come from the names.
    void load_channels() noexcept {
        read_channels();
        chat_.keep_only([this](const DeviceId& id) {  // left on another device
            return !is_channel(id) || channel_contact(id) != nullptr;
        });
    }
    void read_channels() noexcept {
        chans_loaded_ = true;
        load_private();
        std::uint8_t b[records::channels_max];
        std::size_t n = sizeof b;
        if (!store_->load_blob(records::channels, b, n) || n < 4 || b[0] != 'M' || b[1] != 'C' ||
            b[2] != 'H' || b[3] != 1)
            return;
        std::size_t i = 4;
        for (std::size_t k = 0; k < records::hashtag_slots && i < n; ++k) {
            const std::size_t len = b[i++];
            if (len > name_max || i + len > n) return;
            if (len)
                set_hashtag(k + 1, std::string_view(reinterpret_cast<const char*>(b + i), len));
            i += len;
        }
    }
    void save_channels() noexcept {
        std::uint8_t b[records::channels_max];
        std::size_t i = 0;
        b[i++] = 'M';
        b[i++] = 'C';
        b[i++] = 'H';
        b[i++] = 1;
        for (std::size_t k = 0; k < records::hashtag_slots; ++k) {
            const auto& name = channels_[k].card.name;
            const auto len = name.size();
            b[i++] = static_cast<std::uint8_t>(len);
            std::memcpy(b + i, name.chars.data(), len);
            i += len;
        }
        save_blob(records::channels, b, i);
    }
    void load_private() noexcept {
        std::uint8_t b[records::channel_keys_max];
        std::size_t n = sizeof b;
        if (!store_->load_blob(records::channel_keys, b, n)) return;
        private_ = decode_private(b, n);
        for (std::size_t i = 0; i < private_.size(); ++i)
            show_private(i);
    }
    void save_private() noexcept {
        std::uint8_t b[records::channel_keys_max];
        save_blob(records::channel_keys, b, encode_private(private_, b));
    }
    // Puts private channel `i` in its slot, or takes it out, everywhere.
    void show_private(std::size_t i) noexcept {
        const auto slot = records::hashtag_slots + 1 + i;
        auto& c = channels_[slot - 1];
        c = Contact{};
        if (private_[i].used()) {
            c.card.id = channel_id(slot);
            c.card.name = private_[i].name;
            c.card.node = mesh::meshtastic::broadcast;
        }
        if (core_) core_->set_channel(slot, private_[i].channel());
    }
    const PrivateChannel& keys_of(std::size_t slot) const noexcept {
        return private_[slot - records::hashtag_slots - 1];
    }
    std::size_t private_count() const noexcept {
        std::size_t n = 0;
        for (const auto& c : private_)
            n += c.used();
        return n;
    }
    // The k-th private channel's slot (5..8).
    std::size_t private_at(std::size_t k) const noexcept {
        for (std::size_t i = 0; i < private_.size(); ++i)
            if (private_[i].used() && k-- == 0) return records::hashtag_slots + 1 + i;
        return 0;
    }
    // By its key: people may call it something else.
    bool in_channel(const PrivateChannel& c) const noexcept {
        const auto secret = c.channel().secret;
        if (secret == mesh::meshcore::public_channel().secret) return true;
        for (std::size_t i = 0; i < channels_.size(); ++i) {
            const auto& name = channels_[i].card.name;
            if (name.empty()) continue;
            const auto have = private_slot(i + 1) ? keys_of(i + 1).channel()
                                                  : mesh::meshcore::hashtag_channel(name.view());
            if (have.secret == secret) return true;
        }
        return false;
    }
    // Joins a channel someone shared, or one just made. False when all places
    // are taken (said on the current view).
    bool add_private(const PrivateChannel& c) noexcept {
        for (std::size_t i = 0; i < private_.size(); ++i) {
            if (private_[i].used()) continue;
            private_[i] = c;
            const auto id = channel_id(records::hashtag_slots + 1 + i);
            chat_.erase(id);
            forget_draft(id);
            show_private(i);
            save_private();
            return true;
        }
        note("Leave a private channel first (4 at most).");
        return false;
    }
    void join_private(const PrivateChannel& c) noexcept {
        // A topic shared as a link stays one: its name is its key.
        if (c.name.chars[0] == '#' &&
            mesh::meshcore::hashtag_channel(c.name.view()).secret == c.channel().secret) {
            join_topic(c.name.chars.data());
            return;
        }
        if (!add_private(c)) return;
        char text[64];
        if (use_meshcore())
            fit(text, sizeof text, "Joined %s. It is in your list.", c.name.chars.data());
        else
            fit(text, sizeof text, "Joined %s. Shown while LoRa uses MeshCore.",
                c.name.chars.data());
        note_copy(text, view_);
    }
    void make_channel() noexcept {
        PrivateChannel c{};
        c.name = channel_draft_;
        if (c.name.empty()) return note("Type a name for it first.");
        if (!link_->random(c.key.data(), c.key.size()))
            return note("Could not make a key. Turn Bluetooth on and try again.");
        if (!add_private(c)) return;
        channel_draft_ = {};
        for (std::size_t i = 0; i < private_.size(); ++i)
            if (private_[i].key == c.key) selected_ = channel_id(records::hashtag_slots + 1 + i);
        view_ = View::channel;
        channel_cursor_ = 0;
        channel_stage_ = ChannelStage::menu;
        note("Private channel made. Now let others in.");
    }
    // One private channel: show it as a code, or leave it.
    enum class ChannelStage : std::uint8_t { menu, code, leave };
    void channel_input(Key key) noexcept {
        const auto slot = channel_slot(selected_);
        if (!is_channel(selected_) || !private_slot(slot) || !keys_of(slot).used()) {
            view_ = View::channels;
            return;
        }
        if (channel_stage_ == ChannelStage::code) {
            if (key == Key::back || key == Key::select) channel_stage_ = ChannelStage::menu;
            return;
        }
        if (moved(key, channel_cursor_, 2)) return;
        if (key == Key::back) {
            if (channel_stage_ == ChannelStage::leave)
                channel_stage_ = ChannelStage::menu;
            else
                view_ = View::channels;
            return;
        }
        if (key != Key::select) return;
        if (channel_stage_ == ChannelStage::leave) {
            channel_stage_ = ChannelStage::menu;
            if (channel_cursor_ == 0) leave_private(slot);
            channel_cursor_ = 0;
        } else if (channel_cursor_ == 0) {
            char link[core_link::link_max];
            const auto n = channel_link(keys_of(slot), link, sizeof link);
            if (n && ui::qr::encode(std::string_view(link, n), join_code_))
                channel_stage_ = ChannelStage::code;
        } else {
            channel_stage_ = ChannelStage::leave;
            channel_cursor_ = 1;  // "Stay" first: the key cannot be brought back
        }
    }
    void leave_private(std::size_t slot) noexcept {
        char text[64];
        fit(text, sizeof text, "Left %s.", keys_of(slot).name.chars.data());
        chat_.erase(selected_);
        forget_draft(selected_);
        private_[slot - records::hashtag_slots - 1] = PrivateChannel{};
        show_private(slot - records::hashtag_slots - 1);
        save_private();
        view_ = View::channels;
        channels_cursor_ = 0;
        note_copy(text, View::channels);
    }
    void draw_channel(ui::Page& p) const noexcept {
        const auto slot = channel_slot(selected_);
        if (!is_channel(selected_) || !private_slot(slot)) return;
        char text[ui::line_bytes + 1];
        p.tone = tone_network;
        if (channel_stage_ == ChannelStage::code) {
            fit(text, sizeof text, "Scan to join   %s: back", keys_.back);
            title(p, ui::ic::lock, text);
            p.code = &join_code_;
            p.add(Role::text, "This code does not fit on the screen.");  // never in practice
            return;
        }
        if (channel_stage_ == ChannelStage::leave) {
            fit(text, sizeof text, "Leave %s?", keys_of(slot).name.chars.data());
            title(p, ui::ic::lock, text);
            ui::para(p, Role::text,
                     "Its messages and its key are deleted here. To come back you need a new "
                     "invitation.");
            choices(p, channel_cursor_,
                    {{ui::coral, ui::ic::cross, "Leave the channel"},
                     {ui::mint, ui::ic::check, "Stay"}});
        } else {
            title(p, ui::ic::lock, keys_of(slot).name.chars.data());
            choices(p, channel_cursor_,
                    {{ui::pink, ui::ic::plus, "Show as a QR code"},
                     {ui::coral, ui::ic::cross, "Leave the channel"}});
            p.gap();
            ui::para(p, Role::text,
                     "Scan the code with the MeshCore app, or open a contact and choose Invite to "
                     "my channel.");
            ui::para(p, Role::muted, "Whoever has the code can read everything on this channel.");
        }
        if (const auto* n = notice()) notice_lines(p, n);
        keys_hint(p, "choose");
    }
    // Which of the private channels a contact is invited to.
    void draw_channel_choice(ui::Page& p) const noexcept {
        ui::para(p, Role::text, "They get the key and can read everything on the channel.");
        const auto count = private_count();
        for (std::size_t k = 0; k <= count; ++k) {
            const bool focus = key_cursor_ == k;
            const auto at = k == count ? menu(p, focus, ui::coral, ui::ic::cross, "No")
                                       : menu(p, focus, ui::violet, ui::ic::lock,
                                              keys_of(private_at(k)).name.chars.data());
            if (focus) p.anchor = at;
        }
        p.add(Role::muted, "It goes to them alone, encrypted.");
        keys_hint(p, "choose");
    }
    // "#" or a lock in violet, then the name.
    void channel_row(char* out, std::size_t size, std::size_t slot) const noexcept {
        const auto* c = channel_contact(channel_id(slot));
        fit(out, size, "%c%c%c %s", ui::mk::avatar(ui::violet),
            private_slot(slot) ? ui::ic::lock : ui::ic::hash, ui::mk::end,
            c ? c->card.name.chars.data() : "");
    }
    // Joins (non-empty name with "#") or leaves (empty) the channel in `slot`.
    bool set_hashtag(std::size_t slot, std::string_view name) noexcept {
        if (slot == 0 || slot > records::hashtag_slots) return false;
        auto& c = channels_[slot - 1];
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
        return base::is_word(ch) || ch == '-' || ch == '_' || ch == '.';
    }
    void join_channel() noexcept {
        if (channel_draft_.empty()) {
            note("Type a channel name first.", View::channels);
            return;
        }
        if (join_topic(topic_draft().data())) channel_draft_ = {};
    }
    // The name being typed as a topic: small letters, as people use them, and
    // no spaces. A private channel is called what was typed.
    std::array<char, name_max + 2> topic_draft() const noexcept {
        std::array<char, name_max + 2> out{'#'};
        std::size_t n = 1;
        for (const char c : channel_draft_.view())
            if (c != ' ') out[n++] = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        return out;
    }
    // Joins the channel of that name ("#..."), and says so on the current view.
    bool join_topic(const char* name) noexcept {
        std::size_t slot = 0;
        for (std::size_t i = 0; i < records::hashtag_slots; ++i) {
            const auto& have = channels_[i].card.name;
            if (have.view() == std::string_view(name)) {
                note("Already joined.");
                return false;
            }
            if (!slot && have.empty()) slot = i + 1;
        }
        if (!slot) {
            note("Leave a channel first (4 at most).");
            return false;
        }
        chat_.erase(channel_id(slot));
        forget_draft(channel_id(slot));
        if (!set_hashtag(slot, name)) return false;
        save_channels();
        char text[64];
        fit(text, sizeof text, "Joined %s. It is in your list.", name);
        note_copy(text, view_);
        return true;
    }
    void channels_input(Key key, char c) noexcept {
        // Two ways to use the name being typed, then the channels.
        const auto rows = 2 + channel_count();
        if (channels_cursor_ >= rows) channels_cursor_ = rows - 1;
        switch (key) {
            case Key::up:
            case Key::down:
                move(channels_cursor_, rows, key == Key::down);
                return;
            case Key::back:
                view_ = View::network;
                return;
            case Key::erase:
                if (channels_cursor_ < 2 && !channel_draft_.empty()) {
                    auto t = channel_draft_.view();
                    channel_draft_.assign(t.substr(0, t.size() - 1));
                }
                return;
            case Key::character:
                // Typing always goes to the name of the new channel.
                if ((channel_char(c) || (c == ' ' && !channel_draft_.empty())) &&
                    channel_draft_.size() + 1 < name_max) {
                    char next[name_max + 1];
                    fit(next, sizeof next, "%s%c", channel_draft_.chars.data(), c);
                    channel_draft_.assign(next);
                    if (channels_cursor_ > 1) channels_cursor_ = 0;
                }
                return;
            case Key::select:
                if (channels_cursor_ == 0) {
                    join_channel();
                } else if (channels_cursor_ == 1) {
                    make_channel();
                } else if (const auto open = channel_at(channels_cursor_ - 2); private_slot(open)) {
                    selected_ = channel_id(open);
                    view_ = View::channel;
                    channel_cursor_ = 0;
                    channel_stage_ = ChannelStage::menu;
                } else {
                    const auto slot = open;
                    char text[64];
                    fit(text, sizeof text, "Left %s.", channels_[slot - 1].card.name.chars.data());
                    chat_.erase(channel_id(slot));
                    forget_draft(channel_id(slot));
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
            fit(words, sizeof words, "Join %s%s", topic_draft().data(),
                channels_cursor_ == 0 ? caret() : "");
            auto at = menu(p, channels_cursor_ == 0, ui::violet, ui::ic::plus, words);
            if (channels_cursor_ == 0) p.anchor = at;
            if (channels_cursor_ == 1)
                fit(words, sizeof words, "New private channel: %s%s", channel_draft_.chars.data(),
                    caret());
            else
                fit(words, sizeof words, "New private channel");
            at = menu(p, channels_cursor_ == 1, ui::mint, ui::ic::lock, words);
            if (channels_cursor_ == 1) p.anchor = at;
        }
        ui::addf(p, Role::muted, "  Public (always on)");
        for (std::size_t k = 0; k < channel_count(); ++k) {
            const auto slot = channel_at(k);
            const bool focus = channels_cursor_ == k + 2;
            char left[ui::line_bytes + 1];
            channel_row(left, sizeof left, slot);
            const auto at = row(p, focus, left,
                                !focus               ? ""
                                : private_slot(slot) ? "share, leave"
                                                     : "leave");
            if (focus) p.anchor = at;
        }
        if (const auto* text = notice())
            notice_lines(p, text);
        else
            p.add_footer(Role::muted, channels_cursor_ == 1
                                          ? "Only people you invite can read it"
                                          : "Anyone who knows a #name can read it");
        char text[64];
        fit(text, sizeof text, "Type a name  %s: %s  %s: back", keys_.select,
            channels_cursor_ == 0   ? "join"
            : channels_cursor_ == 1 ? "make"
                                    : "open",
            keys_.back);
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
            for (std::size_t k = i; k > 0 && out[k].at > out[k - 1].at; --k)
                std::swap(out[k], out[k - 1]);
        return n;
    }
    // A contact for someone first heard on Meshtastic.
    const Contact* mt_contact(std::uint32_t node) noexcept {
        if (const auto* c = saved_.book.find_node(node)) return c;
        Card card{};
        card.id = heard_id(node);
        card.model = Model::unknown;
        card.node = node;
        card.settings = saved_.settings;
        char id[10];
        mesh::meshtastic::node_id(node, id);
        if (const auto* nm = heard_name(node))
            card.name = *nm;
        else
            card.name.assign(id);
        if (saved_.book.put_remote(card) == ContactBook::Put::full) return nullptr;
        persist();
        return saved_.book.find_node(node);
    }
    void nearby_input(Key key) noexcept {
        std::array<Nearby, nearby_max> list{};
        const auto n = nearby(list);
        // Row 0 is "Announce me now"; people follow.
        if (moved(key, nearby_cursor_, n + 1)) return;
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
        if (s < 60)
            fit(out, size, "now");
        else if (s < 3600)
            fit(out, size, "%um", static_cast<unsigned>(s / 60));
        else if (s < 86400)
            fit(out, size, "%uh", static_cast<unsigned>(s / 3600));
        else
            fit(out, size, "%ud", static_cast<unsigned>(s / 86400));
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
            p.add(Role::muted, mc_running() ? "People appear when their device"
                                            : "People appear when their node");
            p.add(Role::muted, mc_running() ? "announces itself. Choose Announce"
                                            : "info arrives. Choose Announce");
            p.add(Role::muted, "me now so they can find you.");
        }
        for (std::size_t i = 0; i < n; ++i) {
            const bool focus = i + 1 == nearby_cursor_;
            char face[16], left[ui::line_bytes + 1], when[12], edge[24];
            avatar(face, sizeof face, list[i].name.chars.data());
            fit(left, sizeof left, "%s %s", face, list[i].name.chars.data());
            age(now_, list[i].at, when, sizeof when);
            if (list[i].contact)
                fit(edge, sizeof edge, "%c %s", ui::ic::check, when);
            else
                fit(edge, sizeof edge, "%s", when);
            const auto at = row(p, focus, left, edge);
            if (focus) p.anchor = at;
        }
        if (const auto* text = notice())
            notice_lines(p, text);
        else if (n)
            p.add_footer(Role::muted, mc_running() ? "MeshCore people you can message"
                                                   : "Meshtastic people you can message");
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
            case mesh::Node::Failure::no_ack:
                return Failure::out_of_range;
            case mesh::Node::Failure::busy:
                return Failure::busy;
            case mesh::Node::Failure::rejected:
            case mesh::Node::Failure::no_key:
                return Failure::rejected;
            default:
                return Failure::link_lost;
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
        n.assign(
            std::string_view(u.long_name.chars.data(), std::min(u.long_name.size(), name_max)));
        if (n.empty()) n.assign(u.short_name.chars.data());
        if (n.empty()) return;
        auto* slot = &heard_[0];
        for (auto& h : heard_) {
            if (h.node == node) {
                if (h.name != n) names_changed_ = true;
                h.name = n;
                h.at = now_;
                return;
            }
            // A free place, else that of the one not heard for the longest time.
            if (slot->node && (!h.node || h.at < slot->at)) slot = &h;
        }
        *slot = Heard{node, n, now_};
        names_changed_ = true;
    }
    // Kept across restarts (v0.1.249): a private message or a channel line from
    // someone heard yesterday shows a name at once. Written after a minute, then
    // every ten at most: at a busy place names come and go all the time.
    static constexpr std::uint64_t names_ms = 600'000;
    void restore_names() noexcept {
        std::uint8_t b[records::mesh_names_max];
        std::size_t n = sizeof b;
        if (!store_->load_blob(records::mesh_names, b, n) || n < 2 || b[0] != 1) return;
        std::size_t at = 2;
        for (unsigned i = 0; i < b[1] && at + 5 <= n; ++i) {
            const auto node = base::little32(b + at);
            const std::size_t len = b[at + 4];
            at += 5;
            if (!len || len > name_max || at + len > n || !printable(b + at, len)) return;
            Heard h{node, {}, 0};
            h.name.assign(std::string_view(reinterpret_cast<const char*>(b + at), len));
            at += len;
            if (!node || heard_name(node)) continue;
            for (auto& free : heard_)
                if (!free.node) {
                    free = h;
                    break;
                }
        }
    }
    void save_names() noexcept {
        std::uint8_t b[records::mesh_names_max];
        std::size_t n = 2;
        b[0] = 1;
        b[1] = 0;
        for (const auto& h : heard_) {
            if (!h.node || h.name.empty()) continue;
            base::put_little32(b + n, h.node);
            b[n + 4] = static_cast<std::uint8_t>(h.name.size());
            std::memcpy(b + n + 5, h.name.chars.data(), h.name.size());
            n += 5 + h.name.size();
            ++b[1];
        }
        save_blob(records::mesh_names, b, n);
        names_changed_ = false;
        names_saved_at_ = now_;
    }
    void lora_event(const mesh::Node::Event& e) noexcept {
        using K = mesh::Node::EventKind;
        switch (e.kind) {
            case K::delivered:
            case K::failed:
                lora_result(e.token, e.kind == K::delivered, e.proven, lora_failure(e.failure));
                break;
            case K::passed_on:
                lora_passed_on(e.token);
                break;
            case K::heard:
                if (const auto* c = saved_.book.find_node(e.from)) {
                    heard(c->card.id, Network::meshtastic);
                    follows_word(c->card.id);
                }
                break;
            case K::user: {
                remember_name(e.from, e.user);
                // A contact first known only by number gets their chosen name.
                if (const auto* c = saved_.book.find_node(e.from)) {
                    chat_.reachable(c->card.id, now_);  // what waits for them goes now
                    if (!c->paired() && c->card.name.chars[0] == '!' && heard_name(e.from)) {
                        Card card = c->card;
                        card.name = *heard_name(e.from);
                        saved_.book.put_remote(card);
                        persist();
                    }
                }
                break;
            }
            case K::text:
                lora_text(e);
                break;
            case K::traced:
                break;  // the view reads tracing()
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
            if (n)
                fit(sender, sizeof sender, "%s", n->chars.data());
            else
                mesh::meshtastic::node_id(e.from, sender);
            char line[text_max + 1];
            fit(line, sizeof line, "%s: %s", sender, e.text.chars.data());
            f.text.assign(line);
            if (chat_.receive(everyone_id(), f, now_) == Chat::Arrival::added)
                arrived(Chime::channel);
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
        if (path_in_message(id, f.text)) return;
        keep_message(id, f);
    }

    // ---- join tags -------------------------------------------------------------
    void stop_tag() noexcept {
        if (nfc_ && (tag_stage_ == TagStage::reading || tag_stage_ == TagStage::writing))
            nfc_->stop();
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
    void begin_make_tag(bool as_code) noexcept {
        view_ = View::tag;
        as_code_ = as_code;
        if (!saved_.settings.meshtastic.set()) {
            tag_fail("Choose your region first (My network).");
            return;
        }
        if (saved_.channel.public_key()) {
            include_key_ = false;
            share();
        } else {
            tag_stage_ = TagStage::key_choice;
            key_cursor_ = 1;  // "No" first: keys are shared only on purpose
        }
    }
    // The same link, by tag or on the screen.
    void share() noexcept {
        if (!as_code_) return write_tag();
        char url[200];
        const auto n = join_url(own_join(include_key_), url, sizeof url);
        if (!n || !ui::qr::encode(std::string_view(url, n), join_code_)) {
            tag_fail("Could not prepare the code.");
            return;
        }
        tag_stage_ = TagStage::code;
        code_is_me_ = false;
    }
    // This device as a contact for the MeshCore apps: they reach it without
    // hearing its announcement first. Nothing in the code is secret.
    void show_me() noexcept {
        char link[core_link::link_max];
        const auto n = contact_link(saved_.name, core_pub_, link, sizeof link);
        if (!n || !ui::qr::encode(std::string_view(link, n), join_code_)) return;
        view_ = View::tag;
        tag_stage_ = TagStage::code;
        code_is_me_ = true;
    }
    Join own_join(bool include_key) const noexcept {
        Join j{};
        j.meshtastic = saved_.settings.meshtastic;
        j.meshcore = saved_.settings.meshcore;
        j.channel = saved_.channel;
        j.key = saved_.channel.public_key() ? Join::Key::public_key
                : include_key               ? Join::Key::included
                                            : Join::Key::withheld;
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
                if (now_ - tag_since_ >= tag_ms)
                    tag_fail("No tag found. Hold it flat on the back.");
                return;
            case Nfc::Result::read: {
                nfc_->stop();
                const std::uint8_t* msg = nullptr;
                std::size_t len = 0;
                char url[300];
                std::optional<Join> j;
                if (type2_ndef(area.data(), size, msg, len) &&
                    ndef_first_uri(msg, len, url, sizeof url))
                    j = parse_join_url(url);
                if (!j) {
                    tag_fail("That is not a Meshable join tag.");
                    return;
                }
                offer(*j, false);
                ++codes_;  // lights the screen like a pairing code
                ring(Chime::paired);
                return;
            }
            case Nfc::Result::written:
                nfc_->stop();
                tag_stage_ = TagStage::written;
                return;
            case Nfc::Result::too_small:
                tag_fail("That tag is too small. Use NTAG215.");
                return;
            case Nfc::Result::locked:
                tag_fail("That tag is locked (read-only).");
                return;
            case Nfc::Result::unavailable:
                tag_fail("The NFC reader is not available.");
                return;
            case Nfc::Result::failed:
                tag_fail("The tag moved away. Try again.");
                return;
        }
    }
    // Another Meshtastic channel: what was said on the last one goes with it,
    // as when a MeshCore channel is left. It would stand under the new name,
    // and a private network's messages under the public one.
    void change_channel(const Channel& c) noexcept {
        if (saved_.channel.key != c.key || saved_.channel.key_size != c.key_size ||
            saved_.channel.name != c.name) {
            chat_.erase(everyone_id());
            forget_draft(everyone_id());
        }
        saved_.channel = c;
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
                change_channel(j.channel);
                network = true;
            }
            // A network with its own key is a Meshtastic one: LoRa has to run it.
            if (j.key == Join::Key::included && saved_.meshcore) {
                saved_.meshcore = false;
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
            one_person(card);
            const auto put = saved_.book.put_remote(card);
            if (put == ContactBook::Put::full)
                note("Contacts are full; contact not added.", View::list);
            contact = put == ContactBook::Put::added || put == ContactBook::Put::updated;
            if (contact)
                if (const auto idx = saved_.book.index_of(j.id)) {
                    selected_ = j.id;
                    cursor_ = first_person_row() + *idx;
                }
        }
        saved_.setup_done = true;
        persist();
        publish();
        tag_stage_ = TagStage::idle;
        view_ = View::list;
        if (j.key == Join::Key::withheld)
            note("Contact added. Their network key was not on the tag.", View::list);
        else if (network && contact)
            note("Joined. You can message them now.", View::list);
        else if (network)
            note("Joined the network.", View::list);
        else if (contact)
            note("Contact added.", View::list);
        else
            note("Nothing new on that tag.", View::list);
    }
    // The public channel's frequency slot: named for a private channel, which
    // would otherwise go where its name says, and left open for the public one.
    void public_slot(MeshtasticSettings& s) const noexcept {
        s.slot = 0;
        if (!saved_.channel.public_key()) s = on_slot(s, Channel{});
    }
    void make_private_network(bool tamper_protection) noexcept {
        mesh::meshtastic::Channel c{};
        c.aead = tamper_protection;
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
            if (k < mesh::meshtastic::channel_name_max && base::is_word(ch)) name[k++] = ch;
        c.name.assign(k ? name : "Meshable");
        change_channel(c);
        // Without a slot of its own the name would move the network to another
        // frequency. On the public one an invitation reaches people who are
        // still there, direct messages go on, and other nodes can pass it on.
        auto next = saved_.settings;
        public_slot(next.meshtastic);
        (void)apply_settings(next);
        persist();
        // The next step is inviting someone: to the list, on the first contact.
        view_ = View::list;
        const bool alone = !saved_.book.size();
        cursor_ = alone ? 0 : first_person_row();
        note(alone ? "Private network made. Pair with someone, then invite them."
                   : "Private network made. Open a contact to invite them.",
             View::list);
    }

    void tag_input(Key key, char c) noexcept {
        switch (tag_stage_) {
            case TagStage::offer:
                if (moved(key, key_cursor_, 2)) return;
                if ((key == Key::select && key_cursor_ == 0) ||
                    (key == Key::character && c == 'y')) {
                    apply_join(offer_);
                } else if (key == Key::select || key == Key::back ||
                           (key == Key::character && c == 'n')) {
                    tag_stage_ = TagStage::idle;
                    view_ = !offer_from_.empty() ? View::contact
                            : network_item()     ? View::network
                                                 : View::list;
                }
                return;
            case TagStage::key_choice:
                if (moved(key, key_cursor_, 2)) return;
                if (key == Key::character && (c == 'y' || c == 'n')) {
                    include_key_ = c == 'y';
                    share();
                } else if (key == Key::select) {
                    include_key_ = key_cursor_ == 0;
                    share();
                } else if (key == Key::back) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                }
                return;
            case TagStage::private_confirm:
                if (moved(key, key_cursor_, 3)) return;
                if ((key == Key::select && key_cursor_ < 2) ||
                    (key == Key::character && c == 'y')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;  // stays there if no key could be made
                    make_private_network(key_cursor_ == 1);
                } else if (key == Key::select || key == Key::back ||
                           (key == Key::character && c == 'n')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                }
                return;
            case TagStage::leave_confirm:
                if (moved(key, key_cursor_, 2)) return;
                if ((key == Key::select && key_cursor_ == 1) ||
                    (key == Key::character && c == 'y')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                    network_cursor_ = 0;
                    change_channel(Channel{});
                    auto next = saved_.settings;
                    next.meshtastic.slot = 0;
                    (void)apply_settings(next);
                    persist();
                    note("Back on the public channel.", View::network);
                } else if (key == Key::select || key == Key::back ||
                           (key == Key::character && c == 'n')) {
                    tag_stage_ = TagStage::idle;
                    view_ = View::network;
                }
                return;
            case TagStage::failed:
                if (key == Key::select) {
                    if (tag_message_ && std::strstr(tag_message_, "region"))
                        view_ = View::network;
                    else if (tag_bytes_)
                        write_tag();
                    else
                        begin_tag_read();
                    return;
                }
                break;
            default:
                break;
        }
        if (key == Key::back || (key == Key::select && (tag_stage_ == TagStage::written ||
                                                        tag_stage_ == TagStage::code))) {
            stop_tag();
            join_code_ = {};  // it may hold the network's key
            tag_stage_ = TagStage::idle;
            view_ = network_item() ? View::network : View::list;
        }
    }

    // ---- network ---------------------------------------------------------------
    enum class NetItem : std::uint8_t {
        join,
        make,
        code,
        private_net,
        public_net,
        protection,
        radio,
        lora,
        relay,
        nearby,
        channels,
        me
    };
    static constexpr std::size_t net_max = 11;
    // Whether devices like this one pass messages on in the network LoRa uses:
    // on Meshtastic all do, except on amateur bands (most of what they hear is
    // encrypted, which is not allowed there); on MeshCore only on the
    // frequencies for groups without a repeater.
    bool may_relay() const noexcept {
        if (use_meshcore()) return core_ && meshcore::without_repeaters(saved_.settings.meshcore);
        return lora_ && !licensed_region();
    }
    std::size_t net_items(std::array<NetItem, net_max>& out) const noexcept {
        std::size_t n = 0;
        if (nfc_) {
            out[n++] = NetItem::join;
            out[n++] = NetItem::make;
        }
        if (saved_.settings.meshtastic.set()) out[n++] = NetItem::code;
        // The Meshtastic channel means nothing while LoRa runs MeshCore.
        const bool mt = lora_ && !use_meshcore();
        if (mt && !saved_.channel.public_key()) {
            if (!licensed_region()) out[n++] = NetItem::protection;
            out[n++] = NetItem::public_net;
        } else if (mt && !licensed_region()) {
            out[n++] = NetItem::private_net;
        }
        out[n++] = NetItem::radio;
        if (lora_ || core_) out[n++] = NetItem::lora;
        if (may_relay()) out[n++] = NetItem::relay;
        // v0.1.233: start a chat with anyone heard, and be found sooner.
        if (lora_running()) out[n++] = NetItem::nearby;
        if (use_meshcore()) out[n++] = NetItem::channels;               // v0.1.234
        if (use_meshcore() && core_key_ready_) out[n++] = NetItem::me;  // v0.1.250
        return n;
    }
    void network_input(Key key) noexcept {
        std::array<NetItem, net_max> list{};
        const auto n = net_items(list);
        if (network_cursor_ >= n) network_cursor_ = n - 1;
        if (moved(key, network_cursor_, n)) return;
        if (key == Key::back) {
            view_ = View::list;
            return;
        }
        if (key != Key::select) return;
        switch (list[network_cursor_]) {
            case NetItem::join:
                tag_bytes_ = 0;
                begin_tag_read();
                break;
            case NetItem::make:
            case NetItem::code:
                begin_make_tag(list[network_cursor_] == NetItem::code);
                break;
            case NetItem::private_net:
                view_ = View::tag;
                tag_stage_ = TagStage::private_confirm;
                key_cursor_ = 0;
                break;
            case NetItem::public_net:
                view_ = View::tag;
                tag_stage_ = TagStage::leave_confirm;
                key_cursor_ = 0;  // "Stay" first: the key cannot be brought back
                break;
            case NetItem::protection:
                saved_.channel.aead = !saved_.channel.aead;
                persist();
                note("Invite everyone again: until they join, they and you cannot hear each other.",
                     View::network);
                break;
            case NetItem::radio:
                view_ = View::settings;
                setting_ = 0;
                break;
            case NetItem::lora:
                if (saved_.lora && radio_ == Radio::paused) {
                    radio_ = Radio::free;  // "Try LoRa again"
                    break;
                }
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
            case NetItem::me:
                show_me();
                break;
            case NetItem::relay:
                saved_.relay = !saved_.relay;
                persist();
                note(saved_.relay ? "Relaying: messages you hear go one hop further."
                                  : "Relaying off: only your own messages are sent.",
                     View::network);
                break;
        }
    }

    // ---- first-run setup -----------------------------------------------------
    void start_setup() noexcept {
        view_ = View::setup;
        setup_step_ = 0;
        // A name the device made up is offered, not something to delete first.
        name_draft_ = saved_.name == default_name() ? Name{} : saved_.name;
        region_cursor_ = 0;
        for (std::size_t i = 0; i < meshtastic::regions.size(); ++i)
            if (meshtastic::regions[i].code == saved_.settings.meshtastic.region)
                region_cursor_ = i + 1;
    }
    void finish_setup() noexcept {
        saved_.setup_done = true;
        persist();
        view_ = View::list;
    }
    void setup_input(Key key, char c) noexcept {
        switch (setup_step_) {
            case 0:
                if (key == Key::select)
                    setup_step_ = 1;
                else if (key == Key::back)
                    finish_setup();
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
                if (moved(key, region_cursor_, meshtastic::regions.size() + 1)) return;
                if (key == Key::select) {
                    auto next = saved_.settings;
                    if (region_cursor_ == 0) {
                        next.meshtastic = MeshtasticSettings{};
                    } else {
                        const auto& r = meshtastic::regions[region_cursor_ - 1];
                        if (!region_usable(r)) return;  // footer explains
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
                if (moved(key, setup_cursor_, n)) return;
                if (key == Key::back) {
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
            case 1:
                return "USA, Canada, Mexico";
            case 2:
                return "Europe 433 MHz";
            case 3:
                return "Europe 868 MHz";
            case 29:
                return "Europe 866 MHz";
            case 32:
                return "Europe 868 MHz narrow";
            case 4:
                return "China";
            case 5:
                return "Japan";
            case 6:
                return "Australia, NZ 915";
            case 22:
                return "Australia, NZ 433";
            case 9:
                return "Russia";
            case 7:
                return "South Korea";
            case 8:
                return "Taiwan";
            case 10:
                return "India";
            case 11:
                return "New Zealand 865";
            case 12:
                return "Thailand";
            case 14:
                return "Ukraine 433";
            case 16:
                return "Malaysia 433";
            case 17:
                return "Malaysia 919";
            case 18:
                return "Singapore";
            case 19:
                return "Philippines 433";
            case 20:
                return "Philippines 868";
            case 21:
                return "Philippines 915";
            case 23:
                return "Kazakhstan 433";
            case 24:
                return "Kazakhstan 863";
            case 25:
                return "Nepal";
            case 26:
                return "Brazil";
            case 13:
                return "Worldwide 2.4 GHz";
            case 27:
                return "Ham 2 m, ITU region 1";
            case 28:
                return "Ham 2 m, ITU region 2";
            case 33:
                return "Ham 2 m, ITU region 3";
            case 37:
                return "Ham 1.25 m, ITU reg 2";
            case 34:
                return "Ham 70 cm, ITU region 1";
            case 35:
                return "Ham 70 cm, ITU region 2";
            case 36:
                return "Ham 70 cm, ITU region 3";
            default:
                return "Unknown";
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
                    ui::addf(p, Role::text, "%s %c%c%c %s", one, ui::mk::ink_muted, ui::ic::chevron,
                             ui::mk::end, two);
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
                fit(text, sizeof text, "> %s%s", name_draft_.chars.data(), caret());
                p.add(Role::edit, text);
                if (name_draft_.empty() && !saved_.name.empty())
                    ui::addf(p, Role::muted, "Or stay %s.", saved_.name.chars.data());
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
                        at = ui::addf(p, focus ? Role::focus : Role::text,
                                      "%c Not now (Bluetooth only)", mark);
                    } else {
                        const auto& r = meshtastic::regions[i - 1];
                        at = ui::addf(p, focus ? Role::focus : Role::text, "%c %s (%s)", mark,
                                      region_place(r.code), r.name);
                    }
                    if (focus) p.anchor = at;
                }
                if (region_cursor_ > 0 && !region_usable(meshtastic::regions[region_cursor_ - 1]))
                    p.add_footer(Role::warn, "This device's radio has no such band.");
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
                    ui::para(p, Role::text,
                             "Region saved. This device sends over Bluetooth; LoRa comes in a "
                             "later version.");
                } else if (saved_.settings.meshtastic.set()) {
                    fit(text, sizeof text, "You are on the public channel %s.", channel_label());
                    ui::para(p, Role::text, text);
                    ui::para(p, Role::muted, "Anyone nearby on Meshtastic can read it.");
                } else {
                    p.add(Role::text, "Bluetooth only for now. Set a region");
                    p.add(Role::text, "later in My network to use LoRa.");
                }
                const char* labels[3] = {"Start",
                                         nfc_ ? "Join with an NFC tag" : "Pair a nearby device",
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

    // A row that is on or off, with its state as a chip at the edge.
    static std::size_t switch_row(ui::Page& p, bool focus, char icon, const char* label,
                                  bool on) noexcept {
        char words[ui::line_bytes + 1], state[16], ic[4], edge[20];
        chip(state, sizeof state, on ? ui::mk::ok : ui::mk::key, 0, on ? "ON" : "OFF");
        tinted(ic, sizeof ic, ui::violet, icon);
        fit(words, sizeof words, "%s %s", ic, label);
        // One more clear column: the scroll cue shares this row's edge.
        fit(edge, sizeof edge, "%s ", state);
        return row(p, focus, words, edge);
    }
    // What this device does for others, so that it can be seen working.
    void draw_relaying(ui::Page& p) const noexcept {
        if (!lora_running()) return;
        if (!may_relay()) {
            if (use_meshcore()) p.add(Role::muted, "Repeaters pass messages on here.");
            return;
        }
        if (!saved_.relay) return;
        if (battery_low_) {
            p.add(Role::warn, "Battery low: relaying rests.");
            return;
        }
        const auto n = mc_running() ? core_->stats().relayed : lora_->stats().relayed;
        ui::addf(p, Role::text, "Passed on for others: %u", static_cast<unsigned>(n));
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
                case NetItem::join:
                    at = menu(p, focus, ui::pink, ui::ic::nfc, "Join with an NFC tag");
                    break;
                case NetItem::make:
                    at = menu(p, focus, ui::pink, ui::ic::plus, "Make a tag to invite people");
                    break;
                case NetItem::code:
                    at = menu(p, focus, ui::pink, ui::ic::plus, "Show a code to invite people");
                    break;
                case NetItem::private_net:
                    at = menu(p, focus, ui::violet, ui::ic::lock, "Start a private network");
                    break;
                case NetItem::public_net:
                    at = menu(p, focus, ui::violet, ui::ic::globe, "Go back to the public channel");
                    break;
                case NetItem::protection:
                    at = switch_row(p, focus, ui::ic::lock, "Tamper protection",
                                    saved_.channel.aead);
                    break;
                case NetItem::radio:
                    at = menu(p, focus, ui::amber, ui::ic::gear, "Region and radio settings");
                    break;
                case NetItem::lora:
                    at = menu(p, focus, ui::violet, ui::ic::power,
                              !saved_.lora              ? "Turn LoRa on"
                              : radio_ == Radio::paused ? "Try LoRa again"
                                                        : "Turn LoRa off");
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
                    fit(count, sizeof count, "%u", static_cast<unsigned>(channel_count() + 1));
                    at = row(p, focus, words, count);
                    break;
                }
                case NetItem::me:
                    at = menu(p, focus, ui::sky, ui::ic::person, "My MeshCore contact as QR code");
                    break;
                case NetItem::relay:
                    at = switch_row(p, focus, ui::ic::link, "Help relay messages", saved_.relay);
                    break;
            }
            if (focus) p.anchor = at;
        }
        p.gap();
        if (const auto* text = notice()) notice_lines(p, text);
        {
            char kind[24], line[ui::line_bytes + 1];
            const bool open = !private_channel();
            chip(kind, sizeof kind, open ? ui::mk::info : ui::mk::tone,
                 open ? ui::ic::globe : ui::ic::lock,
                 open                  ? "public"
                 : saved_.channel.aead ? "protected"
                                       : "private");
            fit(line, sizeof line, "Channel: %s %s", channel_label(), kind);
            p.add(Role::strong, line);
        }
        char settings[40];
        const bool core = use_meshcore();
        if (core)
            describe(saved_.settings.meshcore, settings, sizeof settings);
        else
            describe(saved_.settings.meshtastic, settings, sizeof settings);
        ui::addf(p, Role::text, "%s: %s", core ? "MeshCore" : "Radio", settings);
        if (lora_ || core_) {
            char lo[16];
            lora_badge(lo, sizeof lo);
            if (lora_running()) {
                char f[16];
                mhz((mc_running() ? core_->params() : lora_->params()).frequency_hz / 1000, f,
                    sizeof f);
                ui::addf(p, Role::text, "%s at %s MHz", lo, f);
            } else {
                const bool failed = lora_state() == Lora::failed;
                ui::addf(p, failed ? Role::warn : Role::muted, "%s", lo);
                if (failed)
                    ui::para(p, Role::text,
                             (core ? core_starts_ : lora_starts_).hopeless()
                                 ? "LoRa does not start. Check region and preset. It is tried "
                                   "again every 10 minutes."
                                 : "LoRa did not start or has stopped. It is tried again by "
                                   "itself.");
            }
            draw_relaying(p);
            if (core && core_key_ready_) {
                ui::addf(p, Role::muted, "Your MeshCore ID: %02X%02X%02X%02X", core_pub_[0],
                         core_pub_[1], core_pub_[2], core_pub_[3]);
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
        const bool invited = !offer_from_.empty();
        p.tone = tone_tag;
        title(p, invited ? ui::ic::lock : ui::ic::nfc,
              invited ? "Join their network?" : "Join from tag?");
        if (j.has_contact || invited)
            ui::addf(p, Role::strong, "From %s",
                     invited ? offer_from_.chars.data() : j.name.chars.data());
        if (j.has_network()) {
            char settings[40];
            describe(j.meshtastic, settings, sizeof settings);
            ui::addf(p, Role::text, "Network: %s",
                     mesh::meshtastic::effective_name(j.channel, j.meshtastic.preset));
            ui::addf(p, Role::text, "Radio: %s", settings);
            if (j.key == Join::Key::public_key)
                p.add(Role::muted, "Public channel: anyone can read it.");
            else if (j.key == Join::Key::included)
                p.add(Role::muted, j.channel.aead ? "Private, with tamper protection."
                                                  : "Private network key included.");
            else
                p.add(Role::warn, "Private key not on this tag.");
        }
        if (j.has_contact) p.add(Role::text, "Adds them to your contacts.");
        // What to know before saying yes stands right above the choice.
        if (j.has_network()) {
            if (const auto* r = meshtastic::region(j.meshtastic.region)) {
                char lo[12], hi[12];
                mhz(r->lower_khz, lo, sizeof lo);
                mhz(r->upper_khz, hi, sizeof hi);
                if (r->licensed) p.add(Role::warn, "Needs an amateur radio license.");
                if (j.meshtastic != saved_.settings.meshtastic)
                    ui::addf(p, Role::strong, "Uses %s-%s MHz. Only if legal here.", lo, hi);
            }
            if (j.key == Join::Key::included && use_meshcore())
                p.add(Role::strong, "LoRa changes to Meshtastic for this.");
            if (j.key != Join::Key::withheld && j.channel != saved_.channel &&
                !saved_.channel.public_key())
                ui::addf(p, Role::warn, "You leave %s; its key is deleted.",
                         saved_.channel.name.chars.data());
        }
        answers(p, {{ui::mint, ui::ic::check, "Join"}, {ui::coral, ui::ic::cross, "Not now"}});
        // Both choices stay in view while the first one is highlighted.
        if (key_cursor_ == 0) p.scroll = 1;
        keys_hint(p, "choose");
    }

    void draw_tag(ui::Page& p) const noexcept {
        char text[64];
        const bool network =
            tag_stage_ == TagStage::private_confirm || tag_stage_ == TagStage::leave_confirm;
        p.tone = network ? tone_network : tone_tag;
        switch (tag_stage_) {
            case TagStage::offer:
                draw_offer(p);
                return;
            case TagStage::reading:
                title(p, ui::ic::nfc, "Join with a tag");
                p.add(Role::strong, "Hold the tag flat against the back");
                p.add(Role::strong, "of the Pager, near the middle.");
                p.gap();
                ui::addf(p, Role::text, "%c Looking for a tag...", ui::ic::clock);
                break;
            case TagStage::key_choice: {
                title(p, ui::ic::key,
                      as_code_ ? "Put your network key in the code?"
                               : "Put your network key on the tag?");
                p.add(Role::text, as_code_ ? "Yes: anyone who scans it can join"
                                           : "Yes: anyone holding the tag can join");
                p.add(Role::text, "and read your private network.");
                p.add(Role::text, "No: it shares your contact and radio");
                p.add(Role::text, "band, but not your private messages.");
                answers(p, {{ui::amber, ui::ic::key, "Yes, include the key"},
                            {ui::pink, ui::ic::person, "No, contact and band only"}});
                keys_hint(p, "choose");
                return;
            }
            case TagStage::code:
                fit(text, sizeof text, "Scan to %s   %s: back", code_is_me_ ? "add me" : "join",
                    keys_.back);
                title(p, include_key_ && !code_is_me_ ? ui::ic::key : ui::ic::person, text);
                p.code = &join_code_;
                p.add(Role::text, "This code does not fit on the screen.");  // never in practice
                return;
            case TagStage::writing:
                title(p, ui::ic::nfc, "Make a tag");
                p.add(Role::strong, "Hold a blank NTAG tag flat against");
                p.add(Role::strong, "the back of the Pager.");
                p.gap();
                ui::addf(p, Role::text, "%c %s", ui::ic::clock,
                         include_key_ ? "Writing network, key and contact..."
                                      : "Writing network and contact...");
                p.add(Role::muted, "The tag's old content is replaced.");
                break;
            case TagStage::written:
                title(p, ui::ic::check, "Tag ready");
                p.add(Role::strong, "Anyone can tap it with a phone or a");
                p.add(Role::strong, "Pager to join and contact you.");
                if (include_key_)
                    ui::addf(p, Role::warn, "%c Holds your private key: keep it safe.",
                             ui::ic::key);
                keys_hint(p, "done");
                return;
            case TagStage::failed:
                title(p, ui::ic::alert, "Tag");
                warn_lines(p, tag_message_ ? tag_message_ : "That did not work.");
                keys_hint(p, "try again");
                return;
            case TagStage::private_confirm:
                title(p, ui::ic::lock, "Start a private network?");
                p.add(Role::text, "Only people you invite can read it.");
                p.add(Role::muted, "You leave the public channel.");
                answers(p, {{ui::violet, ui::ic::lock, "Yes, for all Meshtastic devices"},
                            {ui::violet, ui::ic::key, "Yes, with tamper protection"},
                            {ui::coral, ui::ic::cross, "No, stay public"}});
                if (key_cursor_ == 1) {
                    p.add_footer(Role::muted, "Altered or faked messages are refused.");
                    p.add_footer(Role::muted, "Needs Meshtastic 2.8.1 or newer.");
                }
                keys_hint(p, "choose");
                return;
            case TagStage::leave_confirm:
                fit(text, sizeof text, "Leave %s?", channel_label());
                title(p, ui::ic::globe, text);
                p.add(Role::text, "Its key is deleted from this device.");
                p.add(Role::text, "Without a new invitation you cannot");
                p.add(Role::text, "come back.");
                answers(p, {{ui::violet, ui::ic::lock, "Stay"},
                            {ui::coral, ui::ic::globe, "Leave, use the public channel"}});
                keys_hint(p, "choose");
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
    bool ask_unreadable_{}, start_over_{};
    unsigned radios_{};
    std::uint32_t radio_changes_{};
    bool begun_{}, active_{}, extra_requested_{}, store_ok_{true}, from_pairing_{}, initiated_{},
        full_{};
    const char* extra_{};
    Capitals capitals_{};
    KeyLight key_light_{};
    Sound sound_{};
    Toggle vibration_{};
    std::uint8_t volume_{}, chimes_{};
    bool key_light_requested_{}, sound_requested_{}, vibration_requested_{};
    std::size_t rows_{13};
    int text_scroll_{};
    View scroll_view_{View::list};
    Stage scroll_stage_{Stage::idle};
    mutable ui::Page scratch_{};  // one owner task; keeps pages off device stacks
    Power power_{Power::off};
    Address self_{};
    View view_{View::list};
    NewRows news_{};
    bool chat_straight_{};  // opened from the line about a new message: back to the list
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
    DeviceId draft_peer_{};
    Draft other_draft_{};
    std::uint32_t in_flight_{};
    std::uint64_t in_flight_since_{};
    const char* notice_{};
    View notice_view_{View::list};
    std::uint64_t notice_until_{}, now_{};
    std::uint32_t arrivals_{}, codes_{};
    // Radios, tags and setup.
    mesh::Node* lora_{};
    Nfc* nfc_{};
    bool setup_enabled_{}, include_key_{}, as_code_{}, code_is_me_{};
    ui::qr::Code join_code_{};
    mesh::NodeConfig lora_applied_{};
    std::array<Pending, 8> pending_{};
    std::array<Heard, records::heard_names> heard_{};
    bool names_changed_{};
    std::uint64_t names_saved_at_{};
    Contact everyone_{};
    TagStage tag_stage_{TagStage::idle};
    const char* tag_message_{};
    std::uint64_t tag_since_{};
    std::size_t tag_bytes_{}, key_cursor_{}, network_cursor_{}, setup_step_{}, setup_cursor_{},
        region_cursor_{};
    Join offer_{};
    Name offer_from_{};  // who sent it, for an invitation; empty for a tag
    Name name_draft_{};
    bool identity_radio_tried_{};
    // Meshtastic private key (v0.1.222); never shown, never in the record.
    mesh::x25519::Key mesh_key_{};
    bool mesh_key_ready_{}, key_load_tried_{}, key_radio_tried_{}, key_radio_on_{},
        peers_restored_{};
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
    bool core_key_ready_{}, core_restored_{};
    RadioStarts lora_starts_{}, core_starts_{};
    std::uint32_t core_epoch_{}, places_epoch_{};
    std::uint64_t core_saved_at_{}, places_saved_at_{};
    std::array<std::uint8_t, records::core_peers_max> core_buf_{};
    std::array<char, 64> note_text_{};
    // Hashtag channels (v0.1.234).
    std::array<Contact, core_channels> channels_{};
    Name channel_draft_{};
    std::size_t channels_cursor_{}, channel_cursor_{};
    ChannelStage channel_stage_{ChannelStage::menu};
    PrivateChannels private_{};  // their names and keys; shown through channels_
    bool chans_loaded_{};
    // People nearby and announcing (v0.1.233).
    std::size_t nearby_cursor_{};
    bool announced_{};
    std::uint64_t announced_at_{};
    bool way_wanted_{};  // ask once the node allows it (v0.1.250)
    // Start-up (v0.1.245).
    enum class Radio : std::uint8_t { free, held, paused };
    Radio radio_{Radio::free};
    bool battery_low_{};
    const char* start_note_{};
    // SD-card identities (v0.1.236).
    Identity where_{Identity::device};
    bool switched_{};
    std::uint32_t wakes_{};
    // Conversations on the card (v0.1.252).
    bool chats_loaded_{}, clear_all_{};
    std::uint32_t kept_epoch_{}, kept_erasures_{};
    // The time (v0.1.253).
    clocks::Clock* clock_{};
    TimePages time_pages_{};
    // The device check (v0.1.254).
    checks::Report* checks_{};
    CheckPages check_pages_{};
    // Switching off (v0.1.267).
    OffPage off_page_{};
    View off_from_{};
    bool off_offered_{}, dark_requested_{}, left_{};
    PlaceData places_{};
    Trackers trackers_{};
    Lent lent_{};
    DeviceId lent_leaves_{};  // who is still to hear that it is over
    HelpCall help_{};
    PathQuestion asking_{};
    PlacePages place_pages_{};
    std::uint64_t way_seen_{};
    bool places_on_{};
    // Maps on their way (v0.1.258).
    Store* device_store_{};
    mutable HomeWifi home_{};
    mutable bool home_known_{};
    std::uint32_t invite_{};  // the message that tells about a map, while it goes out
    std::uint64_t invited_at_{}, taken_until_{};
    bool bluetooth_waits_{}, lanes_on_{}, shelf_new_{};
    map::Mover::Stage passing_stage_{};
    map::Shelf shelf_work_{};
    std::uint32_t check_node_{};
    bool check_asked_{}, check_tag_{}, save_failed_{};
    std::optional<Battery> battery_{};
};

}  // namespace meshable::contacts
