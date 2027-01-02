// What reads bytes from the air, a tag, a link, a card or storage, and what
// has to hold whatever they are. The two devices at the end are whole: the
// packets are sealed with real keys, so this is what a known contact, or
// anybody on the public channel, can make a device do.
#include "targets.hpp"
#include "contacts_sim.hpp"
#include "map_card.hpp"
#include "map_vectors.hpp"
#include "street_service.hpp"
#include "meshable/clock/keeper.hpp"
#include "meshable/contacts/chat_file.hpp"
#include "meshable/contacts/core_channels.hpp"
#include "meshable/contacts/identity_store.hpp"
#include "meshable/map/street_loader.hpp"
#include "meshable/map/viewer.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/place/way_file.hpp"
#include "saved_before.hpp"
#include "tracker_sim.hpp"
#include "walker.hpp"
#include <memory>
#include <optional>
#include <string>

using namespace meshable;
using namespace meshable::contacts;
namespace mt = mesh::meshtastic;
namespace mc = mesh::meshcore;
using fuzz::Bytes;

namespace {
bool readable(std::string_view s) {
    return printable(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
}
Bytes bytes_of(std::string_view s) {
    return {s.begin(), s.end()};
}
DeviceId id_of(std::uint8_t k) {
    DeviceId id{};
    id.fill(k);
    return id;
}

// ---- records ---------------------------------------------------------------------
void saved_record(const std::uint8_t* d, std::size_t n) {
    auto s = std::make_unique<Saved>();
    if (decode(d, n, *s) != Load::ok) return;
    HOLDS(s->book.size() <= ContactBook::capacity && readable(s->name.view()));
    // What was read can be written, and reads the same.
    std::vector<std::uint8_t> one(saved_max), two(saved_max);
    const auto a = encode(*s, one.data(), one.size());
    auto t = std::make_unique<Saved>();
    HOLDS(a && decode(one.data(), a, *t) == Load::ok);
    HOLDS(encode(*t, two.data(), two.size()) == a &&
          std::equal(one.begin(), one.begin() + static_cast<std::ptrdiff_t>(a), two.begin()));
}
// The checksum at the end is right, or nothing behind it would be reached.
void sealed_record(const std::uint8_t* d, std::size_t n) {
    Bytes b(d, d + n);
    b.resize(n + 4);
    const auto sum = crc32(b.data(), n);
    for (unsigned i = 0; i < 4; ++i)
        b[n + i] = static_cast<std::uint8_t>(sum >> (8 * i));
    saved_record(b.data(), b.size());
}
std::vector<Bytes> records_named(const char* name, std::size_t cut) {
    std::vector<Bytes> v;
    for (const auto& device : saved_before::devices())
        for (const auto& r : device.records)
            if (std::string_view(r.name) == name) {
                auto b = saved_before::bytes(r.hex);
                b.resize(b.size() - cut);
                v.push_back(b);
            }
    return v;
}
std::vector<Bytes> saved_seeds() {
    return records_named(records::contacts, 4);
}

void card_and_frame(const std::uint8_t* d, std::size_t n) {
    std::uint8_t out[512];
    if (const auto c = decode_card(d, n)) {
        const auto m = encode(*c, out, sizeof out);
        const auto again = m ? decode_card(out, m) : std::nullopt;
        HOLDS(again && *again == *c);
    }
    if (const auto f = decode_frame(d, n)) {
        HOLDS(!f->text.empty() && readable(f->text.view()));
        const auto m = encode(*f, out, sizeof out);
        const auto again = m ? decode_frame(out, m) : std::nullopt;
        HOLDS(again && again->id == f->id && again->text == f->text && again->sender == f->sender);
    }
}
std::vector<Bytes> card_seeds() {
    std::vector<Bytes> v;
    std::uint8_t out[512];
    Card c{};
    c.id = id_of(7);
    c.model = Model::pager;
    c.firmware = {0, 1, 252};
    c.name.assign("Ana");
    c.settings.meshtastic = {1, 0, 20};
    c.node = 0x10203040;
    c.meshcore_key[0] = c.meshcore_key[31] = 0x5a;
    v.emplace_back(out, out + encode(c, out, sizeof out));
    Frame f{};
    f.id = 0x0102030405060708;
    f.text.assign("hello there");
    f.sender = c.settings;
    v.emplace_back(out, out + encode(f, out, sizeof out));
    return v;
}

void chats_of(const std::uint8_t* d, std::size_t n, std::uint8_t version) {
    auto one = std::make_unique<Chat>(), two = std::make_unique<Chat>();
    if (!chat_file::decode(id_of(1), d, n, *one, 5, version)) {
        HOLDS(one->size() == 0);
        return;
    }
    for (std::size_t i = 0; i < one->size(); ++i)
        HOLDS(readable(one->at(i)->text.view()) && !Chat::is_due(*one->at(i), ~0ull));
    HOLDS(one->unread() <= one->size());
    Bytes a(chat_file::kind.payload_max), b(a.size());
    a.resize(chat_file::encode(id_of(1), *one, a.data(), a.size()));
    HOLDS(!a.empty() && chat_file::decode(id_of(1), a.data(), a.size(), *two, 6));
    b.resize(chat_file::encode(id_of(1), *two, b.data(), b.size()));
    HOLDS(a == b);
}
void chats(const std::uint8_t* d, std::size_t n) {
    for (const std::uint8_t version : {std::uint8_t{1}, chat_file::kind.version})
        chats_of(d, n, version);
}
std::vector<Bytes> chat_seeds() {
    auto chat = std::make_unique<Chat>();
    Frame f{};
    f.id = 77;
    f.text.assign("from a friend");
    (void)chat->receive(id_of(2), f, 0, 99);
    MessageText t{};
    t.assign("on its way");
    (void)chat->queue(id_of(2), t, 5, 0);
    (void)chat->delivered(*chat->queue(id_of(3), t, 6, 0), true);
    chat->stamp(clocks::earliest + 5, 0);
    Bytes b(chat_file::kind.payload_max);
    b.resize(chat_file::encode(id_of(1), *chat, b.data(), b.size()));
    // The same as v0.1.252 wrote it, without the four bytes of the time.
    Bytes old(b.begin(), b.begin() + 16);
    for (std::size_t i = 16; i < b.size();) {
        const std::size_t length = 36 + b[i + 35];
        old.insert(old.end(), &b[i], &b[i + 15]);
        old.insert(old.end(), &b[i + 19], b.data() + i + length);
        i += length;
    }
    return {b, old};
}

// ---- the clock (v0.1.253) ----------------------------------------------------------
// Everything it is told from outside, in one input: what the clock chip and the
// memory over a restart hold, how the user wants to see it, and then the same
// characters from the USB port and from the GPS receiver.
struct Desk final : clocks::Board {
    clocks::pcf85063::Registers registers{};
    clocks::pcf85063::Reading memory{};
    clocks::LookRecord look{};
    Bytes usb, sky;
    std::size_t usb_at{}, sky_at{}, lines{};
    bool chip_read(clocks::pcf85063::Registers& out) noexcept override {
        out = registers;
        return true;
    }
    bool chip_write(std::uint8_t first, const std::uint8_t* p, std::size_t n) noexcept override {
        HOLDS(first + n <= registers.size());
        std::copy(p, p + n, registers.begin() + first);
        return true;
    }
    clocks::pcf85063::Reading remembered() noexcept override { return memory; }
    void remember(clocks::Source, std::uint32_t utc) noexcept override {
        HOLDS(clocks::plausible(utc));
    }
    static std::size_t some(const Bytes& from, std::size_t& at, char* out, std::size_t n) {
        n = std::min(n, from.size() - at);
        std::copy_n(from.begin() + static_cast<std::ptrdiff_t>(at), n, out);
        at += n;
        return n;
    }
    std::size_t computer(char* out, std::size_t n) noexcept override {
        return some(usb, usb_at, out, n);
    }
    bool gps_open(unsigned) noexcept override { return true; }
    std::size_t gps(char* out, std::size_t n) noexcept override { return some(sky, sky_at, out, n); }
    bool load_look(std::uint8_t* out, std::size_t n) noexcept override {
        HOLDS(n == look.size());
        std::memcpy(out, look.data(), n);
        return true;
    }
    bool save_look(const std::uint8_t* p, std::size_t n) noexcept override {
        HOLDS(n == look.size());
        std::memcpy(look.data(), p, n);
        HOLDS(clocks::decode(look));
        return true;
    }
    void say(const char* line) noexcept override {
        HOLDS(readable(line) && std::strlen(line) < 95);
        ++lines;
    }
};
void clock_input(const std::uint8_t* d, std::size_t n) {
    Desk desk;
    Bytes head(24);
    std::copy(d, d + std::min(n, head.size()), head.begin());
    std::copy(head.begin(), head.begin() + 11, desk.registers.begin());
    std::copy(head.begin() + 11, head.begin() + 19, desk.look.begin());
    desk.memory = {static_cast<clocks::Source>(head[19]), base::little32(&head[20])};
    if (n > head.size()) desk.usb = desk.sky = Bytes(d + head.size(), d + n);
    clocks::Clock clock;
    clocks::Keeper keeper(clock, desk);
    std::uint64_t now = 1000;
    keeper.start(now);
    for (int i = 0; i < 20; ++i, now += 1000 + (i > 14 ? 3600000 : 0)) {
        keeper.step(now);
        const auto utc = clock.at(now);
        HOLDS(clock.known() ? clocks::plausible(utc) : !utc);
        HOLDS(clock.look().zone.valid());
        const auto here = clock.here(now);
        HOLDS(here.has_value() == (utc && clock.look().zone_known));
        if (!here) continue;
        HOLDS(clocks::real_date(here->date.year, here->date.month, here->date.day) &&
              here->hour < 24 && here->minute < 60 && here->second < 60);
        char t[24];
        clocks::time_words(*here, clock.look().hours24, t, sizeof t);
        HOLDS(readable(t) && std::strlen(t) <= 8);
        clocks::day_words(*here, clocks::moment_of(utc), clock.look().hours24, t, sizeof t);
        HOLDS(readable(t) && std::strlen(t) <= 15);
        const auto back = clocks::utc_of(clock.look().zone,
                                         clocks::local_seconds(clock.look().zone, utc));
        HOLDS(back == utc || back + 3600 == utc);
    }
    // A time that was taken over stands in the chip, to be read at the next start.
    if (clock.known() && clock.epoch() > 1) {
        const auto r = clocks::pcf85063::decode(desk.registers);
        HOLDS(r.source == clock.source() && r.utc);
    }
}
std::vector<Bytes> clock_seeds() {
    using namespace clocks;
    std::vector<Bytes> v;
    const auto with = [&](std::string_view text) {
        auto r = pcf85063::encode(Source::typed, earliest + 1000);
        r[0] = 0;
        const auto l = encode(Look{{-360, Summer::america}, true, false, false});
        Bytes b(r.begin(), r.end());
        b.insert(b.end(), l.begin(), l.end());
        b.insert(b.end(), {3, 0, 0, 0, 0});
        b.insert(b.end(), text.begin(), text.end());
        v.push_back(b);
    };
    with("");
    with("MESHABLE-TIME 1 1798335352 -360 1 12\n");
    with("$GNRMC,013552.00,A,,,,,,,271226,,,A*79\r\n");
    with("$GPRMC,013552,A,4150.0,N,08738.0,W,0.01,,271226,,,A*7B\r\nMESHABLE-TIME 1 1798335352 60 2 24\n");
    return v;
}

// A card with these records, in the whole store.
struct Nowhere final : Store {
    StoreRead load(Saved&) noexcept override { return StoreRead::empty; }
    bool save(const Saved&) noexcept override { return false; }
};
void identity_card(const std::uint8_t* d, std::size_t n) {
    Nowhere own;
    auto ids = std::make_unique<IdentityStore>(own);
    ids->card_in(IdentityStore::CardRead::ok, d, n, 1);
    ids->switch_identity();
    if (ids->identity() != Identity::card) return;
    HOLDS(identity_file::well_formed(d, n));
    auto s = std::make_unique<Saved>();
    std::array<std::uint8_t, 32> key{};
    std::uint8_t b[64];
    std::size_t size = sizeof b;
    (void)ids->load(*s);
    (void)ids->load_secret(key);
    (void)ids->load_blob(records::channels, b, size);
    HOLDS(size <= sizeof b);
    key.fill(9);
    if (ids->save_secret(key)) {
        std::array<std::uint8_t, 32> back{};
        HOLDS(ids->load_secret(back) && back == key);
    }
    Bytes file(identity_file::file_max);
    std::uint32_t serial = 0, generation = 0;
    if (ids->take_write(file.data(), file.size(), size, serial, generation)) {
        const std::uint8_t* p = nullptr;
        std::size_t length = 0;
        HOLDS(identity_file::check(file.data(), size, generation, p, length) && generation == 2);
    }
}
std::vector<Bytes> identity_seeds() {
    std::vector<Bytes> v;
    for (const auto& device : saved_before::devices()) {
        Bytes b;
        for (const auto& r : device.records) {
            const auto data = saved_before::bytes(r.hex);
            const std::string_view name = r.name;
            b.push_back(static_cast<std::uint8_t>(name.size()));
            b.insert(b.end(), name.begin(), name.end());
            b.push_back(static_cast<std::uint8_t>(data.size()));
            b.push_back(static_cast<std::uint8_t>(data.size() >> 8));
            b.insert(b.end(), data.begin(), data.end());
        }
        v.push_back(b);
    }
    return v;
}

void channel_keys(const std::uint8_t* d, std::size_t n) {
    const auto list = decode_private(d, n);
    std::uint8_t out[records::channel_keys_max];
    const auto m = encode_private(list, out);
    HOLDS(m && m <= sizeof out);
    const auto again = decode_private(out, m);
    for (std::size_t i = 0; i < list.size(); ++i)
        HOLDS(again[i].name == list[i].name && again[i].used() == list[i].used() &&
              readable(list[i].name.view()));
}
std::vector<Bytes> channel_key_seeds() {
    PrivateChannels list{};
    list[0].name.assign("Team");
    list[0].key.fill(3);
    list[2].name.assign("Family");
    list[2].key.fill(4);
    std::uint8_t out[records::channel_keys_max];
    return {Bytes(out, out + encode_private(list, out))};
}

// ---- links and tags ----------------------------------------------------------------
void links(const std::uint8_t* d, std::size_t n) {
    const std::string s(reinterpret_cast<const char*>(d), n);
    if (const auto j = parse_join_url(s)) HOLDS(readable(j->name.view()));
    if (const auto c = parse_channel_link(s)) {
        HOLDS(c->used() && !c->name.empty() && readable(c->name.view()));
        char link[core_link::link_max];
        const auto m = channel_link(*c, link, sizeof link);
        const auto again = m ? parse_channel_link(std::string_view(link, m)) : std::nullopt;
        HOLDS(again && again->key == c->key && again->name == c->name);
    }
}
std::vector<Bytes> link_seeds() {
    std::vector<Bytes> v;
    v.push_back(bytes_of("meshcore://channel/add?name=My%20Team&secret="
                         "000102030405060708090a0b0c0d0e0f"));
    Join j{};
    j.meshtastic = {1, meshtastic::long_fast, 20};
    j.has_contact = true;
    j.id = id_of(5);
    j.name.assign("Ana");
    j.node = 0x10203040;
    char url[400];
    const auto m = join_url(j, url, sizeof url);
    v.push_back(bytes_of(std::string_view(url, m)));
    return v;
}
void tags(const std::uint8_t* d, std::size_t n) {
    const std::uint8_t* message = nullptr;
    std::size_t length = 0;
    char url[256];
    if (type2_ndef(d, n, message, length)) {
        HOLDS(!length || (message >= d && message + length <= d + n));
        const auto m = ndef_first_uri(message, length, url, sizeof url);
        HOLDS(m < sizeof url && std::strlen(url) >= m);
    }
    const auto m = ndef_first_uri(d, n, url, sizeof url);
    HOLDS(m < sizeof url);
}
std::vector<Bytes> tag_seeds() {
    std::uint8_t message[300], area[400];
    const auto m = ndef_uri("https://meshable.org/j#AQIDBAUG", message, sizeof message);
    const auto a = type2_image(message, m, area, sizeof area);
    return {Bytes(message, message + m), Bytes(area, area + a)};
}

// ---- packets, unsealed ---------------------------------------------------------------
void protobufs(const std::uint8_t* d, std::size_t n) {
    std::uint8_t out[600];
    if (const auto data = mt::decode_data(d, n)) {
        HOLDS(!data->payload_size ||
              (data->payload >= d && data->payload + data->payload_size <= d + n));
        HOLDS(mt::encode_data(*data, out, sizeof out) == mt::data_size(*data));
    }
    if (const auto u = mt::decode_user(d, n))
        HOLDS(readable(u->long_name.view()) && readable(u->short_name.view()));
    if (const auto way = mt::decode_route(d, n)) {
        const auto m = mt::encode_route(*way, out, mt::route_bytes_max);
        const auto again = mt::decode_route(out, m);
        HOLDS(again && again->there.nodes == way->there.nodes &&
              again->back.signal == way->back.signal);
    }
    (void)mt::decode_routing_error(d, n);
    const std::uint8_t* rest = nullptr;
    (void)rest;
    std::uint8_t copy[64];
    std::size_t size = sizeof copy;
    if (n <= sizeof copy && mt::split_ack_proof(d, n, copy, size)) HOLDS(size <= n);
}
Bytes data_of(std::uint32_t port, const std::uint8_t* p, std::size_t n, std::uint32_t request = 0,
              bool want_response = false) {
    mt::Data d{};
    d.portnum = port;
    d.payload = p;
    d.payload_size = n;
    d.request_id = request;
    d.want_response = want_response;
    Bytes b(300);
    b.resize(mt::encode_data(d, b.data(), b.size()));
    return b;
}
std::vector<Bytes> data_seeds() {
    std::vector<Bytes> v;
    const auto text = bytes_of("hello from a contact");
    v.push_back(data_of(mt::port_text, text.data(), text.size()));
    std::uint8_t b[200];
    mt::User u{};
    mt::node_id(0x55667788, u.id);
    u.long_name.assign("Peer Person");
    u.short_name.assign("PEER");
    u.has_public_key = true;
    u.public_key.fill(9);
    auto n = mt::encode_user(u, b, sizeof b);
    v.push_back(data_of(mt::port_nodeinfo, b, n, 0, true));
    const std::uint8_t place[] = {0x0d, 1, 2, 3, 4, 0x25, 0xf8, 0x5d, 0x30, 0x6b, 0x28, 2};
    v.push_back(data_of(mt::port_position, place, sizeof place));
    n = mt::encode_routing_error(0, b, sizeof b);
    v.push_back(data_of(mt::port_routing, b, n, 0x42));
    n = mt::encode_routing_with_proof(0, {1, 2, 3, 4, 5, 6, 7, 8}, b, sizeof b);
    v.push_back(data_of(mt::port_routing, b, n, 0x43));
    mt::Route way{};
    way.there.step(1, 3.0f, 0x55667788);
    n = mt::encode_route(way, b, sizeof b);
    v.push_back(data_of(mt::port_traceroute, b, n, 0, true));
    return v;
}

void core_packet(const std::uint8_t* d, std::size_t n) {
    mc::Packet p;
    if (!mc::parse(d, n, p)) return;
    Bytes out(mc::max_frame);
    const auto m = mc::serialize(p, out.data(), out.size());
    HOLDS(m == n && std::equal(d, d + n, out.begin()));
}
std::vector<Bytes> core_packet_seeds() {
    return {{0x09, 0x02, 0xaa, 0xbb, 1, 2, 3, 4, 5, 6}, {0x08, 1, 2, 3, 4, 0x41, 1, 2, 9, 9}};
}

// ---- whole devices --------------------------------------------------------------------
struct Wire final : mesh::LoRaRadio {
    std::deque<Frame> inbox;
    std::vector<Bytes> sent;
    int done{};
    bool configure(const mt::LoRaParams&) noexcept override { return true; }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override {
        sent.emplace_back(d, d + n);
        ++done;
        return true;
    }
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame& out) noexcept override {
        if (done) return --done, Event::tx_done;
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.pop_front();
        return Event::received;
    }
    void sleep() noexcept override {}
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
    void hear(const Bytes& b) {
        Frame f{};
        f.size = std::min(b.size(), f.data.size());
        std::memcpy(f.data.data(), b.data(), f.size);
        f.rssi_dbm = -80;
        f.snr_db = 6;
        inbox.push_back(f);
    }
};
struct Device : sim::Hands<Device> {
    sim::Air air;
    sim::FakeLink link{air, 0x10};
    sim::MemoryStore store;
    Wire mt_radio, mc_radio;
    mesh::Node node{mt_radio};
    mesh::CoreNode core{mc_radio};
    std::optional<App> app;
    clocks::Clock clock;
    std::uint64_t now = 1000;
    void boot() {
        app.emplace(link, store, Model::pager, Version{0, 1, 253}, pager_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        clock.restore({{-360, clocks::Summer::america}, true, false, false});
        app->attach_clock(&clock);
        app->set_first_run_setup(true);
        app->show();
        app->service(now);
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 50) {
            now += 50;
            app->service(now);
        }
    }
    void home() {
        for (int i = 0; i < 8 && app->view() != App::View::list; ++i)
            key(Key::back);
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
    void clean() const {
        for (const auto& row : screen())
            for (const char c : row) {
                if (!c) break;
                HOLDS(c >= 32 && c <= 126);
            }
    }
    // Everything somebody could open to read what came in.
    void look() {
        home();
        clean();
        for (int row = 0; row < 6; ++row) {
            home();
            for (int i = 0; i < 20; ++i)
                key(Key::up);
            for (int i = 0; i < row; ++i)
                key(Key::down);
            key(Key::select);
            clean();
            if (app->view() == App::View::contact) {
                key(Key::select);
                clean();
            }
        }
        home();
        Saved s{};
        HOLDS(store.load(s) == StoreRead::ok && s.book.size() == app->state().book.size());
        for (std::size_t i = 0; i < app->chat().size(); ++i)
            HOLDS(readable(app->chat().at(i)->text.view()));
    }
};
// Set up once by its keys, with one contact: the other end of the search.
struct Scene {
    sim::MemoryStore store;
    std::uint32_t node{};
    mesh::x25519::Key mt_private{};
    mt::PkiKey pair{};
    mesh::ed25519::PublicKey mc_public{}, victim{};
    mc::Secret secret{};
};
constexpr std::uint32_t peer_node = 0x55667788, stranger = 0x01020304;

Scene make_scene(bool meshcore) {
    Scene s;
    auto d = std::make_unique<Device>();
    d->boot();
    d->key(Key::select);
    d->type("Vic");
    d->key(Key::select);
    HOLDS(d->choose("US"));
    d->key(Key::select);
    d->home();
    if (meshcore) {
        HOLDS(d->choose("My network and tags") && d->choose("Region and radio settings") &&
              d->choose("MeshCore:") && d->choose("USA"));
        d->home();
    }
    d->run(1000);
    s.node = d->app->node_number();
    Wire radio;
    const auto swap = [&](auto& other, Wire& ours, int steps) {
        typename std::remove_reference_t<decltype(other)>::Event e;
        for (int i = 0; i < steps; ++i) {
            const auto a = ours.sent.size(), b = radio.sent.size();
            d->run(50);
            other.service(d->now);
            while (other.poll(e)) {
            }
            for (auto k = a; k < ours.sent.size(); ++k)
                radio.hear(ours.sent[k]);
            for (auto k = b; k < radio.sent.size(); ++k)
                ours.hear(radio.sent[k]);
        }
    };
    if (meshcore) {
        mesh::CoreNode peer{radio};
        mesh::CoreConfig c{};
        c.settings = d->app->state().settings.meshcore;
        mesh::ed25519::Seed seed{};
        seed.fill(5);
        mesh::ed25519::keypair(seed, c.public_key, c.private_key);
        c.name.assign("Peer");
        c.clock = 1766000000u;
        s.mc_public = c.public_key;
        s.victim = d->app->meshcore_key();
        HOLDS(peer.start(c, d->now) && mesh::ed25519::key_exchange(c.private_key, s.victim, s.secret));
        peer.advertise();
        swap(peer, d->mc_radio, 400);
        HOLDS(d->core.find(c.public_key));
    } else {
        mesh::Node peer{radio};
        mesh::NodeConfig c{};
        c.settings = d->app->state().settings.meshtastic;
        c.node = peer_node;
        mt::node_id(c.node, c.user.id);
        c.user.long_name.assign("Peer");
        c.user.short_name.assign("PEER");
        c.pki = true;
        mesh::x25519::Key random{};
        random.fill(6);
        c.private_key = mesh::x25519::private_key(random);
        HOLDS(peer.start(c, d->now));
        swap(peer, d->mt_radio, 900);
        HOLDS(peer.send_text(s.node, "hello", 0x99, 1));
        swap(peer, d->mt_radio, 200);
        const auto pair = mt::pki_key(c.private_key, d->node.public_key());
        HOLDS(pair && d->app->state().book.size() == 1);
        s.pair = *pair;
    }
    d->run(660000);  // names and people are saved now and then
    s.store = d->store;
    return s;
}

// Up to four packets: what kind, how long, what is in it.
template <class Seal>
void packets(const Scene& s, bool meshcore, const std::uint8_t* d, std::size_t n, Seal seal) {
    auto device = std::make_unique<Device>();
    device->store = s.store;
    device->boot();
    device->run(500);
    auto& radio = meshcore ? device->mc_radio : device->mt_radio;
    HOLDS(meshcore ? device->core.running() : device->node.running());
    std::size_t sent = radio.sent.size(), count = 0;
    for (std::size_t i = 0; i + 2 <= n && count < 4; ++count) {
        const std::uint8_t kind = d[i];
        const std::size_t length = std::min<std::size_t>(d[i + 1], n - i - 2);
        const auto frame = seal(kind, d + i + 2, length, static_cast<std::uint32_t>(count + 0x700));
        i += 2 + length;
        if (frame.empty()) continue;
        radio.hear(frame);
        device->run(300);
    }
    device->run(3000);
    // One packet makes a device say a few things at most, not a stream.
    HOLDS(radio.sent.size() - sent <= 3 + 4 * count);
    for (const auto& f : radio.sent)
        HOLDS(!f.empty() && f.size() <= 255);
    device->look();
}

void meshtastic_device(const std::uint8_t* d, std::size_t n) {
    static const Scene s = make_scene(false);
    packets(s, false, d, n, [](std::uint8_t kind, const std::uint8_t* p, std::size_t m,
                               std::uint32_t id) {
        Bytes out;
        if ((kind & 3) == 3) return Bytes(p, p + m);  // as it is
        mt::Header h{};
        h.id = id;
        h.from = kind & 32 ? stranger : peer_node;
        h.to = (kind & 3) == 1 ? mt::broadcast : s.node;
        const std::uint8_t limit = static_cast<std::uint8_t>(3 - (kind >> 3 & 3));
        h.flags = static_cast<std::uint8_t>(3 << 5 | (kind & 4 ? 8 : 0) | limit);
        h.relay = 0x88;
        const bool sealed = (kind & 3) == 0;
        m = std::min(m, sealed ? mt::pki_max_data : mt::max_payload);
        out.resize(mt::header_size + m + (sealed ? mt::pki_overhead : 0));
        auto* body = out.data() + mt::header_size;
        std::copy(p, p + m, body);
        if (!sealed) {
            const Channel c{};
            h.channel = mt::channel_hash(c, 0);
            mt::put_header(h, out.data());
            (void)mt::crypt(mt::expand(c), h.from, h.id, body, m);
            return out;
        }
        mt::put_header(h, out.data());
        mesh::Aes aes;
        std::uint8_t nonce[mesh::ccm::nonce_size];
        mt::pki_nonce(h.id, 7, h.from, nonce);
        (void)(aes.set_key(s.pair.data(), s.pair.size()) &&
               mesh::ccm::encrypt(aes, nonce, nullptr, 0, body, m, body, body + m, mt::pki_tag));
        base::put_little32(body + m + mt::pki_tag, 7);
        return out;
    });
}
std::vector<Bytes> packet_list(const std::vector<Bytes>& contents,
                               const std::vector<std::uint8_t>& kinds) {
    std::vector<Bytes> v;
    for (const auto& c : contents)
        for (const auto kind : kinds) {
            Bytes b{kind, static_cast<std::uint8_t>(c.size())};
            b.insert(b.end(), c.begin(), c.end());
            v.push_back(b);
        }
    // Two in a row, as an answer to the first might be.
    for (std::size_t i = 0; i + 1 < contents.size() && !v.empty(); ++i) {
        auto b = v[i * kinds.size()];
        const auto& next = v[(i + 1) * kinds.size()];
        b.insert(b.end(), next.begin(), next.end());
        v.push_back(b);
    }
    return v;
}
std::vector<Bytes> meshtastic_seeds() {
    return packet_list(data_seeds(), {4, 1, 2 + 4, 4 + 8, 1 + 32});
}

void meshcore_device(const std::uint8_t* d, std::size_t n) {
    static const Scene s = make_scene(true);
    packets(s, true, d, n, [](std::uint8_t kind, const std::uint8_t* p, std::size_t m,
                              std::uint32_t) {
        mc::Packet out;
        const std::uint8_t type = kind & 15;
        out.header = static_cast<std::uint8_t>((kind & 16 ? 2 : 1) | type << 2);
        const bool group = type == mc::type_grp_txt || type == mc::type_grp_data;
        const bool person = type == mc::type_txt || type == mc::type_path ||
                            type == mc::type_req || type == mc::type_response;
        if (kind & 64 || !(group || person)) {
            m = std::min(m, out.payload.size());
            std::copy(p, p + m, out.payload.begin());
            out.payload_len = m;
        } else {
            m = std::min<std::size_t>(m, 160);
            std::size_t at = 0;
            const auto everyone = mc::public_channel();
            if (group) {
                out.payload[at++] = everyone.hash;
            } else {
                out.payload[at++] = s.victim[0];
                out.payload[at++] = s.mc_public[0];
            }
            const auto sealed =
                mc::encrypt_then_mac(group ? everyone.secret : s.secret, out.payload.data() + at,
                                     out.payload.size() - at, p, m);
            if (!sealed) return Bytes{};
            out.payload_len = at + sealed;
        }
        Bytes frame(mc::max_frame);
        frame.resize(mc::serialize(out, frame.data(), frame.size()));
        return frame;
    });
}
std::vector<Bytes> meshcore_seeds() {
    const auto text = bytes_of(std::string("\x00\x10\x40\x69\x00hello again", 16));
    const auto group = bytes_of(std::string("\x00\x10\x40\x69\x00Peer: hi all", 17));
    const Bytes way{2, 0xaa, 0xbb, 3, 1, 2, 3, 4};  // a route of two, with an ACK in it
    const Bytes trace{1, 2, 3, 4, 5, 6, 7, 8, 0, 0xaa, 0xbb};
    std::vector<Bytes> v;
    for (const auto& [kind, body] :
         {std::pair<std::uint8_t, Bytes>{2, text}, {2 + 16, text}, {5, group}, {8, way},
          {9 + 16, trace}, {3, {1, 2, 3, 4}}, {0, text}, {1, text}, {10, {1, 2, 3}}}) {
        Bytes b{kind, static_cast<std::uint8_t>(body.size())};
        b.insert(b.end(), body.begin(), body.end());
        v.push_back(b);
    }
    auto both = v[0];
    both.insert(both.end(), v[3].begin(), v[3].end());
    v.push_back(both);
    return v;
}

// What a MeshCore device remembers of people, damaged.
void core_people(const std::uint8_t* d, std::size_t n) {
    static const Scene s = make_scene(true);
    auto device = std::make_unique<Device>();
    device->store = s.store;
    device->store.blobs[records::core_peers].assign(d, d + n);
    device->store.blobs[records::core_places].assign(d, d + std::min(n, records::core_places_max));
    device->boot();
    device->run(1000);
    device->look();
}
std::vector<Bytes> core_people_seeds() {
    return records_named(records::core_peers, 0);
}

// ---- places and maps (v0.1.255) ------------------------------------------------------
// What a GPS receiver writes, a place in a packet, and one in a message.
void places_input(const std::uint8_t* d, std::size_t n) {
    clocks::GpsLines g;
    for (std::size_t i = 0; i < n; ++i) {
        (void)g.feed(static_cast<char>(d[i]));
        if (const auto f = g.take_fix())
            HOLDS(f->at.valid() && f->about_m >= 5 && f->satellites >= 4 && f->course < 360);
        HOLDS(g.in_view() < 600);
    }
    mt::Position p{};
    if (mt::decode_position(d, n, p)) {
        HOLDS((p.at.valid() || p.at == places::Point{}) && p.bits <= 32 && p.source < 4);
        std::uint8_t b[mt::position_max];
        mt::Position q{};
        const auto size = mt::encode_position(p, b, sizeof b);
        HOLDS(size && mt::decode_position(b, size, q));
        HOLDS(!p.at.valid() || !q.at.valid() || q.at == places::coarse(p.at, p.bits));
    }
    const std::string text(reinterpret_cast<const char*>(d), n);
    places::Point at{};
    if (places::read_point(text.c_str(), at)) {
        char t[40];
        HOLDS(at.valid() && places::distance(at, at) == 0);
        places::point_words(at, t, sizeof t);
        HOLDS(readable(t));
    }
    // A meeting point as a line, as a waypoint, and the record of kept ones.
    const auto fits = [](const places::Meeting& m) {
        char t[places::meeting_line_max];
        places::write_meeting(m, t, sizeof t);
        places::Meeting again{};
        HOLDS(readable(t) && std::strlen(m.name) <= places::Meeting::name_max &&
              !std::strchr(m.name, ':') && places::read_meeting(t, again) &&
              std::strcmp(again.name, m.name) == 0);
        std::uint8_t b[mt::waypoint_max];
        HOLDS(mt::encode_waypoint(m, 1, 0xffffffffu, b, sizeof b));
    };
    places::Meeting m{};
    if (places::read_meeting(text, m)) fits(m);
    if (mt::decode_waypoint(d, n, m)) fits(m);
    MyPlaces mine;
    mine.decode(d, n);
    std::uint8_t b[records::my_places_max];
    HOLDS(mine.size() <= MyPlaces::capacity && mine.encode(b, sizeof b));
    if (!mine.unsure()) {
        MyPlaces back;
        back.decode(b, mine.encode(b, sizeof b));
        HOLDS(!back.unsure() && back.size() == mine.size() && back.has_home() == mine.has_home());
    } else {
        HOLDS(!mine.size() && mine.told({5, 5}, 32) == MyPlaces::region_bits);
    }
    // Which moves are news: only who is in the contacts, and distances there are.
    static const auto book = [] {
        ContactBook people;
        for (std::uint8_t i = 1; i <= ContactBook::capacity; ++i) {
            Card c{};
            c.id[0] = i;
            c.name.assign("Ann");
            (void)people.put_remote(c);
        }
        return people;
    }();
    PlaceNews news;
    news.decode(d, n, book);
    std::uint8_t kept[records::place_news_max];
    const auto size = news.encode(kept, sizeof kept);
    HOLDS(size >= 2 && size <= sizeof kept);
    PlaceNews same;
    same.decode(kept, size, book);
    for (std::size_t i = 0; i < book.size(); ++i)
        HOLDS(same.level(book.at(i)->card.id) == news.level(book.at(i)->card.id) &&
              news.level(book.at(i)->card.id) < PlaceNews::levels);
    // A piece of somebody's path, and what comes of pieces that never fit together.
    static auto paths = std::make_unique<PeoplePaths>();
    places::PathNote note{};
    if (places::read_path_note(text.c_str(), note)) {
        HOLDS(note.size && note.size <= places::PathNote::points_max);
        (void)paths->put({}, note, 1);
        const auto& p = *paths->find({});
        HOLDS(p.size && p.size <= TheirPath::capacity && p.steps[p.size - 1].at.valid());
        HOLDS(std::isfinite(p.length) && p.newest >= p.complete);
    }
    places::PathAsk ask{};
    if (places::read_path_ask(text.c_str(), ask)) HOLDS(ask.id <= places::PathNote::id_max);
}
std::vector<Bytes> places_seeds() {
    std::vector<Bytes> v;
    for (const char* t :
         {"$GNGGA,193512.00,4152.68600,N,08737.78800,W,1,09,1.02,180.5,M,-34.0,M,,*47\r\n"
          "$GNRMC,193512.00,A,4152.68600,N,08737.78800,W,2.500,045.6,261226,,,A,V*2C\r\n",
          "$GPGSV,3,1,11,01,40,083,46*4B\r\n", "My place: 41.87810, -87.62980 (about 729 m)",
          "Meeting point Old mill: 41.87810, -87.62980", "Meeting point Old mill: taken back",
          "My path: A?nueJgAgmb~\\en{eG~|s`PO{A?M", "Path please: @S]B@gA"})
        v.push_back(bytes_of(t));
    places::Meeting m{};
    m.call("Old mill");
    m.at = {418781000, -876298000};
    Bytes point(mt::waypoint_max);
    point.resize(mt::encode_waypoint(m, 7, 1798311312, point.data(), point.size()));
    v.push_back(point);
    MyPlaces mine;
    mine.keep(m);
    mine.set_home(m.at, 77);
    Bytes kept(records::my_places_max);
    kept.resize(mine.encode(kept.data(), kept.size()));
    v.push_back(kept);
    DeviceId first{};
    first[0] = 1;
    PlaceNews news;
    news.choose(first, 0);
    news.looked(first, m.at, true);
    Bytes looked(records::place_news_max);
    looked.resize(news.encode(looked.data(), looked.size()));
    v.push_back(looked);
    for (const unsigned bits : {32u, 15u}) {
        mt::Position p{};
        p.at = {418781000, -876298000};
        p.has_height = true;
        p.height_m = -5;
        p.time = 1798311312;
        p.bits = static_cast<std::uint8_t>(bits);
        Bytes b(mt::position_max);
        b.resize(mt::encode_position(p, b.data(), b.size()));
        v.push_back(b);
    }
    return v;
}
// Any file on a card can call itself a map or a tile.
void map_files(const std::uint8_t* d, std::size_t n) {
    if (!n) return;
    sim::MapCard card;
    const Bytes file(d + 1, d + n);
    card.files[d[0] & 1 ? "maps/a/9/131/190.png" : "MESHABLE/MAPS/a.pmtiles"] = file;
    map::Viewer w;
    w.open(320, 176);
    w.show({9, 131 * 256 + 128, 190 * 256 + 128});
    w.card_in();
    unsigned jobs = 0;
    for (; jobs < 100 && w.take(); ++jobs) {
        w.work(card);
        w.done();
        HOLDS(card.closed());
    }
    HOLDS(jobs < 100 && !w.working());
    HOLDS(w.base() || w.maps() == map::Viewer::Maps::none ||
          w.maps() == map::Viewer::Maps::unusable);
}
std::vector<Bytes> map_seeds() {
    namespace m = map_vectors;
    std::vector<Bytes> v;
    const auto add = [&](std::uint8_t kind, const unsigned char* d, std::size_t n) {
        Bytes b{kind};
        b.insert(b.end(), d, d + n);
        v.push_back(b);
    };
    add(0, m::archive_split, sizeof m::archive_split);
    add(0, m::archive_plain, sizeof m::archive_plain);
    add(0, m::archive_few, sizeof m::archive_few);
    add(1, m::tile_4bit, sizeof m::tile_4bit);
    add(1, m::tile_1bit, sizeof m::tile_1bit);
    add(1, m::tile_2bit, sizeof m::tile_2bit);
    return v;
}

// ---- the way somebody walked (v0.1.260) -------------------------------------------------
// A GPX file by whoever wrote it: read, followed there and back, and written anew by a
// device that goes on with it. A second device reads the same way again.
struct RouteDevice {
    std::unique_ptr<places::Way> way = std::make_unique<places::Way>();
    std::unique_ptr<places::WayKeeper> keeper = std::make_unique<places::WayKeeper>();
    std::uint64_t now{1000};
    RouteDevice() {
        keeper->attach(way.get());
        keeper->card_in();
    }
    void jobs(sim::MapCard& card) {
        unsigned idle = 0, all = 0;
        for (; idle < 500 && all < 2000; ++all) {
            now += 100;
            if (!keeper->take(now)) {
                ++idle;
                continue;
            }
            idle = 0;
            keeper->work(card);
            keeper->done();
            HOLDS(card.closed());
        }
        HOLDS(idle == 500);
    }
};
void routes(const std::uint8_t* d, std::size_t n) {
    if (!n) return;
    sim::MapCard card;
    card.files[d[0] & 1 ? "MESHABLE/ROUTES/A walk.gpx" : places::way_now] = Bytes(d + 1, d + n);
    RouteDevice a;
    a.jobs(card);
    if (d[0] & 1) {
        a.keeper->open("A walk");
        a.jobs(card);
        HOLDS(!a.keeper->opening());
    }
    auto& way = *a.way;
    HOLDS(way.size() <= places::Way::capacity);
    for (std::size_t i = 0; i < way.size(); ++i)
        HOLDS(way[i].at.valid());
    if (way.size() < 2) return;
    for (const bool forth : {false, true}) {
        way.follow(forth);
        for (std::size_t i = 0; i < way.size(); i += 1 + way.size() / 16) {
            clocks::Fix f{};
            f.at = way[i].at;
            f.about_m = 5;
            f.satellites = 9;
            (void)way.take(f, a.now += 1000, 0);
            const auto& g = way.guide();
            HOLDS(!g.known || (g.left <= way.length() + 1 && g.to < 360 && g.on <= way.size()));
        }
    }
    way.go_on(77, a.now);
    a.jobs(card);
    RouteDevice b;
    b.jobs(card);
    HOLDS(b.way->size() == way.size() && b.way->state() == way.state());
    for (std::size_t i = 0; i < way.size(); ++i)
        HOLDS((*b.way)[i].at == way[i].at && (*b.way)[i].gap == way[i].gap);
}
std::vector<Bytes> route_seeds() {
    const auto seed = [](std::uint8_t kind, const std::string& text) {
        Bytes b{kind};
        b.insert(b.end(), text.begin(), text.end());
        return b;
    };
    // As this firmware writes it, and as others do.
    sim::MapCard card;
    RouteDevice a;
    sim::Walker who;
    who.way = {{0, 0}, {300, 0}, {300, 400}, {800, 400}};
    a.way->start(5, a.now);
    for (int i = 0; i < 700; ++i)
        (void)a.way->take(who.step(), a.now += 1000, 1798491600u + static_cast<unsigned>(i));
    a.jobs(card);
    const auto& own = card.files[places::way_now];
    const std::string text(own.begin(), own.end());
    return {seed(0, text), seed(1, text),
            seed(1, "<?xml version='1.0'?>\n<gpx version=\"1.1\"><metadata><name>Hike</name></metadata>"
                    "<trk><name>Lake &amp; hill</name><trkseg>"
                    "<trkpt lon='-89.4' lat='43.07'><ele>260</ele><time>2026-05-01T09:00:00Z</time></trkpt>"
                    "<trkpt lat=\"43.0710\" lon=\"-89.4010\"/></trkseg><trkseg>"
                    "<trkpt lat=\"43.0720\" lon=\"-89.4015\"></trkpt></trkseg></trk></gpx>"),
            seed(1, "<gpx><rte><rtept lat=\"-33.1\" lon=\"179.9999\"/><rtept lat=\"-33.2\" "
                    "lon=\"-179.9999\"/></rte></gpx>")};
}

// ---- streets (v0.1.259) ----------------------------------------------------------------
// Street data from a card or from the internet, unpacked: whatever it holds, the
// painter stays on its sheet, and the names fit on the picture.
void streets(const std::uint8_t* d, std::size_t n) {
    if (n < 2) return;
    constexpr std::size_t sheet = map::sheet_px * map::sheet_px, edge = 512;
    static std::vector<std::uint32_t> work(map::StreetPainter::room / 4 + 1);
    static std::vector<ui::Pixel> pixels(sheet + 2 * edge);
    static std::array<map::StreetName, map::StreetPainter::names_max> names;
    std::fill(pixels.begin(), pixels.end(), ui::Pixel{0x5aa5});
    const unsigned from = 8 + d[0] % 7, steps = 1 + d[1] % map::StreetPainter::steps_more;
    const auto x = static_cast<std::uint32_t>(d[0] >> 4), y = static_cast<std::uint32_t>(d[1] >> 4);
    const auto& look = d[1] & 8 ? map::dark_streets : map::light_streets;
    auto* room = reinterpret_cast<std::uint8_t*>(work.data());
    std::size_t size = 99;
    const Bytes raw(d + 2, d + n);  // of its own, so that reading beyond it is seen
    map::StreetPainter{room}.tile(raw.data(), raw.size(), from, from + steps, x, y, look,
                                  map::street_size(d[1] & 4 ? 480 : 320), pixels.data() + edge,
                                  names.data(), size);
    HOLDS(size <= names.size());
    for (std::size_t i = 0; i < edge; ++i)
        HOLDS(pixels[i] == 0x5aa5 && pixels[edge + sheet + i] == 0x5aa5);
    map::Brush brush(room);
    static map::Names all;
    all.begin(pixels.data() + edge, 256, 256, 1);
    all.add(names.data(), size, 0, 0);
    all.credit("(c) somebody", brush, look);
    all.draw(brush, look);
    for (std::size_t i = 0; i < edge; ++i)
        HOLDS(pixels[i] == 0x5aa5 && pixels[edge + sheet + i] == 0x5aa5);
}
std::vector<Bytes> street_seeds() {
    std::vector<Bytes> v;
    const auto add = [&](std::uint8_t z, std::uint8_t how, const Bytes& raw) {
        Bytes b{z, how};
        b.insert(b.end(), raw.begin(), raw.end());
        v.push_back(b);
    };
    for (const unsigned z : {9u, 12u, 14u}) {
        const auto at = map::view_of(town::middle, z);
        const auto raw = town::tile(z, static_cast<std::uint32_t>(at.x >> 8),
                                    static_cast<std::uint32_t>(at.y >> 8), town::full_world());
        for (const std::uint8_t how : {0, 9, 22})
            add(static_cast<std::uint8_t>(z - 8), how, raw);
    }
    return v;
}
// What a server says instead of where the tiles are, or instead of a tile: the
// loading ends, and the card has a whole map or none.
void web_answers(const std::uint8_t* d, std::size_t n) {
    if (!n) return;
    sim::StreetService service;
    service.air.room = 1u << 20;
    service.tile = [](unsigned, std::uint32_t, std::uint32_t) { return Bytes{}; };
    const std::string said(reinterpret_cast<const char*>(d + 1), n - 1);
    const map::StreetArea area{town::middle};
    if (d[0] & 1)
        service.facts = said;
    else
        for (unsigned z = d[0] & 2 ? 14 : 10; z <= map::StreetArea::most; ++z)
            for (auto y = area.range(z).top; y <= area.range(z).bottom; ++y)
                for (auto x = area.range(z).left; x <= area.range(z).right; ++x)
                    service.instead[{z, x, y}] = said;
    sim::Getter lanes{service.air};
    sim::MapCard card;
    map::StreetLoader loader;
    loader.card_in();
    loader.load(lanes, &town::middle, 1, "search");
    using P = map::StreetLoader::Phase;
    const auto over = [&] {
        return loader.report().phase == P::done || loader.report().phase == P::failed;
    };
    std::uint64_t now = 5000;
    for (unsigned i = 0; i < 40000 && !over(); ++i) {
        now += 500;
        service.step();
        if (loader.take(now)) {
            loader.work(card);
            loader.done();
        }
        HOLDS(card.closed());
    }
    HOLDS(over() && !card.has_part());
    HOLDS(card.files.size() == (loader.report().phase == P::done ? 1u : 0u));
    for (const auto& [path, bytes] : card.files) {
        map::Archive a;
        HOLDS(card.open(path.c_str()) && a.begin(card));
        HOLDS(a.about().kind == map::Archive::Kind::streets && !bytes.empty());
        card.close();
    }
}
std::vector<Bytes> answer_seeds() {
    std::vector<Bytes> v;
    const auto add = [&](std::uint8_t kind, const std::string& text) {
        Bytes b{kind};
        b.insert(b.end(), text.begin(), text.end());
        v.push_back(b);
    };
    add(1, sim::StreetService{}.facts);
    const auto at = map::view_of(town::middle, 14);
    const auto packed = town::gzip(town::tile(14, static_cast<std::uint32_t>(at.x >> 8),
                                              static_cast<std::uint32_t>(at.y >> 8),
                                              town::full_world()));
    const std::string data(packed.begin(), packed.end());
    add(2, "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(data.size()) + "\r\n\r\n" + data);
    add(2, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;a=b\r\n\x1a\3abc\r\n0\r\n\r\n");
    add(2, "HTTP/1.0 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    add(0, "HTTP/1.1 503 Later\r\nRetry-After: 3\r\nContent-Length: 1\r\n\r\nx");
    add(0, "HTTP/1.1 204 No Content\r\n\r\n");
    return v;
}
// ---- trackers (v0.1.264) ---------------------------------------------------------------
// What one says to its owner and hears from them, and flash with anything in it.
void trackers(const std::uint8_t* d, std::size_t n) {
    namespace tk = tracker;
    const std::string text(reinterpret_cast<const char*>(d), n);
    tk::Line l{};
    if (tk::read(text.c_str(), l)) {
        HOLDS(l.size <= tk::Line::most);
        tk::LineText out;
        tk::Line back{};
        if (tk::write(l, out)) HOLDS(tk::read(out, back) && back.size == l.size);
        tk::State s{};
        if (tk::take(l, s))
            HOLDS(s.profile.every_s >= tk::Profile::every_min &&
                  s.profile.every_s <= tk::Profile::never && valid(s.profile.radio));
        tk::Routes r{};
        (void)tk::take(l, r);
        tk::Fence f{};
        if (tk::take(l, 0, f)) HOLDS(f.radius <= tk::Fence::most && (f.at.valid() || !f.at.lat));
        // What it says by itself becomes words on its owner's screen.
        if (tk::News news{}; tk::take(l, news)) {
            char words[text_max + 1];
            news_words(news, l.size % 2, words, sizeof words);
            HOLDS(news.number && *words && std::strlen(words) < 80);
        }
    }
    static sim::TestFlash flash(3);
    for (std::size_t i = 0; i < flash.bytes.size(); ++i)
        flash.bytes[i] = n ? d[i % 4096 % n] : 0xff;
    flash.wrong = 0;
    static auto log = std::make_unique<tk::PlaceLog>();
    if (log->open(flash)) {
        std::size_t places = 0;
        tk::routes_of(*log, [&](const tk::Route& one, std::size_t first, std::size_t end) noexcept {
            HOLDS(first < end && end <= log->size() && one.places == end - first);
            places += end - first;
            return true;
        });
        HOLDS(places == log->size());
        (void)log->add({{418781000, -876298000}, 1798301040, tk::PlaceLog::begins});
        static auto drive = std::make_unique<tk::RouteDrive>();
        drive->open(*log);
        std::uint8_t sector[512];
        for (const std::uint32_t at : {0u, 1u, 127u, 159u, 170u, 64158u, 64159u, 0xffffffffu})
            drive->read(at, sector);
    }
    tk::FlashRecords records;
    if (records.open(flash)) {
        std::uint8_t b[64]{};
        std::size_t size = sizeof b;
        (void)records.get("m/contacts", b, size);
        if (records.set("m/x", b, 8)) HOLDS(records.size("m/x") == 8);
    }
}
std::vector<Bytes> tracker_seeds() {
    namespace tk = tracker;
    std::vector<Bytes> v;
    tk::Routes some{};
    some.all = 1;
    some.at[0] = {1798301040, 3600, 4300, 70};
    auto fence = tk::line(tk::Kind::fence);
    tk::put(fence, tk::Fence{250, {418781000, -876298000}});
    const tk::News help{12345, tk::What::help, 0, 1798301040, {418781000, -876298000}, true};
    for (const auto& l : {tk::line(tk::Kind::look), tk::line(tk::State{}), tk::line(some), fence,
                          tk::line(help)}) {
        tk::LineText t;
        if (tk::write(l, t)) v.push_back(bytes_of(t));
    }
    sim::TestFlash flash(3);
    tk::PlaceLog log;
    if (log.open(flash))
        for (std::uint32_t i = 0; i < 60; ++i)
            (void)log.add({{418781000, -876298000}, 1798301040 + i * 40, 0});
    v.emplace_back(flash.bytes.begin(), flash.bytes.begin() + 1200);
    sim::TestFlash kept(2);
    tk::FlashRecords records;
    if (records.open(kept)) (void)records.set("m/contacts", "a record", 8);
    v.emplace_back(kept.bytes.begin(), kept.bytes.begin() + 200);
    return v;
}
}  // namespace

const std::vector<fuzz::Target>& fuzz::targets() {
    static const std::vector<Target> all{
        {"saved-record", sealed_record, saved_seeds, saved_max},
        {"card-and-frame", card_and_frame, card_seeds, 300},
        {"chats", chats, chat_seeds, 2000},
        {"clock", clock_input, clock_seeds, 300},
        {"places", places_input, places_seeds, 400},
        {"map-files", map_files, map_seeds, 9000},
        {"streets", streets, street_seeds, 9000},
        {"web-answers", web_answers, answer_seeds, 6000},
        {"routes", routes, route_seeds, 9000},
        {"trackers", trackers, tracker_seeds, 1500},
        {"identity-card", identity_card, identity_seeds, identity_file::payload_max + 8},
        {"channel-keys", channel_keys, channel_key_seeds, 200},
        {"links", links, link_seeds, 400},
        {"tags", tags, tag_seeds, 400},
        {"protobufs", protobufs, data_seeds, 300},
        {"meshcore-packets", core_packet, core_packet_seeds, 260},
        {"meshcore-people", core_people, core_people_seeds, records::core_peers_max + 8},
        {"meshtastic-device", meshtastic_device, meshtastic_seeds, 600},
        {"meshcore-device", meshcore_device, meshcore_seeds, 600},
    };
    return all;
}
