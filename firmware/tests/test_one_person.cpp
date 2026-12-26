// One person is listed once (v0.1.251). LoRa hears a device before its card is
// known, so it is listed by number or key; pairing, a join code or a Bluetooth
// message then tells which device it is. The two entries become one and keep
// the messages, the unsent words and the place on the screen. And every message
// is shown once, however often and over which network it comes, and as often as
// it was written.
#include "check.hpp"
#include "phone_sim.hpp"

using namespace sim;

namespace {
std::vector<std::string> people(const Phone& p) {
    std::vector<std::string> out;
    const auto& book = p.app->state().book;
    for (std::size_t i = 0; i < book.size(); ++i)
        out.emplace_back(book.at(i)->card.name.view());
    return out;
}
// Ann (Pager) and Ben (T-Deck Plus), out of setup and in reach of each other.
struct Two {
    Air air;
    Ether ether;
    Phone a{air, ether, 0x41, Model::pager}, b{air, ether, 0x42, Model::tdeck_plus};
    Two() {
        start(a, "Ann");
        start(b, "Ben");
    }
    static void start(Phone& p, const char* name) {
        p.tick(10);
        p.key(Key::select);
        p.type(name);
        p.key(Key::select);
        CHECK(p.choose("US"));
        p.key(Key::select);
        home(p);
    }
    void run(std::uint64_t ms) { sim::run(a, b, ms); }
    void on_meshcore() {
        for (auto* p : {&a, &b})
            use_meshcore(*p, "USA");
        run(3000);
        for (auto* p : {&a, &b})
            CHECK(p->app->state().meshcore && p->core.running());
        // Each says who they are, as the clock of a real mesh would let them.
        for (auto* p : {&a, &b}) {
            CHECK(p->choose("My network and tags") && p->choose("People nearby") &&
                  p->choose("Announce me now"));
            home(*p);
            run(5000);
        }
    }
    void bluetooth(bool on) {
        for (auto* p : {&a, &b}) {
            home(*p);
            CHECK(p->choose(on ? "Turn Bluetooth on" : "Turn Bluetooth off"));
        }
        run(500);
    }
};
// Opens the chat with entry `i` of the book.
void open(Phone& p, std::size_t i) {
    home(p);
    const auto& app = *p.app;
    const std::size_t channels = app.channel_count() + 1;
    for (int k = 0; k < 40; ++k)
        p.key(Key::up);
    for (std::size_t k = 0; k < channels + i; ++k)
        p.key(Key::down);
    p.key(Key::select);
    if (app.view() == App::View::contact) CHECK(p.choose("Message"));
    CHECK(app.view() == App::View::chat);
}
void send(Phone& p, const char* text) {
    p.type(text);
    p.key(Key::select);
}

// Paired while both used Meshtastic, then both changed to MeshCore: the card
// each has of the other holds no MeshCore key. The first Bluetooth message
// brings it.
void paired_before_meshcore() {
    Two w;
    CHECK(pair(w.a, w.b));
    w.bluetooth(false);
    w.on_meshcore();
    CHECK(people(w.a) == (std::vector<std::string>{"Ben", "Ben"}));
    // Ann writes to the one MeshCore knows, and leaves words unsent there.
    open(w.a, 1);
    send(w.a, "over meshcore");
    w.run(30000);
    CHECK(reads(w.b, "over meshcore") && last(w.a)->status == Status::delivered);
    w.a.type("not sent yet");
    CHECK(w.a.shows("not sent yet"));
    // Ben writes over Bluetooth, while Ann looks at that chat.
    w.bluetooth(true);
    open(w.a, 1);
    CHECK(w.a.shows("not sent yet"));
    open(w.b, 0);
    send(w.b, "over bluetooth");
    w.run(3000);
    CHECK(people(w.a) == std::vector<std::string>{"Ben"});
    CHECK(w.a.app->view() == App::View::chat && w.a.shows("over meshcore") &&
          w.a.shows("over bluetooth") && w.a.shows("not sent yet"));
    const auto& ben = *w.a.app->state().book.at(0);
    CHECK(ben.paired() && ben.card.meshcore_key == w.b.app->meshcore_key() &&
          ben.heard_on(Network::meshcore));
    // Ben learned nothing yet: he has only heard Ann over MeshCore.
    CHECK(people(w.b) == (std::vector<std::string>{"Ann", "Ann"}));
    w.a.key(Key::select);  // the words that waited
    w.run(3000);
    CHECK(people(w.b) == std::vector<std::string>{"Ann"} && reads(w.b, "not sent yet"));
    // Without Bluetooth the same person is now reached over MeshCore.
    w.bluetooth(false);
    open(w.a, 0);
    send(w.a, "far away");
    w.run(30000);
    CHECK(reads(w.b, "far away") && last(w.a)->status == Status::delivered);
    CHECK(people(w.a).size() == 1 && people(w.b).size() == 1);
    // And it stays so after a restart.
    w.a.boot();
    CHECK(people(w.a) == std::vector<std::string>{"Ben"} &&
          w.a.app->state().book.at(0)->card.has_meshcore_key());
}

// The place on the list stays with the row it was on.
void the_place_on_the_list() {
    for (const int row : {0, 1, 2}) {
        Two w;
        CHECK(pair(w.a, w.b));
        w.on_meshcore();
        home(w.a);
        for (int k = 0; k < 40; ++k)
            w.a.key(Key::up);
        for (int k = 0; k < 1 + row; ++k)
            w.a.key(Key::down);
        CHECK(people(w.a).size() == 2);
        open(w.b, 0);
        send(w.b, "hello");
        w.run(3000);
        CHECK(people(w.a).size() == 1);
        // Marked: Ben, Ben again, or the row below them.
        CHECK(w.a.shows(row < 2 ? "> BE Ben" : "> Pair a nearby device"));
    }
}

// Known by key from MeshCore, then paired.
void met_on_meshcore_first() {
    Two w;
    w.on_meshcore();
    CHECK(people(w.a) == std::vector<std::string>{"Ben"} && !w.a.app->state().book.at(0)->paired());
    open(w.a, 0);
    send(w.a, "do we know each other");
    w.run(30000);
    CHECK(reads(w.b, "do we know each other"));
    CHECK(pair(w.a, w.b));  // one contact each
    for (auto* p : {&w.a, &w.b}) {
        const auto& c = *p->app->state().book.at(0);
        CHECK(c.paired() && c.card.has_meshcore_key() && c.heard_on(Network::meshcore));
        open(*p, 0);
        CHECK(p->shows("do we know each other"));
    }
}

// Known by number from Meshtastic, then paired, or joined by a code.
void met_on_meshtastic_first() {
    Two w;
    w.run(20000);
    CHECK(w.a.choose("My network and tags") && w.a.choose("People nearby") && w.a.choose("Ben") &&
          w.a.choose("Message"));
    send(w.a, "seen you around");
    w.run(30000);
    CHECK(reads(w.b, "seen you around"));
    CHECK(people(w.a).size() == 1 && people(w.b).size() == 1);
    const auto id = w.b.app->state().book.at(0)->card.id;
    CHECK(id == heard_id(w.a.app->node_number()));
    CHECK(pair(w.a, w.b));
    CHECK(w.b.app->state().book.at(0)->card.id == w.a.app->state().id);
    open(w.b, 0);
    CHECK(w.b.shows("seen you around"));
}

// Sixteen people, one of them known only by key: they can still be paired.
void a_full_list() {
    Two w;
    w.on_meshcore();
    Saved s = w.a.app->state();
    for (std::uint8_t i = 0; s.book.size() < ContactBook::capacity; ++i) {
        Card c{};
        c.id.fill(static_cast<std::uint8_t>(i + 1));
        c.name.assign("Someone");
        CHECK(s.book.put_remote(c) == ContactBook::Put::added);
    }
    w.a.store.bytes.assign(saved_max, 0);
    w.a.store.bytes.resize(encode(s, w.a.store.bytes.data(), saved_max));
    w.a.boot();
    CHECK(people(w.a).size() == ContactBook::capacity);
    CHECK(!pair(w.a, w.b));  // says "one contact each", which Ann has not
    CHECK(people(w.a).size() == ContactBook::capacity);
    CHECK(w.a.app->state().book.at(0)->paired() && people(w.a)[0] == "Ben");

    // Somebody else still finds no place, and is told so.
    Two t;
    s = t.a.app->state();
    for (std::uint8_t i = 0; s.book.size() < ContactBook::capacity; ++i) {
        Card c{};
        c.id.fill(static_cast<std::uint8_t>(i + 1));
        c.name.assign("Someone");
        CHECK(s.book.put_remote(c) == ContactBook::Put::added);
    }
    t.a.store.bytes.assign(saved_max, 0);
    t.a.store.bytes.resize(encode(s, t.a.store.bytes.data(), saved_max));
    t.a.boot();
    CHECK(people(t.a).size() == ContactBook::capacity);
    for (auto* p : {&t.a, &t.b})
        CHECK(p->choose("Turn Bluetooth on"));
    t.run(100);
    for (auto* p : {&t.a, &t.b})
        CHECK(p->choose("Pair a nearby device"));
    t.run(App::settle_ms + 200);
    CHECK(t.a.app->stage() == App::Stage::code);
    for (auto* p : {&t.a, &t.b})
        p->key(Key::character, 'y');
    t.run(200);
    CHECK(t.a.shows("Contacts are full (16)."));
    CHECK(t.a.link.bonds.empty() && people(t.a).size() == ContactBook::capacity &&
          !t.a.app->state().book.find(t.b.app->state().id));
}

// Doubles saved by an older version become one when the device starts, also
// when both networks had heard the person.
void saved_doubles() {
    Two w;
    w.on_meshcore();
    Saved s = w.a.app->state();
    CHECK(s.book.size() == 1);
    Card known = s.book.at(0)->card;
    known.id = w.b.app->state().id;
    known.node = w.b.app->node_number();
    Card number{};
    number.id = heard_id(known.node);
    number.node = known.node;
    number.name.assign("!12345678");
    CHECK(s.book.put(w.b.link.address, known) == ContactBook::Put::added);
    CHECK(s.book.put_remote(number) == ContactBook::Put::added && s.book.size() == 3);
    CHECK(s.book.find(known.id)->heard == 0);
    w.a.store.bytes.assign(saved_max, 0);
    w.a.store.bytes.resize(encode(s, w.a.store.bytes.data(), saved_max));
    w.a.store.saves = 0;
    w.a.boot();
    CHECK(people(w.a) == std::vector<std::string>{"Ben"} && w.a.app->state().book.at(0)->paired());
    CHECK(w.a.app->state().book.at(0)->heard_on(Network::meshcore));
    CHECK(w.a.store.saves >= 1);
    w.a.store.saves = 0;
    w.a.boot();
    CHECK(people(w.a).size() == 1 && w.a.store.saves == 0);
}

// A key that is known is only replaced by pairing again, and a device without
// a key of its own names none.
void a_known_key_stays() {
    Two w;
    w.on_meshcore();
    CHECK(pair(w.a, w.b));
    const auto key = w.b.app->meshcore_key();
    Event e{};
    e.kind = EventKind::received;
    e.peer = w.b.link.address;
    e.frame.id = 77;
    e.frame.text.assign("not my key");
    e.frame.meshcore_key.fill(9);
    w.a.link.push(e);
    w.run(100);
    CHECK(reads(w.a, "not my key"));
    CHECK(w.a.app->state().book.at(0)->card.meshcore_key == key);

    Two t;
    CHECK(pair(t.a, t.b));
    open(t.a, 0);
    send(t.a, "meshtastic only");
    t.run(3000);
    CHECK(reads(t.b, "meshtastic only"));
    CHECK(!t.b.app->state().book.at(0)->card.has_meshcore_key());
}

std::size_t times(const Phone& p, const char* text) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < p.app->chat().size(); ++i) {
        const auto& e = *p.app->chat().at(i);
        n += e.direction == Direction::incoming && e.text.view() == text;
    }
    return n;
}
// Until v0.1.250 the same words within two minutes were taken for a copy: "ok"
// written twice arrived once, and both were called delivered.
void the_same_words_twice(bool core) {
    Two w;
    if (core) w.on_meshcore();
    CHECK(pair(w.a, w.b));
    for (const bool near : {true, false}) {
        if (!near) w.bluetooth(false);
        for (int i = 0; i < 2; ++i) {
            open(w.a, 0);
            send(w.a, near ? "ok" : "ok over there");
            w.run(near ? 3000 : 30000);
            CHECK(last(w.a)->status == Status::delivered);
        }
        CHECK(times(w.b, near ? "ok" : "ok over there") == 2);
    }
}
// Ben's receipts over LoRa are lost, and minutes later the message goes once
// more, over Bluetooth: it is the one he has.
void the_same_message_by_both_ways(bool core) {
    Two w;
    if (core) w.on_meshcore();
    CHECK(pair(w.a, w.b));
    open(w.a, 0);
    w.a.key(Key::back);
    for (int i = 0; i < 4 && !w.a.shows("Send by: All networks"); ++i)
        CHECK(w.a.choose("Send by:"));
    // Both at once: Bluetooth is faster, the LoRa copy comes after it.
    CHECK(w.a.choose("Message"));
    send(w.a, "both ways");
    w.run(30000);
    CHECK(times(w.b, "both ways") == 1 && last(w.a)->status == Status::delivered);
    CHECK(w.b.app->state().book.at(0)->heard_on(core ? Network::meshcore : Network::meshtastic));
    // LoRa first, Bluetooth five minutes later.
    auto& receipts = core ? w.b.mc_radio : w.b.mt_radio;
    w.a.link.in_range = false;
    receipts.mute = true;
    send(w.a, "first by radio");
    send(w.a, "other words");
    w.run(5 * 60000);
    CHECK(times(w.b, "first by radio") == 1 && times(w.b, "other words") == 1);
    CHECK(last(w.a)->status == Status::waiting);
    w.a.link.in_range = true;
    w.run(5 * 60000);
    CHECK(last(w.a)->status == Status::delivered);
    CHECK(times(w.b, "first by radio") == 1 && times(w.b, "other words") == 1);
    // Later still, by radio again: Bluetooth brought it and the receipt was lost.
    receipts.mute = false;
    send(w.a, "after that");
    w.run(30000);
    CHECK(times(w.b, "after that") == 1);
}

// The key goes along where the message stays one Bluetooth write, and within
// what older versions accept (they skip what they do not know).
void on_the_wire() {
    meshable::contacts::Frame f{};
    f.id = 5;
    f.sender.meshtastic = {1, meshtastic::long_fast, 0};
    f.meshcore_key.fill(7);
    std::uint8_t wire[frame_max + 40];
    for (std::size_t n = 1; n <= text_max; ++n) {
        CHECK(f.text.assign(std::string(n, 'x')));
        const auto size = encode(f, wire, sizeof wire);
        CHECK(size && size <= frame_max);
        const auto back = decode_frame(wire, size);
        REQUIRE(back.has_value());
        CHECK(back->text == f.text && back->sender == f.sender);
        CHECK(back->meshcore_time == f.meshcore_time);
        const bool fits = n + 34 <= text_max;
        CHECK((back->meshcore_key == f.meshcore_key) == fits &&
              (back->meshcore_key == decltype(f.meshcore_key){}) == !fits);
        // A smaller buffer holds the message without the key.
        CHECK(encode(f, wire, frame_max - text_max + n) == frame_max - text_max + n);
        CHECK(encode(f, wire, frame_max - text_max + n - 1) == 0);
    }
    // The number comes before the key: it takes less, and matters every time.
    f.meshcore_time = 0x12345678;
    for (std::size_t n = 150; n <= text_max; ++n) {
        CHECK(f.text.assign(std::string(n, 'x')));
        const auto size = encode(f, wire, sizeof wire);
        const auto back = decode_frame(wire, size);
        REQUIRE(back.has_value());
        CHECK(size <= frame_max && back->text == f.text &&
              back->meshcore_time == (n + 6 <= text_max ? 0x12345678u : 0u) &&
              (back->meshcore_key == f.meshcore_key) == (n + 40 <= text_max));
    }
    // Damaged: a wrong length, or twice.
    CHECK(f.text.assign("x"));
    f.meshcore_key = {};
    const auto size = encode(f, wire, sizeof wire);
    REQUIRE(size > 6 && wire[size - 6] == 5 && wire[size - 5] == 4);
    std::memcpy(wire + size, wire + size - 6, 6);
    CHECK(decode_frame(wire, size).has_value() && !decode_frame(wire, size + 6));
    wire[size - 5] = 3;
    CHECK(!decode_frame(wire, size - 1));
}
}  // namespace

int main() {
    paired_before_meshcore();
    the_place_on_the_list();
    met_on_meshcore_first();
    met_on_meshtastic_first();
    a_full_list();
    saved_doubles();
    a_known_key_stays();
    for (const bool core : {false, true}) {
        the_same_words_twice(core);
        the_same_message_by_both_ways(core);
    }
    on_the_wire();
    return meshable_test::summary("one person");
}
