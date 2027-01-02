#pragma once
// Simulated Bluetooth air and record store for contacts host tests.
// Models what the NimBLE adapter promises: pairing only between devices in
// pairing mode, a numeric code on both sides, bonds on both sides after both
// confirm, and messages accepted only from bonded, trusted, in-range peers.
#include "lanes_sim.hpp"
#include "meshable/contacts/app.hpp"
#include <optional>
#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <deque>
#include <vector>

namespace sim {
using namespace meshable::contacts;

struct Air;

class FakeLink final : public Link {
public:
    FakeLink(Air& air, std::uint8_t last_byte) noexcept : air_(air) {
        address.type = 0;
        address.bytes = {last_byte, 0x3f, 0x11, 0x22, 0x33, 0x44};
        random_state ^= std::uint64_t{last_byte} * 0x100000001b3ull;
    }
    // Test controls.
    Address address{};
    bool fail_start = false, refuse_commands = false, in_range = true;
    bool seeded = true;  // random numbers without the radio, as since v0.1.247
    std::uint64_t random_state = 0x9e3779b97f4a7c15ull;
    // Observable state.
    bool on = false, pairing = false, published = false;
    Card card{};
    std::vector<Address> trusted, bonds;
    std::vector<std::pair<Address, bool>> confirms;
    unsigned starts = 0, stops = 0, sends = 0, forgets = 0;
    std::deque<Event> events;

    bool start() noexcept override;
    void stop() noexcept override {
        ++stops;
        on = pairing = false;
    }
    bool publish(const Card& self) noexcept override {
        card = self;
        published = true;
        return true;
    }
    bool trust(const Address* peers, std::size_t count) noexcept override {
        trusted.assign(peers, peers + count);
        return true;
    }
    bool discover(bool enable) noexcept override;
    bool pair(const Address& peer) noexcept override;
    bool confirm(const Address& peer, bool accept) noexcept override;
    bool send(const Address& peer, const Frame& frame, std::uint32_t token) noexcept override;
    bool forget(const Address& peer) noexcept override {
        ++forgets;
        for (auto it = bonds.begin(); it != bonds.end(); ++it)
            if (*it == peer) {
                bonds.erase(it);
                break;
            }
        return true;
    }
    bool poll(Event& out) noexcept override {
        if (events.empty()) return false;
        out = events.front();
        events.pop_front();
        return true;
    }
    bool random(std::uint8_t* out, std::size_t size) noexcept override {
        if (!on && !seeded) return false;
        for (std::size_t i = 0; i < size; ++i) {
            random_state ^= random_state << 13;
            random_state ^= random_state >> 7;
            random_state ^= random_state << 17;
            out[i] = static_cast<std::uint8_t>(random_state);
        }
        return true;
    }

    // As far as the test says, while somebody asks (v0.1.265).
    int dbm{};
    unsigned listened{};
    int nearness(const Address&) noexcept override {
        ++listened;
        return on ? dbm : 0;
    }

    bool trusts(const Address& a) const {
        for (const auto& t : trusted)
            if (t == a) return true;
        return false;
    }
    bool bonded(const Address& a) const {
        for (const auto& b : bonds)
            if (b == a) return true;
        return false;
    }
    void push(Event e) { events.push_back(e); }

    // Streams for maps (v0.1.258): `streams` is the air both sides share.
    LaneAir* streams{};
    std::optional<Giver> gives;
    std::optional<Getter> gets;
    unsigned lanes_ended = 0;
    bool has_lanes() const noexcept override { return streams != nullptr; }
    meshable::map::Lanes* lanes(const Address& peer, bool give) noexcept override {
        if (!on || !streams || !bonded(peer)) return nullptr;
        if (give) return &gives.emplace(*streams);
        return &gets.emplace(*streams);
    }
    void end_lanes() noexcept override { ++lanes_ended; }

private:
    Air& air_;
};

struct Session {
    FakeLink* a{};
    FakeLink* b{};
    bool a_ok{}, b_ok{}, active{};
};

struct Air {
    std::vector<FakeLink*> links;
    Session session{};
    std::uint32_t next_code = 482913;

    FakeLink* find(const Address& a) {
        for (auto* l : links)
            if (l->address == a) return l;
        return nullptr;
    }
    static Event found_event(const FakeLink& from) {
        Event e{};
        e.kind = EventKind::found;
        e.peer = from.address;
        e.name = from.card.name;
        return e;
    }
    void visible_changed(FakeLink& link) {
        if (!link.pairing) return;
        for (auto* other : links)
            if (other != &link && other->on && other->pairing && other->in_range && link.in_range) {
                link.push(found_event(*other));
                other->push(found_event(link));
            }
    }
    void end(Failure why) {
        if (!session.active) return;
        Event e{};
        e.kind = EventKind::pair_failed;
        e.failure = why;
        e.peer = session.b->address;
        session.a->push(e);
        e.peer = session.a->address;
        session.b->push(e);
        session = Session{};
    }
};

inline bool FakeLink::start() noexcept {
    ++starts;
    if (fail_start) {
        Event e{};
        e.kind = EventKind::start_failed;
        push(e);
        return true;
    }
    on = true;
    Event e{};
    e.kind = EventKind::started;
    e.peer = address;
    push(e);
    return true;
}

inline bool FakeLink::discover(bool enable) noexcept {
    if (!on || (enable && !published)) return false;
    pairing = enable;
    if (enable) air_.visible_changed(*this);
    return true;
}

inline bool FakeLink::pair(const Address& peer) noexcept {
    if (!on || refuse_commands) return false;
    auto* other = air_.find(peer);
    if (!other || !other->on || !other->pairing || !other->in_range || !in_range) {
        Event e{};
        e.kind = EventKind::pair_failed;
        e.peer = peer;
        e.failure = Failure::out_of_range;
        push(e);
        return true;
    }
    if (air_.session.active) return true;  // already connected to that peer
    air_.session = Session{this, other, false, false, true};
    Event e{};
    e.kind = EventKind::code;
    e.value = air_.next_code;
    e.peer = other->address;
    push(e);
    e.peer = address;
    other->push(e);
    return true;
}

inline bool FakeLink::confirm(const Address& peer, bool accept) noexcept {
    confirms.emplace_back(peer, accept);
    auto& s = air_.session;
    if (!s.active || (s.a != this && s.b != this)) return true;
    if (!accept) {
        air_.end(Failure::rejected);
        return true;
    }
    (s.a == this ? s.a_ok : s.b_ok) = true;
    if (s.a_ok && s.b_ok) {
        s.a->bonds.push_back(s.b->address);
        s.b->bonds.push_back(s.a->address);
        Event e{};
        e.kind = EventKind::paired;
        e.peer = s.b->address;
        e.card = s.b->card;
        s.a->push(e);
        e.peer = s.a->address;
        e.card = s.a->card;
        s.b->push(e);
        s = Session{};
    }
    return true;
}

inline bool FakeLink::send(const Address& peer, const Frame& frame, std::uint32_t token) noexcept {
    if (!on || refuse_commands) return false;
    ++sends;
    Event result{};
    result.value = token;
    auto* other = air_.find(peer);
    if (!other || !other->on || !other->in_range || !in_range) {
        result.kind = EventKind::not_delivered;
        result.failure = Failure::out_of_range;
    } else if (!bonded(peer) || !other->bonded(address)) {
        result.kind = EventKind::not_delivered;
        result.failure = Failure::security;
    } else if (!other->trusts(address)) {
        result.kind = EventKind::not_delivered;
        result.failure = Failure::rejected;
    } else {
        // Round trip through the real codec, as the adapter does.
        std::uint8_t wire[frame_max];
        const auto n = encode(frame, wire, sizeof wire);
        const auto decoded = n ? decode_frame(wire, n) : std::nullopt;
        if (!decoded) {
            result.kind = EventKind::not_delivered;
            result.failure = Failure::invalid;
        } else {
            Event in{};
            in.kind = EventKind::received;
            in.peer = address;
            in.frame = *decoded;
            other->push(in);
            result.kind = EventKind::delivered;
        }
    }
    push(result);
    return true;
}

class MemoryStore final : public Store {
public:
    std::vector<std::uint8_t> bytes;
    bool fail_save = false, fail_load = false;
    unsigned saves = 0, others = 0;  // others: keys and learned records
    std::map<std::string, std::vector<std::uint8_t>> blobs;
    std::array<std::uint8_t, 32> secret{};
    bool kept = false;  // `secret` was saved
    // Seems to be an SD card, for pictures; kept_card.hpp has a real one.
    bool looks_like_a_card = false;
    Identity identity() const noexcept override {
        return looks_like_a_card ? Identity::card : Identity::device;
    }
    bool keeps_chats() const noexcept override { return looks_like_a_card; }
    StoreRead load(Saved& out) noexcept override {
        if (fail_load) return StoreRead::error;
        if (bytes.empty()) return StoreRead::empty;
        return store_read(decode(bytes.data(), bytes.size(), out));
    }
    bool start_over() noexcept override {
        if (fail_save) return false;
        bytes.clear();
        blobs.clear();
        kept = false;
        return true;
    }
    bool load_secret(std::array<std::uint8_t, 32>& out) noexcept override {
        out = secret;
        return kept;
    }
    bool save_secret(const std::array<std::uint8_t, 32>& in) noexcept override {
        ++others;
        secret = in;
        return kept = true;
    }
    bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept override {
        const auto at = blobs.find(name);
        if (at == blobs.end() || at->second.size() > size) return false;
        size = at->second.size();
        std::copy(at->second.begin(), at->second.end(), out);
        return true;
    }
    bool save_blob(const char* name, const std::uint8_t* d, std::size_t n) noexcept override {
        ++others;
        blobs[name].assign(d, d + n);
        return true;
    }
    bool save(const Saved& state) noexcept override {
        if (fail_save) return false;
        std::uint8_t buffer[saved_max];
        const auto n = encode(state, buffer, sizeof buffer);
        if (!n) return false;
        bytes.assign(buffer, buffer + n);
        ++saves;
        return true;
    }
};

// The record as a later firmware with another format would leave it: whole,
// but nothing this version can read.
inline std::vector<std::uint8_t> from_a_newer_version(std::vector<std::uint8_t> record) {
    record[3] = 3;
    const auto crc = crc32(record.data(), record.size() - 4);
    for (unsigned i = 0; i < 4; ++i)
        record[record.size() - 4 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    return record;
}

// What a person does with a device: press keys, type, read the screen and
// choose the row that says something. D has the_app(), now and tick().
template <class D>
struct Hands {
    void key(Key k, char c = 0) {
        self().the_app().input(k, c, self().now);
        self().the_app().service(self().now);
    }
    void type(const char* text) {
        for (; *text; ++text)
            key(Key::character, *text);
    }
    App::Rows screen() const {
        App::Rows rows{};
        self().the_app().draw(rows);
        return rows;
    }
    bool shows(const char* needle) const {
        for (const auto& row : screen())
            if (std::strstr(row.data(), needle)) return true;
        return false;
    }
    // A row that reads `text` and also carries `icon` (state shown by icon,
    // such as a delivered message's check marks) and, if given, `ink`.
    bool shows_with(const char* text, char icon, char ink = 0) const {
        meshable::ui::Screen s{};
        self().the_app().draw(s);
        for (std::size_t r = 0; r < s.count; ++r) {
            char plain[meshable::ui::line_bytes + 1];
            const char* row = s.rows[r].text.data();
            meshable::ui::plain(row, plain, sizeof plain);
            if (std::strstr(plain, text) && std::strchr(row, icon) &&
                (!ink || std::strchr(row, ink)))
                return true;
        }
        return false;
    }
    // Moves the list cursor to the row containing `label` and selects it.
    bool choose(const char* label) {
        for (int i = 0; i < 40; ++i)
            key(Key::up);
        for (int i = 0; i < 40; ++i) {
            const auto rows = screen();
            for (const auto& row : rows)
                if (row[0] == '>' && std::strstr(row.data(), label) && !other_news(row, label)) {
                    key(Key::select);
                    return true;
                }
            key(Key::down);
        }
        return false;
    }

private:
    // The lines about what is new have a contact's name, too (v0.1.268). Who wants one
    // of them says "New".
    template <class Row>
    static bool other_news(const Row& row, const char* label) {
        return std::strstr(row.data(), "New ") && std::strchr(row.data(), ':') &&
               !std::strstr(label, "New ");
    }
    D& self() { return static_cast<D&>(*this); }
    const D& self() const { return static_cast<const D&>(*this); }
};

// One simulated device: link, store and app.
struct Device : Hands<Device> {
    FakeLink link;
    MemoryStore store;
    App app;
    std::uint64_t now = 1000;
    Device(Air& air, std::uint8_t last, Model model, KeyLabels keys = pager_keys)
        : link(air, last), app(link, store, model, Version{0, 1, 213}, keys) {
        air.links.push_back(&link);
    }
    App& the_app() { return app; }
    const App& the_app() const { return app; }
    void tick(std::uint64_t ms = 10) {
        now += ms;
        app.service(now);
    }
};

}  // namespace sim
