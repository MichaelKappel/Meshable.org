// Updating a device (v0.1.251): whole simulated devices start with records that
// older versions really saved (saved_before.hpp), directly and from an SD card.
// Nothing may be lost, asked again or silently changed, and an updated Pager
// and an updated T-Deck Plus must reach each other at once. The owner's devices
// ran v0.1.243 (Pager) and v0.1.237 (T-Deck Plus) when this was written.
#include "check.hpp"
#include "meshable/contacts/identity_store.hpp"
#include "phone_sim.hpp"
#include "saved_before.hpp"

using namespace sim;
using saved_before::bytes;

namespace {
void put_in(MemoryStore& store, const saved_before::Device& from) {
    store = MemoryStore{};
    for (const auto& r : from.records) {
        const auto b = bytes(r.hex);
        if (std::string(r.name) == "contacts") {
            store.bytes = b;
        } else if (std::string(r.name) == "meshkey") {
            REQUIRE(b.size() == store.secret.size());
            std::copy(b.begin(), b.end(), store.secret.begin());
            store.kept = true;
        } else {
            store.blobs[r.name] = b;
        }
    }
}

struct Pair {
    Air air;
    Ether ether;
    Phone pager{air, ether, 0x41, Model::pager}, deck{air, ether, 0x42, Model::tdeck_plus};
    Pair(const saved_before::Device& p, const saved_before::Device& d) {
        put_in(pager.store, p);
        put_in(deck.store, d);
        // Bluetooth keeps its bonds beside the records.
        pager.link.bonds = {deck.link.address};
        deck.link.bonds = {pager.link.address};
        pager.boot();
        deck.boot();
    }
    void run(std::uint64_t ms) { sim::run(pager, deck, ms); }
};

const Contact* friend_of(const Phone& p) {
    const auto& book = p.app->state().book;
    for (std::size_t i = 0; i < book.size(); ++i)
        if (book.at(i)->paired()) return book.at(i);
    return nullptr;
}

void nothing_lost(const saved_before::Device& from) {
    const bool on_pager = std::string(from.device) == "pager";
    const std::string use = from.use;
    Air air;
    Ether ether;
    Phone p{air, ether, static_cast<std::uint8_t>(on_pager ? 0x41 : 0x42),
            on_pager ? Model::pager : Model::tdeck_plus};
    put_in(p.store, from);
    const auto secret = p.store.secret;
    p.boot();
    run(p, p, 2000);
    const auto& s = p.app->state();
    // It starts where it was: no setup, the list, its name and its people.
    CHECK(p.app->view() == App::View::list && s.setup_done && s.has_identity);
    CHECK(s.name.view() == (on_pager ? "Ann" : "Ben"));
    CHECK(p.app->node_number() == (on_pager ? 0xa180fdc2u : 0xd681c2ebu));
    // On MeshCore the older versions listed the friend once more, by their key.
    Saved old{};
    REQUIRE(decode(p.store.bytes.data(), p.store.bytes.size(), old) == Load::ok);
    CHECK(s.book.size() == (use == "core" ? 2u : 1u) && old.book.size() == s.book.size());
    for (std::size_t i = 0; i < old.book.size(); ++i)
        CHECK(s.book.at(i)->card == old.book.at(i)->card &&
              s.book.at(i)->address == old.book.at(i)->address);
    const auto* c = friend_of(p);
    REQUIRE(c != nullptr);
    CHECK(c->card.name.view() == (on_pager ? "Ben" : "Ann") && c->paired());
    CHECK(c->card.node == (on_pager ? 0xd681c2ebu : 0xa180fdc2u));
    CHECK(p.shows(on_pager ? "Ben" : "Ann"));
    // The same networks, and LoRa on without being asked.
    CHECK(s.lora && s.settings.meshtastic.region == 1 &&
          s.settings.meshtastic.preset == meshtastic::long_fast);
    CHECK(s.meshcore == (use == "core") && s.relay);
    CHECK(p.app->lora_state() == App::Lora::on);
    CHECK((use == "core" ? p.core.running() : p.node.running()));
    if (use == "private" && on_pager) {
        CHECK(s.channel.name.view() == "Ann" && !s.channel.public_key() && !s.channel.aead);
    } else {
        CHECK(s.channel.public_key());
    }
    // The key other people know this device by.
    CHECK(p.store.secret == secret && p.store.kept);
    if (use == "core") {
        const auto& id = p.app->meshcore_key();
        CHECK(id[0] == (on_pager ? 0x6d : 0x9c) && id[1] == (on_pager ? 0x6e : 0x3a) &&
              id[2] == (on_pager ? 0x54 : 0xce) && id[3] == (on_pager ? 0xad : 0xaf));
        CHECK(p.app->channel_count() == (on_pager ? 1u : 0u));
        CHECK(!on_pager || p.shows("hiking"));
        // Who it met, and the way there, from "corepeers".
        CHECK(p.core.peers()[0].used() &&
              p.core.peers()[0].name.view() == (on_pager ? "Ben" : "Ann"));
    } else {
        CHECK(p.node.knows_key(c->card.node));  // from "meshpeers"
    }
    // Reading alone rewrites nothing.
    CHECK(p.store.saves == 0);
    // What this version saves, it reads back the same.
    std::uint8_t b[saved_max];
    const auto n = encode(s, b, sizeof b);
    Saved back{};
    REQUIRE(n && decode(b, n, back) == Load::ok);
    CHECK(back.name == s.name && back.book.size() == s.book.size() && back.channel == s.channel &&
          back.settings == s.settings && back.relay == s.relay);
}

// Updated devices of the same and of different ages write to each other over
// LoRa with Bluetooth off.
void reach_each_other(int pager_version, int deck_version, const char* use) {
    Pair w(saved_before::device(pager_version, "pager", use),
           saved_before::device(deck_version, "deck", use));
    auto &a = w.pager, &b = w.deck;
    for (auto* p : {&a, &b}) {
        home(*p);
        if (!p->shows("Turn Bluetooth on")) CHECK(p->choose("Turn Bluetooth off"));
    }
    w.run(3000);
    const bool core = std::string(use) == "core";
    if (!core) {
        // The Pager's own network came through the update whole: its join code
        // brings the other device in.
        const auto& s = a.app->state();
        Join j{};
        j.meshtastic = s.settings.meshtastic;
        j.key = Join::Key::included;
        j.channel = s.channel;
        char url[300];
        const auto n = join_url(j, url, sizeof url);
        REQUIRE(n > 0);
        CHECK(b.app->offer_join({url, n}) && b.choose("Join"));
        home(b);
        CHECK(b.app->state().channel == s.channel);
        w.run(3000);
    }
    const auto write = [&](Phone& from, Phone& to, const char* who, const char* text) {
        home(from);
        CHECK(from.choose(who) && from.choose("Message"));
        from.type(text);
        from.key(Key::select);
        w.run(30000);
        CHECK(reads(to, text));
        CHECK(last(from) && last(from)->status == Status::delivered);
    };
    // On MeshCore the friend is still listed twice; the entry without the mark
    // is the one LoRa made ("!" says that the paired card is out of date).
    write(a, b, core ? "BE Ben  " : "BE Ben", "from the pager");
    write(b, a, core ? "AN Ann  " : "AN Ann", "from the deck");
    if (!core) return;
    // One Bluetooth message each way, and there is one friend on each list.
    for (auto* p : {&a, &b}) {
        home(*p);
        CHECK(p->choose("Turn Bluetooth on"));
    }
    w.run(1000);
    write(a, b, "BE Ben !", "nearby again");
    write(b, a, "AN Ann", "so am I");
    for (auto* p : {&a, &b}) {
        const auto& book = p->app->state().book;
        CHECK(book.size() == 1 && book.at(0)->paired() && book.at(0)->card.has_meshcore_key());
        CHECK(p->app->chat().count(book.at(0)->card.id) == 4);
    }
}

// The same records on an SD card, which holds them in one file.
struct Card {
    MemoryStore base;
    IdentityStore store{base};
};
void from_a_card(const saved_before::Device& from) {
    std::vector<std::uint8_t> payload;
    for (const auto& r : from.records) {
        const auto b = bytes(r.hex);
        const std::string name = r.name;
        payload.push_back(static_cast<std::uint8_t>(name.size()));
        payload.insert(payload.end(), name.begin(), name.end());
        payload.push_back(static_cast<std::uint8_t>(b.size()));
        payload.push_back(static_cast<std::uint8_t>(b.size() >> 8));
        payload.insert(payload.end(), b.begin(), b.end());
    }
    REQUIRE(identity_file::well_formed(payload.data(), payload.size()));
    static Card card;
    card.store.card_in(IdentityStore::CardRead::ok, payload.data(), payload.size(), 7);
    card.store.switch_identity();
    Air air;
    Ether ether;
    FakeLink link(air, 0x41);
    AirRadio mt, mc;
    mt.ether = mc.ether = &ether;
    meshable::mesh::Node node{mt};
    meshable::mesh::CoreNode core{mc};
    App app(link, card.store, Model::pager, Version{0, 1, 251}, pager_keys);
    app.attach_lora(&node);
    app.attach_meshcore(&core);
    app.set_first_run_setup(true);
    std::uint64_t now = 1000;
    app.show();
    for (int i = 0; i < 100; ++i)
        app.service(now += 20);
    CHECK(card.store.identity() == Identity::card && app.view() == App::View::list);
    CHECK(app.state().name.view() == (std::string(from.device) == "pager" ? "Ann" : "Ben") &&
          app.state().book.size() == (std::string(from.use) == "core" ? 2u : 1u));
    CHECK(app.lora_state() == App::Lora::on && !card.store.dirty());
}
}  // namespace

int main() {
    for (const auto& d : saved_before::devices()) {
        const auto before = meshable_test::failures;
        nothing_lost(d);
        from_a_card(d);
        if (meshable_test::failures != before)
            std::printf("  in: v0.1.%d %s %s\n", d.version, d.device, d.use);
    }
    for (const char* use : {"core", "private"})
        reach_each_other(243, 237, use);
    reach_each_other(243, 243, "core");
    reach_each_other(250, 243, "core");
    return meshable_test::summary("upgrade");
}
