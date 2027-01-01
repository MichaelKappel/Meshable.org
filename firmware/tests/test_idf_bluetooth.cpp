// The NimBLE contacts link (v0.1.243). The real idf_bluetooth.cpp is compiled
// into this test against tests/idf_stub/nimble_stub.hpp; the test plays the
// radio and the other device. First scripted runs of every path: pairing from
// both sides, sending over our own and over their connection, receiving, all
// refusals. Then random event orders and damaged data, with the promises the
// app relies on checked throughout:
//  - every accepted send gets exactly one result, in bounded time;
//  - Delivered is reported only when the other device accepted that message;
//  - nobody becomes a contact without a code accepted on that connection;
//  - only trusted contacts' messages arrive, and exactly as they were sent;
//  - no connection stays reserved after it closed.
#include "check.hpp"
#include "map_card.hpp"
#include "meshable/map/mover.hpp"
#include "meshable/map/viewer.hpp"
#include "town_map.hpp"
#include "../native-idf/main/idf_bluetooth.cpp"
#include <functional>
#include <set>
#include <string>

void stub_log(const char*, const char*, const char*) {}
extern "C" void ble_store_config_init(void) {}

namespace bt = meshable::native_bt;
namespace map = meshable::map;
using namespace meshable::contacts;
using ble_stub::Proc;
using ble_stub::world;
using Bytes = std::vector<std::uint8_t>;

namespace {
bt::IdfBluetooth radio;

ble_addr_t addr(std::uint8_t k) {
    return {0, {k, 0x22, 0x33, 0x44, 0x55, 0x66}};
}
Address address(std::uint8_t k) {
    return bt::from(addr(k));
}
Card card(std::uint8_t k, const char* name = "Friend") {
    Card c{};
    c.id[0] = k;
    c.model = Model::pager;
    c.firmware = {0, 1, 243};
    c.name.assign(name);
    c.settings.meshtastic = {1, 0, 0};
    return c;
}
Bytes wire(const Card& c) {
    std::uint8_t b[card_max];
    const auto n = encode(c, b, sizeof b);
    return {b, b + n};
}
Frame frame(const char* text, std::uint64_t id = 7) {
    Frame f{};
    f.id = id;
    f.text.assign(text);
    return f;
}
Bytes wire(const Frame& f) {
    std::uint8_t b[frame_max];
    const auto n = encode(f, b, sizeof b);
    return {b, b + n};
}

// ---- the controller and the other device --------------------------------------
void pump() {
    while (!world.events.empty()) {
        auto* e = world.events.front();
        world.events.erase(world.events.begin());
        e->queued = false;
        e->fn(e);
    }
}
void advance(std::uint32_t ms) {
    const auto end = world.now + ms;
    for (;;) {
        ble_npl_callout* next = nullptr;
        for (auto* c : world.callouts)
            if (c->armed && c->due <= end && (!next || c->due < next->due)) next = c;
        if (!next) break;
        world.now = std::max(world.now, next->due);
        next->armed = false;
        next->ev.fn(&next->ev);
        pump();
    }
    world.now = end;
}
int gap(ble_gap_event& e) {
    return bt::gap_event(&e, nullptr);
}
std::uint16_t next_handle = 1;
std::uint16_t open(int role, const ble_addr_t& peer) {
    // Handles run 0x0000-0x0EFF; 0 is skipped because this test uses it as "none".
    do {
        next_handle = static_cast<std::uint16_t>(next_handle % 0x0eff + 1);
    } while (world.links.count(next_handle));
    const auto h = next_handle;
    auto& l = world.links[h];
    l.desc.conn_handle = h;
    l.desc.role = static_cast<std::uint8_t>(role);
    l.desc.peer_id_addr = peer;
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_CONNECT;
    e.connect.conn_handle = h;
    world.adv = false;
    gap(e);
    return h;
}
std::uint16_t connected() {  // the connection the adapter asked for opens
    world.connecting = false;
    return open(BLE_GAP_ROLE_MASTER, world.target);
}
void connect_failed() {
    world.connecting = false;
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_CONNECT;
    e.connect.status = BLE_HS_ETIMEOUT;
    gap(e);
}
void encrypt(std::uint16_t h, bool ok = true, bool authenticated = true) {
    auto& d = world.links[h].desc;
    d.sec_state.encrypted = d.sec_state.bonded = ok;
    d.sec_state.authenticated = ok && authenticated;
    if (ok) world.bonds.insert(ble_stub::key(d.peer_id_addr));
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_ENC_CHANGE;
    e.enc_change.conn_handle = h;
    e.enc_change.status = ok ? 0 : BLE_HS_ETIMEOUT;
    gap(e);
}
void passkey(std::uint16_t h, std::uint32_t code, std::uint8_t action = BLE_SM_IOACT_NUMCMP) {
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_PASSKEY_ACTION;
    e.passkey.conn_handle = h;
    e.passkey.params.action = action;
    e.passkey.params.numcmp = code;
    gap(e);
}
int repeat_pairing(std::uint16_t h) {
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_REPEAT_PAIRING;
    e.repeat_pairing.conn_handle = h;
    return gap(e);
}
// Answers the oldest unfinished procedure on `h`; false if there is none.
struct Peer {
    Bytes card_bytes = wire(card(9));
    bool has_service = true, has_card = true, has_inbox = true;
    std::uint16_t mtu = 247;
    std::vector<Bytes> written;
};
void complete(const ble_stub::Pending& p, std::uint16_t status, Peer& peer) {
    const ble_gatt_error ok{0, 0}, done{BLE_HS_EDONE, 0}, bad{status, 0};
    switch (p.kind) {
        case Proc::mtu:
            reinterpret_cast<ble_gatt_mtu_fn*>(p.fn)(p.conn, status ? &bad : &ok, peer.mtu,
                                                     nullptr);
            break;
        case Proc::service: {
            auto* fn = reinterpret_cast<ble_gatt_disc_svc_fn*>(p.fn);
            const ble_gatt_svc s{10, 20};
            if (!status && peer.has_service) fn(p.conn, &ok, &s, nullptr);
            fn(p.conn, status ? &bad : &done, nullptr, nullptr);
            break;
        }
        case Proc::chars: {
            auto* fn = reinterpret_cast<ble_gatt_chr_fn*>(p.fn);
            auto give = [&](const ble_uuid128_t& u, std::uint16_t h) {
                ble_gatt_chr c{};
                c.val_handle = h;
                c.uuid.u128 = u;
                fn(p.conn, &ok, &c, nullptr);
            };
            if (!status) {
                if (peer.has_card) give(bt::card_uuid, 11);
                if (peer.has_card) give(bt::hello_uuid, 12);
                if (peer.has_inbox) give(bt::inbox_uuid, 13);
            }
            fn(p.conn, status ? &bad : &done, nullptr, nullptr);
            break;
        }
        case Proc::read: {
            auto* fn = reinterpret_cast<ble_gatt_attr_fn*>(p.fn);
            if (!status)
                for (std::size_t at = 0; at < peer.card_bytes.size(); at += 20) {
                    os_mbuf om{{peer.card_bytes.begin() + static_cast<std::ptrdiff_t>(at),
                                peer.card_bytes.begin() + static_cast<std::ptrdiff_t>(std::min(
                                                              at + 20, peer.card_bytes.size()))}};
                    ble_gatt_attr a{p.attr, static_cast<std::uint16_t>(at), &om};
                    if (fn(p.conn, &ok, &a, nullptr) != 0) return;
                }
            fn(p.conn, status ? &bad : &done, nullptr, nullptr);
            break;
        }
        case Proc::write: {
            if (!status) peer.written.push_back(p.bytes);
            ble_gatt_attr a{p.attr, 0, nullptr};
            reinterpret_cast<ble_gatt_attr_fn*>(p.fn)(p.conn, status ? &bad : &ok, &a, nullptr);
            break;
        }
    }
}
bool answer(std::uint16_t h, Peer& peer, std::uint16_t status = 0) {
    for (auto it = world.pending.begin(); it != world.pending.end(); ++it)
        if (it->conn == h) {
            const auto p = *it;
            world.pending.erase(it);
            complete(p, status, peer);
            return true;
        }
    return false;
}
void answer_all(std::uint16_t h, Peer& peer) {
    while (answer(h, peer)) {
    }
}
void close(std::uint16_t h) {
    Peer nobody;
    while (answer(h, nobody, BLE_HS_ENOTCONN)) {
    }
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_DISCONNECT;
    e.disconnect.conn = world.links[h].desc;
    world.links.erase(h);
    gap(e);
}
bool closing(std::uint16_t h) {
    const auto it = world.links.find(h);
    return it != world.links.end() && it->second.terminating;
}
// The other device as GATT client: 0 card, 1 hello, 2 inbox.
int access(std::uint16_t h, int which, int op, Bytes& data) {
    os_mbuf om{data};
    ble_gatt_access_ctxt ctxt{static_cast<std::uint8_t>(op), &om};
    const auto& c = world.services[0].characteristics[which];
    const int rc = c.access_cb(h, 0, &ctxt, c.arg);
    data = om.bytes;
    return rc;
}
int put(std::uint16_t h, int which, Bytes data) {
    return access(h, which, BLE_GATT_ACCESS_OP_WRITE_CHR, data);
}
void advert(const ble_addr_t& from, bool marked, const std::string& name, int dbm = -70) {
    Bytes d;
    if (marked) {
        d = {17, 0x07};
        d.insert(d.end(), bt::pairing_uuid.value, bt::pairing_uuid.value + 16);
    }
    if (!name.empty()) {
        d.push_back(static_cast<std::uint8_t>(name.size() + 1));
        d.push_back(0x09);
        d.insert(d.end(), name.begin(), name.end());
    }
    ble_gap_event e{};
    e.type = BLE_GAP_EVENT_DISC;
    e.disc = {from, d.data(), static_cast<std::uint8_t>(d.size()), static_cast<std::int8_t>(dbm)};
    gap(e);
}

std::vector<Event> events() {
    std::vector<Event> out;
    Event e{};
    while (radio.poll(e))
        out.push_back(e);
    return out;
}
bool only(EventKind k, Failure f = Failure::none) {
    const auto v = events();
    return v.size() == 1 && v[0].kind == k && v[0].failure == f;
}
bool none() {
    return events().empty();
}
unsigned reserved() {
    unsigned n = 0;
    for (const auto& c : bt::conns)
        n += c.kind != bt::Kind::free;
    return n;
}

void fresh(std::vector<Address> trusted = {}) {
    world.stop_rc = 0;
    radio.stop();
    events();
    world = {};
    CHECK(radio.start());
    bt::on_sync();
    CHECK(only(EventKind::started));
    CHECK(radio.publish(card(1, "Me")) && radio.trust(trusted.data(), trusted.size()));
    pump();
}
void set_pairing(bool on) {
    CHECK(radio.discover(on));
    pump();
}

// ---- scripted -------------------------------------------------------------------
void start_and_stop() {
    Card c = card(1);
    CHECK(!radio.publish(c) && !radio.discover(true) && !radio.send(address(9), frame("x"), 1));
    std::uint8_t r[4];
    CHECK(!radio.random(r, 4));  // no start value yet, and no radio to make one
    // The chip's source is stuck at start: Bluetooth can still help later.
    CHECK(!meshable::native_random::seed_at_start() && !radio.random(r, 4));
    CHECK(bootloader_random_stub::enabled == 1 && !bootloader_random_stub::on);
    world.init_rc = 1;
    CHECK(!radio.start());
    world.init_rc = 0;
    world.svcs_rc = 1;
    CHECK(!radio.start() && world.deinits == 1);
    world.svcs_rc = 0;
    CHECK(radio.start() && radio.start() && world.inits == 3);
    CHECK(!radio.random(r, 4));  // the radio is not running yet
    world.addr_rc = 1;
    bt::on_sync();
    CHECK(only(EventKind::start_failed));
    world.addr_rc = 0;
    bt::on_sync();
    const auto v = events();
    CHECK(v.size() == 1 && v[0].kind == EventKind::started && v[0].peer.bytes[0] == 1);
    CHECK(!radio.random(r, 4));  // still stuck: refused, not made up
    sdk_random_stub::counting = true;
    CHECK(radio.random(r, 4) && !radio.random(nullptr, 4) && world.adv);
    // Security set-up: numeric comparison, secure connections, bonding, and
    // every characteristic encrypted and authenticated.
    CHECK(ble_hs_cfg.sm_mitm && ble_hs_cfg.sm_sc && ble_hs_cfg.sm_bonding);
    CHECK(ble_hs_cfg.sm_io_cap == BLE_SM_IO_CAP_DISP_YES_NO);
    const auto* ch = world.services[0].characteristics;
    CHECK(ch[0].flags & BLE_GATT_CHR_F_READ_AUTHEN && ch[0].flags & BLE_GATT_CHR_F_READ_ENC);
    for (int i = 1; i < 3; ++i)
        CHECK(ch[i].flags & BLE_GATT_CHR_F_WRITE_AUTHEN && ch[i].flags & BLE_GATT_CHR_F_WRITE_ENC);
    CHECK(!ch[3].uuid && ch[0].min_key_size == 16);
    radio.stop();
    radio.stop();
    // v0.1.247: random numbers go on without the radio. Until then a LoRa
    // message written with Bluetooth off had no number and was never sent.
    std::uint8_t again[4];
    CHECK(world.callouts.empty() && radio.random(r, 4) && radio.random(again, 4) &&
          std::memcmp(r, again, 4) != 0);
    // A host that will not stop is never started twice.
    CHECK(radio.start());
    bt::on_sync();
    world.stop_rc = BLE_HS_EBUSY;
    const auto inits = world.inits;
    radio.stop();
    CHECK(!radio.start() && world.inits == inits && !radio.discover(true));
    bt::state = bt::State::on;  // the test's restart
    world.stop_rc = 0;
}

void advertising_and_finding() {
    fresh();
    CHECK(world.adv && !world.scan && !world.adv_marker && world.adv_name.empty());
    CHECK(!(world.adv_flags & BLE_HS_ADV_F_DISC_GEN));  // not discoverable outside pairing
    set_pairing(true);
    CHECK(world.scan && world.adv_marker && world.adv_name == "Me" &&
          (world.adv_flags & BLE_HS_ADV_F_DISC_GEN));
    advert(addr(9), false, "Other product");
    CHECK(none());
    advert(addr(9), true, "");  // marker first, the name in the scan response
    CHECK(none());
    advert(addr(9), false, "Ana");
    auto v = events();
    // Somebody seen before they opened for pairing must be told of again (v0.1.264).
    CHECK(!world.once_each);
    CHECK(v.size() == 1 && v[0].kind == EventKind::found && v[0].name.view() == "Ana" &&
          v[0].peer == address(9));
    advert(addr(9), true, "Ana");
    CHECK(none());                                          // once
    advert(addr(8), true, std::string("A\x01") + "b");      // control characters
    advert(addr(8), true, std::string(name_max + 1, 'x'));  // too long
    CHECK(none());
    advert({0, {1, 2, 3, 4, 5, 6}}, true, "Self");
    CHECK(none());
    for (std::uint8_t k = 20; k < 40; ++k)
        advert(addr(k), true, "Crowd");
    CHECK(events().size() <= 8);  // bounded
    set_pairing(false);
    CHECK(!world.scan && !world.adv_marker && world.adv_name.empty());
}

// Warmer, colder (v0.1.265): one contact is listened for while somebody asks.
void how_near() {
    fresh({address(9)});
    const auto ask = [] {
        const int dbm = radio.nearness(address(9));
        pump();
        return dbm;
    };
    CHECK(!world.scan && ask() == 0 && world.scan && !world.adv_marker);
    advert(addr(9), false, "", -61);
    CHECK(ask() == -61);
    advert(addr(8), true, "Ana", -30);  // somebody else, and nobody is told of them
    CHECK(ask() == -61 && none());
    advert(addr(9), false, "", -48);
    CHECK(ask() == -48);
    advance(3500);
    CHECK(ask() == -48);
    advance(1500);
    CHECK(ask() == 0);  // too long ago
    // A connection stops the search, and it goes on afterwards.
    CHECK(radio.send(address(9), frame("beep"), 5));
    pump();
    REQUIRE(world.connecting && !world.scan);
    connect_failed();
    pump();
    CHECK(world.scan);
    (void)events();
    advance(3500);
    CHECK(none());
    pump();
    CHECK(!world.scan);
    // Pairing meanwhile searches for itself.
    (void)ask();
    set_pairing(true);
    advance(4000);
    CHECK(none());
    pump();
    CHECK(world.scan);
    set_pairing(false);
    CHECK(!world.scan);
    radio.stop();
    CHECK(radio.nearness(address(9)) == 0);
}

void pairing_we_connect() {
    fresh();
    set_pairing(true);
    world.bonds.insert(ble_stub::key(addr(9)));  // left over from before
    CHECK(radio.pair(address(9)));
    pump();
    CHECK(world.connecting && !world.scan && !world.bonds.count(ble_stub::key(addr(9))));
    const auto h = connected();
    CHECK(world.secured == std::vector<std::uint16_t>{h});
    passkey(h, 123456);
    auto v = events();
    CHECK(v.size() == 1 && v[0].kind == EventKind::code && v[0].value == 123456);
    CHECK(radio.confirm(address(9), true));
    pump();
    CHECK(world.answers.size() == 1 && world.answers[0].second);
    encrypt(h);
    Peer peer;
    answer_all(h, peer);
    v = events();
    CHECK(v.size() == 1 && v[0].kind == EventKind::paired && v[0].card == card(9));
    CHECK(peer.written.size() == 1 && peer.written[0] == wire(card(1, "Me")));
    CHECK(closing(h));
    close(h);
    CHECK(none() && reserved() == 0 && world.bonds.count(ble_stub::key(addr(9))));
}

void pairing_they_connect() {
    fresh();
    Bytes data;
    const auto stranger = open(BLE_GAP_ROLE_SLAVE, addr(9));
    CHECK(closing(stranger) && reserved() == 0);  // not in pairing mode
    close(stranger);
    set_pairing(true);
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(9));
    CHECK(!closing(h) && repeat_pairing(h) == BLE_GAP_REPEAT_PAIRING_RETRY);
    CHECK(put(h, 1, wire(card(9))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);  // no code yet
    passkey(h, 42);
    CHECK(only(EventKind::code));
    CHECK(radio.confirm(address(9), true));
    pump();
    encrypt(h);
    CHECK(access(h, 0, BLE_GATT_ACCESS_OP_READ_CHR, data) == 0 && data == wire(card(1, "Me")));
    CHECK(put(h, 1, {1, 2, 3}) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
    CHECK(put(h, 2, wire(frame("too early"))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    CHECK(put(h, 1, wire(card(9))) == 0 && only(EventKind::paired));
    CHECK(put(h, 1, wire(card(9))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);  // once
    close(h);
    CHECK(none() && world.bonds.count(ble_stub::key(addr(9))));
}

// v0.1.243: a bond alone never makes a contact.
void old_bond_is_not_a_pairing() {
    fresh();
    set_pairing(true);
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(9));
    encrypt(h);  // resumes an old bond: no code was shown
    CHECK(put(h, 1, wire(card(9))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    CHECK(closing(h) && only(EventKind::pair_failed, Failure::security));
    close(h);
    CHECK(none() && !world.bonds.count(ble_stub::key(addr(9))));
    CHECK(radio.pair(address(9)));
    pump();
    const auto o = connected();
    encrypt(o);
    CHECK(closing(o) && only(EventKind::pair_failed, Failure::security));
    close(o);
    CHECK(!world.bonds.count(ble_stub::key(addr(9))) && reserved() == 0);
}

void pairing_failures() {
    struct Case {
        const char* name;
        std::function<void(std::uint16_t, Peer&)> run;
        Failure why;
    };
    auto accept = [](std::uint16_t h) {
        passkey(h, 5);
        CHECK(only(EventKind::code));
        CHECK(radio.confirm(address(9), true));
        pump();
    };
    const Case cases[] = {
        {"we reject the code",
         [](std::uint16_t h, Peer&) {
             passkey(h, 5);
             CHECK(only(EventKind::code));
             CHECK(radio.confirm(address(9), false));
             pump();
             CHECK(!world.answers.back().second);
         },
         Failure::rejected},
        {"encryption fails", [&](std::uint16_t h, Peer&) { accept(h), encrypt(h, false); },
         Failure::security},
        {"no comparison", [&](std::uint16_t h, Peer&) { accept(h), encrypt(h, true, false); },
         Failure::security},
        {"not a Meshable",
         [&](std::uint16_t h, Peer& p) {
             accept(h), encrypt(h);
             p.has_service = false;
             answer_all(h, p);
         },
         Failure::invalid},
        {"no card",
         [&](std::uint16_t h, Peer& p) {
             accept(h), encrypt(h);
             p.has_card = false;
             answer_all(h, p);
         },
         Failure::invalid},
        {"bad card",
         [&](std::uint16_t h, Peer& p) {
             accept(h), encrypt(h);
             p.card_bytes = {1, 2, 3};
             answer_all(h, p);
         },
         Failure::invalid},
        {"huge card",
         [&](std::uint16_t h, Peer& p) {
             accept(h), encrypt(h);
             p.card_bytes.assign(600, 'x');
             answer_all(h, p);
         },
         Failure::invalid},
        {"they refuse our card",
         [&](std::uint16_t h, Peer& p) {
             accept(h), encrypt(h);
             for (int i = 0; i < 4; ++i)
                 CHECK(answer(h, p));
             CHECK(answer(h, p, BLE_HS_ERR_ATT_BASE + BLE_ATT_ERR_INSUFFICIENT_AUTHOR));
         },
         Failure::rejected},
        {"too slow", [](std::uint16_t, Peer&) { advance(40000); }, Failure::timeout},
        {"link lost", [](std::uint16_t h, Peer&) { close(h); }, Failure::link_lost},
    };
    for (const auto& c : cases) {
        fresh();
        set_pairing(true);
        CHECK(radio.pair(address(9)));
        pump();
        const auto h = connected();
        Peer peer;
        c.run(h, peer);
        if (world.links.count(h)) {
            CHECK(closing(h));
            close(h);
        }
        const bool ok = only(EventKind::pair_failed, c.why);
        if (!ok) std::printf("case: %s\n", c.name);
        CHECK(ok && reserved() == 0 && !bt::outgoing);
        CHECK(!world.bonds.count(ble_stub::key(addr(9))));  // no bond left behind
        CHECK(world.scan && world.adv);                     // and pairing mode carries on
    }
    // Never connected; and the controller refusing at once.
    fresh();
    set_pairing(true);
    CHECK(radio.pair(address(9)));
    pump();
    connect_failed();
    CHECK(only(EventKind::pair_failed, Failure::out_of_range) && reserved() == 0);
    world.connect_rc = BLE_HS_ENOMEM;
    CHECK(radio.pair(address(9)));
    pump();
    CHECK(only(EventKind::pair_failed, Failure::out_of_range) && reserved() == 0);
    world.connect_rc = 0;
    // A second pairing while one is under way.
    CHECK(radio.pair(address(9)) && radio.pair(address(8)));
    pump();
    CHECK(only(EventKind::pair_failed, Failure::busy));
    // The time limit cancels a connection attempt that then opens anyway.
    advance(40000);
    const auto h = connected();
    CHECK(closing(h) && only(EventKind::pair_failed, Failure::timeout));
    close(h);
    CHECK(none() && reserved() == 0);
    // Codes are refused outside pairing, and other methods always.
    fresh({address(9)});
    const auto t = open(BLE_GAP_ROLE_SLAVE, addr(9));
    CHECK(repeat_pairing(t) == BLE_GAP_REPEAT_PAIRING_IGNORE);
    passkey(t, 7);
    CHECK(none() && closing(t) && !world.answers.back().second);
}

void sending() {
    fresh({address(9)});
    Peer peer;
    CHECK(radio.send(address(9), frame("hello"), 71));
    pump();
    auto h = connected();
    encrypt(h);
    answer_all(h, peer);
    auto v = events();
    CHECK(v.size() == 1 && v[0].kind == EventKind::delivered && v[0].value == 71);
    CHECK(peer.written.size() == 1 && peer.written[0] == wire(frame("hello")));
    close(h);
    CHECK(none() && reserved() == 0);
    // A small MTU uses the long write, with the same bytes.
    peer.mtu = 23;
    peer.written.clear();
    const std::string longer(text_max, 'm');
    CHECK(radio.send(address(9), frame(longer.c_str()), 72));
    pump();
    h = connected();
    encrypt(h);
    for (int i = 0; i < 3; ++i)
        CHECK(answer(h, peer));
    CHECK(!world.pending.empty() && world.pending.front().long_write);
    answer_all(h, peer);
    CHECK(only(EventKind::delivered) && peer.written[0] == wire(frame(longer.c_str())));
    close(h);
    // Every refusal and what the user is told.
    const std::pair<int, Failure> refusals[] = {
        {BLE_ATT_ERR_INSUFFICIENT_AUTHOR, Failure::rejected},
        {BLE_ATT_ERR_INSUFFICIENT_RES, Failure::busy},
        {BLE_ATT_ERR_INSUFFICIENT_ENC, Failure::security},
        {BLE_ATT_ERR_UNLIKELY, Failure::invalid}};
    for (const auto& [att, why] : refusals) {
        CHECK(radio.send(address(9), frame("x"), 80));
        pump();
        h = connected();
        encrypt(h);
        for (int i = 0; i < 3; ++i)
            CHECK(answer(h, peer));
        CHECK(answer(h, peer, static_cast<std::uint16_t>(BLE_HS_ERR_ATT_BASE + att)));
        CHECK(only(EventKind::not_delivered, why));
        close(h);
        CHECK(none() && reserved() == 0);
    }
    // Out of range, no inbox, no buffer, GATT busy, too slow.
    CHECK(radio.send(address(9), frame("x"), 81));
    pump();
    connect_failed();
    CHECK(only(EventKind::not_delivered, Failure::out_of_range));
    auto run = [&](Failure why, const std::function<void(std::uint16_t)>& f) {
        CHECK(radio.send(address(9), frame(longer.c_str()), 82));
        pump();
        const auto c = connected();
        f(c);
        if (world.links.count(c)) {
            CHECK(closing(c));
            close(c);
        }
        CHECK(only(EventKind::not_delivered, why) && reserved() == 0);
        world.no_mbuf = false;
        world.gattc_rc = 0;
        peer = {};
        peer.mtu = 23;
    };
    run(Failure::invalid, [&](std::uint16_t c) {
        encrypt(c);
        peer.has_inbox = false;
        answer_all(c, peer);
    });
    run(Failure::busy, [&](std::uint16_t c) {
        encrypt(c);
        world.no_mbuf = true;
        answer_all(c, peer);
    });
    run(Failure::busy, [&](std::uint16_t c) {
        world.gattc_rc = BLE_HS_ENOMEM;
        encrypt(c);
    });
    run(Failure::timeout, [&](std::uint16_t c) {
        encrypt(c);
        advance(20000);
    });
    // One at a time.
    CHECK(radio.send(address(9), frame("a"), 90) && radio.send(address(9), frame("b"), 91));
    pump();
    v = events();
    CHECK(v.size() == 1 && v[0].value == 91 && v[0].failure == Failure::busy);
    connect_failed();
    CHECK(only(EventKind::not_delivered, Failure::out_of_range));
}

void receiving_and_replying() {
    fresh({address(9)});
    Peer peer;
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(9));
    encrypt(h);
    Bytes none_read;
    CHECK(access(h, 0, BLE_GATT_ACCESS_OP_READ_CHR, none_read) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    CHECK(put(h, 2, wire(frame("hi", 5))) == 0);
    auto v = events();
    CHECK(v.size() == 1 && v[0].kind == EventKind::received && v[0].frame.text.view() == "hi" &&
          v[0].peer == address(9));
    CHECK(put(h, 2, {9, 9}) == BLE_ATT_ERR_UNLIKELY);
    CHECK(put(h, 2, Bytes(frame_max + 65, 'x')) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
    CHECK(put(77, 2, wire(frame("hi"))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    // A full queue refuses, so the sender knows and tries again.
    for (int i = 0; i < 8; ++i)
        CHECK(put(h, 2, wire(frame("fill"))) == 0);
    CHECK(put(h, 2, wire(frame("dropped"))) == BLE_ATT_ERR_INSUFFICIENT_RES);
    CHECK(events().size() == 8);
    // Our reply goes back over their connection, twice, and leaves it open.
    for (std::uint32_t token : {100u, 101u}) {
        world.mtu_already = token == 101;
        CHECK(radio.send(address(9), frame("reply"), token));
        pump();
        CHECK(!world.connecting);
        answer_all(h, peer);
        v = events();
        CHECK(v.size() == 1 && v[0].kind == EventKind::delivered && v[0].value == token);
        CHECK(!closing(h) && !bt::outgoing);
    }
    // No longer trusted: refused at once.
    CHECK(radio.trust(nullptr, 0));
    pump();
    CHECK(put(h, 2, wire(frame("hi"))) == BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    close(h);
    CHECK(none() && reserved() == 0);
}

// v0.1.243: on a link they opened, an answer that comes after our time limit
// used to be taken for the answer to the next message.
void late_answer_is_not_the_next_messages() {
    fresh({address(9)});
    Peer peer;
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(9));
    encrypt(h);
    CHECK(radio.send(address(9), frame("first"), 1));
    pump();
    for (int i = 0; i < 3; ++i)
        CHECK(answer(h, peer));  // the write is out, unanswered
    advance(20000);
    CHECK(only(EventKind::not_delivered, Failure::timeout) && closing(h));
    CHECK(radio.send(address(9), frame("second"), 2));
    pump();
    CHECK(only(EventKind::not_delivered, Failure::busy));  // told at once, not lost
    CHECK(answer(h, peer));                                // the late answer to "first"
    CHECK(none());
    close(h);
    CHECK(none() && reserved() == 0);
    CHECK(radio.send(address(9), frame("second"), 3));
    pump();
    const auto o = connected();
    encrypt(o);
    answer_all(o, peer);
    CHECK(only(EventKind::delivered));
}

// v0.1.243 (found by the random orders below): a contact who pairs again on a
// connection we are sending over. The message gets its result, its late
// answers are ignored, and the pairing completes.
void pairing_again_during_a_send() {
    fresh({address(9)});
    set_pairing(true);
    Peer peer;
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(9));
    encrypt(h);
    CHECK(radio.send(address(9), frame("one"), 1));
    pump();
    answer_all(h, peer);
    CHECK(only(EventKind::delivered));
    CHECK(radio.send(address(9), frame("two"), 2));
    pump();
    CHECK(answer(h, peer));
    passkey(h, 77);
    const auto v = events();
    CHECK(v.size() == 2 && v[0].kind == EventKind::not_delivered && v[0].value == 2 &&
          v[1].kind == EventKind::code);
    answer_all(h, peer);
    CHECK(none() && peer.written.size() == 1);
    CHECK(radio.confirm(address(9), true));
    pump();
    encrypt(h);
    CHECK(put(h, 1, wire(card(9))) == 0 && only(EventKind::paired));
    close(h);
    CHECK(none() && reserved() == 0);
}

// v0.1.243: connections that never become useful are closed.
void idle_connections_are_closed() {
    fresh({address(9)});
    set_pairing(true);
    const auto a = open(BLE_GAP_ROLE_SLAVE, addr(50)), b = open(BLE_GAP_ROLE_SLAVE, addr(51)),
               c = open(BLE_GAP_ROLE_SLAVE, addr(9));
    CHECK(!world.adv && reserved() == 3);  // nobody else can connect now
    encrypt(c);                            // a contact, secured: may stay
    advance(30000);
    passkey(b, 9);  // pairing under way: the user gets the full time again
    CHECK(only(EventKind::code));
    advance(20000);
    CHECK(closing(a) && !closing(b) && !closing(c));
    CHECK(only(EventKind::pair_failed, Failure::timeout));
    close(a);
    CHECK(world.adv);
    advance(30000);
    CHECK(closing(b) && !closing(c));
    close(b);
    CHECK(only(EventKind::pair_failed, Failure::timeout));
    advance(600000);
    CHECK(!closing(c) && reserved() == 1);
    // Nothing left to watch: the timer sleeps.
    for (auto* t : world.callouts)
        CHECK(!t->armed);
}

void forgetting() {
    fresh({address(9)});
    world.bonds.insert(ble_stub::key(addr(9)));
    CHECK(radio.forget(address(9)));
    pump();
    CHECK(world.bonds.empty());
    Address many[ContactBook::capacity + 1];
    CHECK(!radio.trust(many, ContactBook::capacity + 1));
    unsigned accepted = 0;
    for (int i = 0; i < 10; ++i)
        accepted += radio.discover(false);
    CHECK(accepted == 6);  // a full command queue says so
    pump();
}

// v0.1.247: the start value is read while the chip's noise source is on, which
// needs no radio, and is enough for everything after it.
void random_numbers_from_the_start() {
    static bool noise_on;
    noise_on = false;
    sdk_random_stub::during_read = [] { noise_on = bootloader_random_stub::on; };
    const auto enabled = bootloader_random_stub::enabled;
    CHECK(meshable::native_random::seed_at_start() && noise_on && !bootloader_random_stub::on);
    sdk_random_stub::during_read = nullptr;
    CHECK(bootloader_random_stub::enabled == enabled + 1 &&
          bootloader_random_stub::disabled == bootloader_random_stub::enabled);
    std::uint8_t a[32], b[32];
    const auto calls = sdk_random_stub::calls;
    CHECK(meshable::native_random::fill(a, sizeof a, false) &&
          meshable::native_random::fill(b, sizeof b, false) && std::memcmp(a, b, sizeof a) != 0);
    CHECK(sdk_random_stub::calls == calls);  // the chip's register is not asked without a source
    CHECK(meshable::native_random::fill(a, sizeof a, true) && sdk_random_stub::calls == calls + 1);
}

// ---- random orders ---------------------------------------------------------------
struct Rng {
    std::uint64_t s;
    unsigned below(unsigned n) noexcept {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<unsigned>(s % n);
    }
};

void random_orders(std::uint64_t seed, unsigned steps) {
    fresh({address(1), address(2)});
    Rng r{seed};
    Peer peer;
    std::uint32_t token = 1000;
    std::map<std::uint32_t, std::uint32_t> waiting;  // token -> when it was sent
    std::set<std::string> accepted;                  // texts whose write was answered with success
    std::map<std::uint32_t, std::string> text_of;
    std::set<std::uint16_t> compared;  // connections where we accepted a code
    std::multiset<std::string> sent_to_us;
    unsigned delivered = 0, paired = 0, received = 0, wrong = 0, undecided = 0;
    bool pairing_on = false;
    unsigned paired_allowed = 0;
    for (unsigned step = 0; step < steps; ++step) {
        std::vector<std::uint16_t> up;
        for (const auto& [h, l] : world.links)
            up.push_back(h);
        const auto pick = [&]() -> std::uint16_t {
            return up.empty() ? 0 : up[r.below(static_cast<unsigned>(up.size()))];
        };
        const std::uint8_t who = static_cast<std::uint8_t>(1 + r.below(4));  // 1, 2 trusted
        switch (r.below(18)) {
            case 0:
            case 1: {
                const auto t = ++token;
                const auto text = "m" + std::to_string(t);
                if (radio.send(address(who), frame(text.c_str()), t)) {
                    waiting[t] = world.now;
                    text_of[t] = text;
                }
                break;
            }
            case 2:
                pairing_on = r.below(3) != 0;
                (void)radio.discover(pairing_on);
                break;
            case 3:
                (void)radio.pair(address(who));
                break;
            case 4:
                if (world.links.size() < 3) open(BLE_GAP_ROLE_SLAVE, addr(who));
                break;
            case 5:
                if (world.connecting) {
                    if (r.below(4))
                        connected();
                    else
                        connect_failed();
                }
                break;
            case 6:
                if (const auto h = pick()) encrypt(h, r.below(6) != 0, r.below(8) != 0);
                break;
            case 7:
                if (const auto h = pick()) passkey(h, r.below(1000000), r.below(6) ? 4 : 1);
                break;
            case 8:
                if (const auto h = pick()) {
                    const bool yes = r.below(4) != 0;
                    const auto n = world.answers.size();
                    (void)radio.confirm(bt::from(world.links[h].desc.peer_id_addr), yes);
                    pump();
                    if (world.answers.size() > n && world.answers.back().second)
                        compared.insert(world.answers.back().first);
                }
                break;
            case 9:
            case 10:
            case 11:
            case 12:
                if (const auto h = pick()) {
                    const auto n = peer.written.size();
                    peer.mtu = r.below(2) ? 23 : 247;
                    if (r.below(30) == 0) peer.card_bytes.resize(r.below(60));
                    const auto status = static_cast<std::uint16_t>(
                        r.below(12) ? 0 : BLE_HS_ERR_ATT_BASE + 1 + r.below(20));
                    paired_allowed += compared.count(h);
                    answer(h, peer, status);
                    if (peer.written.size() > n)
                        if (const auto f = decode_frame(peer.written.back().data(),
                                                        peer.written.back().size()))
                            accepted.insert(std::string(f->text.view()));
                    if (r.below(10) == 0) peer = {};
                }
                break;
            case 13:
                if (const auto h = pick()) {
                    const auto text = "in" + std::to_string(step);
                    Bytes b = wire(frame(text.c_str()));
                    if (r.below(4) == 0) b[r.below(static_cast<unsigned>(b.size()))] ^= 0x41;
                    const auto from = world.links[h].desc.peer_id_addr;
                    const bool trusted = from.val[0] <= 2;
                    const auto f = decode_frame(b.data(), b.size());
                    if (put(h, 2, b) == 0) {
                        if (!trusted || !f) ++wrong;
                        if (f) sent_to_us.insert(std::string(f->text.view()));
                    }
                }
                break;
            case 14:
                if (const auto h = pick()) {
                    const bool ok = compared.count(h) != 0;
                    if (put(h, 1, wire(card(who))) == 0 && !ok) ++wrong;
                    paired_allowed += ok;
                }
                break;
            case 15:
                if (const auto h = pick(); h && (closing(h) || r.below(4) == 0)) {
                    close(h);
                    compared.erase(h);
                }
                break;
            case 16:
                advance(r.below(8000));
                break;
            default: {
                Bytes junk(r.below(32));
                for (auto& b : junk)
                    b = static_cast<std::uint8_t>(r.below(256));
                ble_gap_event e{};
                e.type = BLE_GAP_EVENT_DISC;
                e.disc = {addr(who), junk.data(), static_cast<std::uint8_t>(junk.size()), -70};
                gap(e);
                break;
            }
        }
        pump();
        for (const auto& e : events()) {
            if (e.kind == EventKind::delivered || e.kind == EventKind::not_delivered) {
                if (!waiting.erase(e.value)) ++wrong;  // a second result, or for nothing
                if (e.kind == EventKind::delivered) {
                    ++delivered;
                    if (!accepted.count(text_of[e.value])) ++wrong;  // never accepted there
                }
            } else if (e.kind == EventKind::paired) {
                ++paired;
            } else if (e.kind == EventKind::received) {
                ++received;
                const auto it = sent_to_us.find(std::string(e.frame.text.view()));
                if (it == sent_to_us.end())
                    ++wrong;
                else
                    sent_to_us.erase(it);
            }
        }
        // Connections the adapter gave up on do close.
        for (const auto h : up)
            if (closing(h) && r.below(5) == 0) {
                close(h);
                compared.erase(h);
            }
        for (const auto& [t, at] : waiting)
            if (world.now - at > 60000 && world.links.empty() && !world.connecting) ++undecided;
    }
    // Everything ends: attempts fail, links close, all results are in.
    pump();
    while (world.connecting || !world.links.empty()) {
        if (world.connecting) connect_failed();
        while (!world.links.empty())
            close(world.links.begin()->first);
        pump();
    }
    for (const auto& e : events())
        if (e.kind == EventKind::delivered || e.kind == EventKind::not_delivered)
            if (!waiting.erase(e.value)) ++wrong;
    CHECK(wrong == 0);
    CHECK(undecided == 0 && waiting.empty());
    CHECK(paired <= paired_allowed);
    CHECK(reserved() == 0 && !bt::outgoing);
    CHECK(delivered > 0 && received > 0);
    if (seed == 1)
        std::printf("random: %u delivered, %u paired, %u received\n", delivered, paired, received);
}
}  // namespace

// ---- a stream for maps (v0.1.258) ---------------------------------------------------
// The other device: the same packets, seen from its side.
ble_l2cap_event at_channel(int type) {
    ble_l2cap_event e{};
    e.type = type;
    auto& c = ble_stub::channel;
    e.connect = {0, c.conn, &c};
    e.disconnect = {c.conn, &c};
    e.accept = {c.conn, bt::stream_packet, &c};
    e.receive = {c.conn, &c, nullptr};
    e.tx_unstalled = {c.conn, &c, 0};
    return e;
}
void end_channel() {
    auto& c = ble_stub::channel;
    if (!c.open && !c.connecting) return;
    const bool was_open = c.open;
    c.open = c.connecting = false;
    if (was_open) {
        auto e = at_channel(BLE_L2CAP_EVENT_COC_DISCONNECTED);
        c.cb(&e, nullptr);
    } else {
        auto e = at_channel(BLE_L2CAP_EVENT_COC_CONNECTED);
        e.connect.status = BLE_HS_ENOTCONN;
        c.cb(&e, nullptr);
    }
    os_mbuf_free_chain(c.rx);
    os_mbuf_free_chain(c.tx);
    auto sent = std::move(c.sent);  // on the air already
    c = {};
    c.sent = std::move(sent);
}
// They come: true if they are let in.
bool come(std::uint16_t h) {
    auto& c = ble_stub::channel;
    if (c.open || c.connecting) return false;
    c = {};
    c.conn = h;
    c.cb = ble_stub::server;
    auto e = at_channel(BLE_L2CAP_EVENT_COC_ACCEPT);
    if (c.cb(&e, nullptr) != 0) return false;
    c.open = true;
    e = at_channel(BLE_L2CAP_EVENT_COC_CONNECTED);
    c.cb(&e, nullptr);
    return true;
}
void let_in() {  // the adapter's own request is accepted
    auto& c = ble_stub::channel;
    REQUIRE(c.connecting);
    c.connecting = false;
    c.open = true;
    auto e = at_channel(BLE_L2CAP_EVENT_COC_CONNECTED);
    c.cb(&e, nullptr);
}
// The lane at the other end of the adapter's channel.
struct Far final : map::Lanes {
    std::uint16_t link{};
    Bytes got;  // out of the packets that came, not read yet
    bool ended{}, there{};
    unsigned largest{4000};
    void attend() noexcept override {}
    void wait(unsigned) noexcept override {}
    bool open(unsigned i) noexcept override { return i == 0 && there; }
    // Takes what the adapter sent and lets it send more.
    void move() {
        auto& c = ble_stub::channel;
        while (!c.sent.empty()) {
            const auto p = c.sent.front();
            c.sent.pop_front();
            CHECK(p.size() == bt::stream_packet);
            const std::size_t n = p[0] | p[1] << 8;
            CHECK(n && n <= bt::stream_load);
            got.insert(got.end(), p.begin() + 2, p.begin() + 2 + static_cast<std::ptrdiff_t>(n));
        }
        if (!c.open || c.granted || got.size() > 8000) return;
        if (c.tx) {
            c.sent.push_back(c.tx->bytes);
            os_mbuf_free_chain(c.tx);
            c.tx = nullptr;
            c.stalled = false;
            auto e = at_channel(BLE_L2CAP_EVENT_COC_TX_UNSTALLED);
            c.cb(&e, nullptr);
        } else {
            c.granted = 1;
        }
    }
    int read(unsigned, void* out, std::size_t n) noexcept override {
        move();
        n = std::min({n, got.size(), std::size_t{largest}});
        std::copy_n(got.begin(), n, static_cast<std::uint8_t*>(out));
        got.erase(got.begin(), got.begin() + static_cast<std::ptrdiff_t>(n));
        return n ? static_cast<int>(n) : ble_stub::channel.open ? 0 : -1;
    }
    int write(unsigned, const void* data, std::size_t n) noexcept override {
        auto& c = ble_stub::channel;
        if (!c.open) return -1;
        if (!c.rx) return 0;  // never without a buffer: NimBLE would end the channel
        n = std::min({n, std::size_t{bt::stream_load}, std::size_t{largest}});
        auto* om = c.rx;
        c.rx = nullptr;
        om->bytes.assign(bt::stream_packet, 0);
        om->bytes[0] = static_cast<std::uint8_t>(n);
        om->bytes[1] = static_cast<std::uint8_t>(n >> 8);
        std::memcpy(om->bytes.data() + 2, data, n);
        auto e = at_channel(BLE_L2CAP_EVENT_COC_DATA_RECEIVED);
        e.receive.sdu_rx = om;
        c.cb(&e, nullptr);
        return static_cast<int>(n);
    }
    void close(unsigned) noexcept override {
        there = false;
        got.clear();
        end_channel();
    }
    bool dial() noexcept override {
        got.clear();
        return there = come(link);
    }
};
struct Side {
    sim::MapCard card;
    map::Share share;
    std::uint64_t now{1000};
    Side() { share.card_in(); }
    void step() {
        now += 20;
        if (!share.take(now)) return;
        share.work(card);
        share.done();
        CHECK(card.closed());
    }
};
void radio_moves() {
    pump();
    if (ble_stub::channel.closing) end_channel();
    pump();
}
unsigned buffers_out() {
    return bt::stream.buffers.all - bt::stream.buffers.free;
}
const Bytes& town() {
    static const Bytes b = town_map::bytes(town_map::dark);
    return b;
}
constexpr const char* town_path = "MESHABLE/MAPS/Old town.pmtiles";
map::Shelf shelf_of(sim::MapCard& card) {
    map::Viewer v;
    map::Shelf s;
    v.card_in();
    v.look();
    while (v.take()) {
        v.work(card);
        v.done();
    }
    v.shelf(s);
    return s;
}
std::uint16_t secured(std::uint8_t k) {
    const auto h = open(BLE_GAP_ROLE_SLAVE, addr(k));
    encrypt(h);
    return h;
}

void giving_a_map() {
    fresh({address(9), address(8)});
    CHECK(radio.has_lanes() && !radio.lanes({}, true));
    sdk_heap_stub::refuse = true;
    CHECK(!radio.lanes(address(9), true));
    sdk_heap_stub::refuse = false;
    // Nobody gets in before a map is given to them, and then only they.
    const auto h = secured(9), other = secured(8);
    CHECK(!come(h));
    auto* lanes = radio.lanes(address(9), true);
    REQUIRE(lanes);
    pump();
    CHECK(!come(other) && !lanes->open(0) && !lanes->dial());
    Side here, there;
    Far far;
    far.link = h;
    here.card.files[town_path] = town();
    here.share.give(*lanes, shelf_of(here.card), false);
    there.share.ask(far);
    const auto run = [&](auto done) {
        for (int i = 0; i < 6000 && !done(); ++i) {
            here.step();
            radio_moves();
            there.step();
            radio_moves();
        }
        return done();
    };
    using Phase = map::Share::Phase;
    REQUIRE(run([&] { return there.share.report().phase == Phase::done; }));
    REQUIRE(there.share.offers_size() == 1);
    for (const unsigned largest : {4000u, 700u, 1u << 20}) {
        far.largest = largest;
        there.card.files.clear();
        there.share.fetch(far, there.share.offers()[0]);
        REQUIRE(run([&] { return there.share.report().phase == Phase::done; }));
        CHECK(there.card.files[town_path] == town());
    }
    // The connection breaks in the middle: they come again and go on.
    there.card.files.clear();
    there.share.fetch(far, there.share.offers()[0]);
    REQUIRE(run([&] { return there.share.report().at > town().size() / 3; }));
    far.ended = true;
    end_channel();
    close(h);
    far.link = secured(9);
    REQUIRE(run([&] { return there.share.report().phase == Phase::done; }));
    CHECK(there.card.files[town_path] == town());
    // A message goes both ways over the same connection meanwhile.
    CHECK(radio.send(address(9), frame("hello"), 5));
    pump();
    Peer peer;
    answer_all(far.link, peer);
    CHECK(only(EventKind::delivered) && !closing(far.link));
    here.share.stop();
    here.step();
    radio.end_lanes();
    radio_moves();
    CHECK(!come(far.link) && bt::stream.flow.load() == bt::Flow::closed);
    CHECK(buffers_out() == 0 && !closing(far.link));  // they opened it, they close it
    close(far.link);
    close(other);
    CHECK(reserved() == 0);
}

void getting_a_map() {
    fresh({address(9)});
    auto* lanes = radio.lanes(address(9), false);
    REQUIRE(lanes);
    Side here, there;
    there.card.files[town_path] = town();
    // The other device gives: its lanes are `far`, which waits for the adapter.
    struct Waiting final : map::Lanes {
        Far far;
        void attend() noexcept override {
            auto& c = ble_stub::channel;
            if (c.connecting) {
                let_in();
                far.got.clear();
                far.there = true;
            }
        }
        bool open(unsigned i) noexcept override { return far.open(i); }
        int read(unsigned i, void* o, std::size_t n) noexcept override { return far.read(i, o, n); }
        int write(unsigned i, const void* d, std::size_t n) noexcept override {
            return far.write(i, d, n);
        }
        // Says that nothing more comes; what was sent is read all the same.
        void close(unsigned) noexcept override {
            far.there = false;
            end_channel();
        }
        void wait(unsigned) noexcept override {}
        bool dial() noexcept override { return false; }
    } waiting;
    there.share.give(waiting, shelf_of(there.card), false);
    here.share.ask(*lanes);
    std::uint16_t link = 0;
    const auto run = [&](auto done) {
        for (int i = 0; i < 9000 && !done(); ++i) {
            here.step();
            radio_moves();
            if (world.connecting) {
                CHECK(std::memcmp(world.target.val, addr(9).val, 6) == 0);
                link = connected();
                encrypt(link);
            }
            there.step();
            radio_moves();
        }
        return done();
    };
    using Phase = map::Share::Phase;
    REQUIRE(run([&] { return here.share.report().phase == Phase::done; }));
    REQUIRE(here.share.offers_size() == 1);
    here.share.fetch(*lanes, here.share.offers()[0]);
    REQUIRE(run([&] { return here.share.report().phase == Phase::done; }));
    CHECK(here.card.files[town_path] == town() && link && !closing(link));
    // It breaks: another connection, and on from there.
    here.card.files.clear();
    here.share.fetch(*lanes, here.share.offers()[0]);
    REQUIRE(run([&] { return here.share.report().at > town().size() / 2; }));
    end_channel();
    close(link);
    CHECK(world.adv);
    const auto first = link;
    REQUIRE(run([&] { return here.share.report().phase == Phase::done; }));
    CHECK(here.card.files[town_path] == town() && link != first);
    // While a message is being sent to them, over the same connection.
    CHECK(radio.send(address(9), frame("thanks"), 6));
    pump();
    Peer peer;
    answer_all(link, peer);
    CHECK(only(EventKind::delivered) && !closing(link));
    here.share.stop();
    here.step();
    radio.end_lanes();
    radio_moves();
    CHECK(closing(link));  // ours, and nothing needs it any more
    close(link);
    CHECK(reserved() == 0 && buffers_out() == 0);
    // They cannot be reached at all.
    lanes = radio.lanes(address(9), false);
    here.share.ask(*lanes);
    for (int i = 0; i < 9000 && here.share.report().phase != Phase::failed; ++i) {
        here.now += 80;
        here.step();
        pump();
        if (world.connecting) connect_failed();
    }
    CHECK(here.share.report().phase == Phase::failed &&
          here.share.report().trouble == map::Trouble::lost && reserved() == 0);
    CHECK(none());
    radio.end_lanes();
    pump();
}

// A tracker says "come for it" and closes the connection that carried these words: a
// channel over it would close too, so the adapter waits and brings its own (v0.1.264).
void their_connection_closes() {
    fresh({address(9)});
    auto h = secured(9);
    auto* lanes = radio.lanes(address(9), false);
    REQUIRE(lanes && lanes->dial());
    pump();
    CHECK(!ble_stub::channel.connecting && !world.connecting);
    close(h);
    pump();
    REQUIRE(world.connecting);
    h = connected();
    encrypt(h);
    pump();
    REQUIRE(ble_stub::channel.connecting && ble_stub::channel.conn == h);
    let_in();
    CHECK(lanes->open(0));
    // The file is there, they end the channel, and nobody here says a word: the
    // connection stays for the next file, but not for ever (v0.1.266).
    advance(600000);
    CHECK(!closing(h));
    end_channel();
    advance(30000);
    CHECK(!closing(h));
    lanes->close(0);
    pump();
    REQUIRE(lanes->dial());
    pump();
    let_in();
    advance(100000);
    CHECK(!closing(h) && lanes->open(0));
    end_channel();
    advance(55000);
    CHECK(closing(h));
    close(h);
    radio.end_lanes();
    radio_moves();
    CHECK(reserved() == 0);
}

// Somebody who breaks the rules of the packets, and NimBLE in trouble.
void stream_troubles() {
    fresh({address(9)});
    const auto h = secured(9);
    auto* lanes = radio.lanes(address(9), true);
    pump();
    const auto arrive = [](Bytes b) {
        auto& c = ble_stub::channel;
        REQUIRE(c.rx);
        auto* om = c.rx;
        c.rx = nullptr;
        om->bytes = std::move(b);
        auto e = at_channel(BLE_L2CAP_EVENT_COC_DATA_RECEIVED);
        e.receive.sdu_rx = om;
        c.cb(&e, nullptr);
    };
    Bytes full(bt::stream_packet, 7);
    full[0] = static_cast<std::uint8_t>(bt::stream_load);
    full[1] = bt::stream_load >> 8;
    for (const Bytes& bad : {Bytes{}, Bytes{1}, Bytes{1, 0, 5}, Bytes(bt::stream_packet, 0),
                             Bytes(bt::stream_packet, 0xff), Bytes(bt::stream_packet - 1, 1)}) {
        REQUIRE(come(h));
        arrive(bad);
        CHECK(ble_stub::channel.closing);
        radio_moves();
        char b[8];
        CHECK(lanes->open(0) && lanes->read(0, b, sizeof b) == -1 && lanes->write(0, b, 1) == -1);
        lanes->close(0);
        radio_moves();
        CHECK(!lanes->open(0));
    }
    // More than this side has read yet: they have to wait, nothing is lost.
    REQUIRE(come(h));
    unsigned packets = 0;
    while (ble_stub::channel.rx && packets < 100) {
        arrive(full);
        ++packets;
    }
    CHECK(packets == bt::stream_room / bt::stream_load);
    std::vector<std::uint8_t> all(40000);
    std::size_t n = 0;
    for (int got; (got = lanes->read(0, all.data() + n, 5000)) > 0;) {
        n += static_cast<std::size_t>(got);
        pump();
        if (ble_stub::channel.rx && packets < 14) {
            arrive(full);
            ++packets;
        }
    }
    CHECK(packets == 14 && n == packets * bt::stream_load);
    CHECK(std::count(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(n), 7) ==
          static_cast<std::ptrdiff_t>(n));
    // What was written before close() still goes out.
    Far far;
    far.link = h;
    far.there = true;
    REQUIRE(lanes->write(0, all.data(), 9000) == 9000);
    lanes->close(0);
    CHECK(!lanes->open(0));
    Bytes heard;
    for (int i = 0; i < 50 && !ble_stub::channel.closing; ++i) {
        pump();
        std::uint8_t b[4096];
        const int got = far.read(0, b, sizeof b);
        if (got > 0) heard.insert(heard.end(), b, b + got);
    }
    while (true) {
        std::uint8_t b[4096];
        const int got = far.read(0, b, sizeof b);
        if (got <= 0) break;
        heard.insert(heard.end(), b, b + got);
    }
    CHECK(heard == Bytes(all.begin(), all.begin() + 9000));
    radio_moves();
    CHECK(!lanes->open(0) && bt::stream.flow.load() == bt::Flow::waiting);
    // A packet NimBLE does not take, for each reason.
    for (const int rc : {BLE_HS_ENOMEM, BLE_HS_EBUSY, BLE_HS_EBADDATA, BLE_HS_ENOTCONN}) {
        REQUIRE(come(h));
        ble_stub::send_rc = rc;
        CHECK(lanes->write(0, "x", 1) == 1);
        pump();
        CHECK(ble_stub::channel.closing);
        radio_moves();
        lanes->close(0);
        radio_moves();
    }
    // Bluetooth is switched off in the middle, and the lane knows it.
    REQUIRE(come(h));
    CHECK(lanes->write(0, "x", 1) == 1);
    radio.stop();
    ble_stub::channel.open = false;
    os_mbuf_free_chain(ble_stub::channel.rx);
    os_mbuf_free_chain(ble_stub::channel.tx);
    ble_stub::channel = {};
    char b[4];
    CHECK(lanes->open(0) && lanes->read(0, b, 4) == -1 && lanes->write(0, b, 1) == -1);
    lanes->close(0);
    CHECK(!lanes->dial() && !radio.lanes(address(9), true));
    fresh({address(9)});
    CHECK(radio.lanes(address(9), true) != nullptr);
    pump();
    CHECK(buffers_out() == 0);
    REQUIRE(come(secured(9)));
    radio.end_lanes();
    pump();
    CHECK(ble_stub::channel.closing);
    radio_moves();
    CHECK(buffers_out() == 0);
}

int main() {
    start_and_stop();
    random_numbers_from_the_start();
    advertising_and_finding();
    how_near();
    pairing_we_connect();
    pairing_they_connect();
    old_bond_is_not_a_pairing();
    pairing_failures();
    sending();
    receiving_and_replying();
    late_answer_is_not_the_next_messages();
    pairing_again_during_a_send();
    idle_connections_are_closed();
    forgetting();
    giving_a_map();
    getting_a_map();
    their_connection_closes();
    stream_troubles();
    for (std::uint64_t seed = 1; seed <= 40; ++seed)
        random_orders(seed, 20000);
    return meshable_test::summary("idf_bluetooth");
}
