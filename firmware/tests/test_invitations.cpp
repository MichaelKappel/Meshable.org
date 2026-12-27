// Private networks between whole simulated devices (v0.1.247): started with or
// without tamper protection, shared with a contact as an invitation, joined,
// left, and never sent where others could read the key. Also: which deliveries
// the chat may call certain.
#include "check.hpp"
#include "phone_sim.hpp"
#include <string>

using namespace sim;
namespace mtm = meshable::mesh::meshtastic;
namespace ui = meshable::ui;

namespace {
struct World {
    Air air;
    Ether ether;
    Phone pager{air, ether, 0x10, Model::pager}, deck{air, ether, 0x20, Model::tdeck_plus};

    void run(std::uint64_t ms) { sim::run(pager, deck, ms); }
    void home(Phone& p) { sim::home(p); }
    // First-run setup with a name; `region` as the picker shows it.
    void start(Phone& p, const char* name, const char* region) {
        p.tick(10);
        p.key(Key::select);
        CHECK(p.shows("> _") && p.shows("Or stay "));  // nothing to delete first
        p.type(name);
        p.key(Key::select);
        CHECK(p.choose(region));
        p.key(Key::select);
        CHECK(p.app->view() == App::View::list);
    }
    void pair() { CHECK(sim::pair(pager, deck)); }
    void both(const char* region = "US") {
        start(pager, "Alice", region);
        start(deck, "Bob", region);
    }
};

bool same_channel(const World& w) {
    return w.pager.app->state().channel == w.deck.app->state().channel;
}

// Alice (Pager) starts a protected network, invites Bob (T-Deck Plus, no NFC)
// over Bluetooth; he joins from the chat and they talk on it.
void protected_network_by_invitation() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    // Nothing to share yet: no such row on the contact page.
    CHECK(a.choose("BO Bob") && !a.shows("Invite to my network"));
    a.key(Key::back);
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    CHECK(a.shows("> Yes, for all Meshtastic devices") && !a.shows("2.8.1"));
    a.key(Key::down);
    CHECK(a.shows("> Yes, with tamper protection") && a.shows("Needs Meshtastic 2.8.1 or newer."));
    a.key(Key::select);
    const auto& ch = a.app->state().channel;
    CHECK(!ch.public_key() && ch.aead && ch.name.view() == "Alice");
    // On to inviting: the list, with the first contact highlighted.
    CHECK(a.app->view() == App::View::list && a.shows("> BO Bob") &&
          a.shows("Private network made. Open a contact to"));
    CHECK(a.choose("My network and tags") && a.shows("Tamper protection"));
    CHECK(a.shows_with("Channel: Alice", ui::ic::lock) && a.shows("protected"));
    a.key(Key::back);
    // The question comes first, and "No" is highlighted.
    CHECK(a.choose("BO Bob") && a.choose("Invite to my network"));
    CHECK(a.app->view() == App::View::invite && a.shows("Invite Bob?") && a.shows("> No"));
    CHECK(a.shows("It goes to them alone, encrypted."));
    a.key(Key::select);
    CHECK(a.app->view() == App::View::contact && a.app->chat().size() == 0);
    for (const char no : {'n', 'x'}) {
        CHECK(a.choose("Invite to my network"));
        a.key(Key::character, no);
        CHECK((a.app->view() == App::View::contact) == (no == 'n'));
        a.key(Key::back);
        if (a.app->view() == App::View::list) CHECK(a.choose("BO Bob"));
    }
    CHECK(a.app->view() == App::View::contact && a.app->chat().size() == 0);
    CHECK(a.choose("Invite to my network") && a.choose("Yes, send the invitation"));
    CHECK(a.app->view() == App::View::chat && a.shows("Invitation to my network"));
    CHECK(!a.shows("meshable.org"));  // the key is never on the screen
    const auto lora_before = a.node.stats().sent;
    w.run(200);
    CHECK(a.link.sends == 1 && last(a)->status == Status::delivered && last(a)->proven);
    CHECK(a.node.stats().sent == lora_before);  // Bluetooth only
    CHECK(a.shows_with("network", ui::ic::checks, ui::mk::ink_ok));
    // Bob sees who invites him and to what, before anything changes.
    CHECK(b.app->arrivals() == 1 && b.choose("AL Alice"));
    CHECK(b.shows("Join their network"));
    CHECK(b.choose("Message") && b.shows("Invitation to their network") &&
          b.shows("Enter: see their invitation"));
    b.key(Key::select);
    CHECK(b.app->view() == App::View::tag && b.shows("Join their network?") &&
          b.shows("From Alice") && b.shows("Network: Alice") &&
          b.shows("Private, with tamper protection."));
    CHECK(b.app->state().channel.public_key());
    CHECK(b.choose("Not now") && b.app->view() == App::View::contact &&
          b.app->state().channel.public_key());
    // The contact page still offers it (two taps on a touch screen).
    CHECK(b.choose("Join their network") && b.choose("Join"));
    CHECK(same_channel(w) && b.shows("Joined the network."));
    // Nothing left to join, there or in the chat.
    CHECK(b.choose("AL Alice") && !b.shows("Join their network"));
    CHECK(b.choose("Message") && !b.shows("see their invitation"));
    // It survives a restart, and both hear each other on the protected channel.
    b.boot();
    b.tick(10);
    CHECK(same_channel(w) && b.app->state().channel.aead);
    w.run(500);
    CHECK(a.mt_radio.p.frequency_hz == b.mt_radio.p.frequency_hz);
    w.home(a);
    CHECK(a.choose("Alice") && a.app->view() == App::View::chat);  // her channel
    CHECK(a.shows("Alice - private network") && a.shows("Private: only invited people can read"));
    a.type("sealed hello");
    a.key(Key::select);
    w.run(3000);
    CHECK(last(a)->status == Status::sent && !last(a)->proven);
    CHECK(a.shows_with("sealed hello", ui::ic::check, ui::mk::ink_muted));
    CHECK(last(b) && last(b)->text.view() == "Alice: sealed hello");
}

// Switching the protection of a running network: everyone needs a new
// invitation, and gets one that is offered although the name is the same.
void switching_protection() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    auto invite = [&] {
        w.home(a);
        CHECK(a.choose("BO Bob") && a.choose("Invite to my network") &&
              a.choose("Yes, send the invitation"));
        w.run(200);
        w.home(b);
        CHECK(b.choose("AL Alice"));
    };
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    CHECK(!a.app->state().channel.aead);
    invite();
    CHECK(b.choose("Join their network") && b.shows("Private network key included.") &&
          b.choose("Join") && same_channel(w));
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Tamper protection"));
    CHECK(a.app->state().channel.aead && !same_channel(w) && a.shows("Invite everyone again"));
    invite();
    CHECK(b.choose("Join their network") && b.shows("You leave Alice; its key is deleted.") &&
          b.choose("Join") && same_channel(w));
    // Leaving deletes the key, so it asks; "Stay" is highlighted.
    w.home(b);
    CHECK(b.choose("My network and tags") && b.choose("Go back to the public channel"));
    CHECK(b.shows("Leave Alice?") && b.shows("> Stay"));
    b.key(Key::select);
    CHECK(same_channel(w) && b.app->view() == App::View::network);
    CHECK(b.choose("Go back to the public channel"));
    b.key(Key::character, 'n');
    CHECK(same_channel(w));
    CHECK(b.choose("Go back to the public channel") && b.choose("Leave, use the public"));
    CHECK(b.app->state().channel == Channel{} && b.shows("Back on the public channel."));
    // The old invitation still opens the way back.
    w.home(b);
    CHECK(b.choose("AL Alice") && b.choose("Join their network") && b.choose("Join") &&
          same_channel(w));
}

// The owner's LoRa test (v0.1.247): Bluetooth off on both devices, one private
// message each way and a line to everyone. Until then nothing was sent at all:
// the message number came from the Bluetooth radio's random source.
void lora_without_bluetooth() {
    World w;
    w.both();
    auto &a = w.pager, &b = w.deck;
    CHECK(a.link.starts == 0 && b.link.starts == 0);  // setup needs no Bluetooth either
    CHECK(a.app->state().has_identity && a.app->state().name.view() == "Alice");
    w.pair();
    CHECK(a.choose("Turn Bluetooth off") && b.choose("Turn Bluetooth off"));
    CHECK(!a.link.on && !b.link.on);
    CHECK(a.choose("BO Bob") && a.choose("Message"));
    a.type("over lora");
    a.key(Key::select);
    // On its way means on its way: one attempt, and no "retrying" on the screen.
    for (int i = 0; i < 100 && last(a)->status != Status::delivered; ++i) {
        w.run(200);
        CHECK(last(a)->status == Status::sending || last(a)->status == Status::delivered);
        CHECK(!a.shows("retrying"));
    }
    CHECK(last(a)->attempts == 1);
    CHECK(last(a)->status == Status::delivered && last(a)->proven);
    REQUIRE(last(b));
    CHECK(last(b)->text.view() == "over lora");
    CHECK(b.choose("AL Alice") && b.choose("Message"));
    b.type("and back");
    b.key(Key::select);
    w.run(12000);
    CHECK(last(b)->status == Status::delivered && last(b)->proven);
    CHECK(last(a)->text.view() == "and back");
    w.home(a);
    CHECK(a.choose("LongFast"));
    a.type("to all");
    a.key(Key::select);
    w.run(4000);
    CHECK(last(b)->text.view() == "Alice: to all" && a.link.sends + b.link.sends == 0);
}

// A message that has to wait for Bluetooth does not hold up one that LoRa can
// carry (until v0.1.247 everything behind it waited too).
void waiting_messages_hold_up_nobody() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    CHECK(a.choose("Turn Bluetooth off") && a.choose("BO Bob") && a.choose("Send by: Auto"));
    CHECK(a.shows("Send by: Bluetooth") && a.choose("Message"));
    a.type("only by bluetooth");
    a.key(Key::select);
    CHECK(a.shows("Bluetooth is off. Message waits."));
    w.run(500);
    w.home(a);
    CHECK(a.choose("LongFast"));
    a.type("by lora");
    a.key(Key::select);
    w.run(4000);
    CHECK(last(a)->status == Status::sent && last(b)->text.view() == "Alice: by lora");
    CHECK(a.app->chat().at(0)->status == Status::sending && !a.app->chat().at(0)->attempts);
    w.home(a);
    CHECK(a.choose("Turn Bluetooth on"));
    w.run(500);
    CHECK(a.app->chat().at(0)->status == Status::delivered &&
          last(b)->text.view() == "only by bluetooth");
}

// Without Bluetooth an invitation goes over LoRa sealed for the contact, who is
// still on the public channel, and waits while that is not possible.
void invitation_over_lora() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    Phone eve(w.air, w.ether, 0x30, Model::pager);
    w.start(eve, "Eve", "US");
    const auto all = [&](std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            w.run(20);
            eve.tick(20);
        }
    };
    CHECK(a.choose("Turn Bluetooth off") && b.choose("Turn Bluetooth off"));
    // Bob is out of reach, so Alice does not know his key: nothing is sent.
    b.mt_radio.in_range = false;
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    const auto bob = b.app->node_number();
    CHECK(a.choose("BO Bob") && a.choose("Invite to my network") &&
          a.choose("Yes, send the invitation"));
    all(8000);
    CHECK(!a.node.knows_key(bob) && a.node.stats().pki_sent == 0);
    CHECK(last(a)->status == Status::sending && !last(a)->attempts && b.app->chat().size() == 0);
    CHECK(a.shows("Waits until only they can read it."));
    // Back on the public channel the two learn each other's keys.
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Go back to the public channel") &&
          a.choose("Leave, use the public"));
    b.mt_radio.in_range = true;
    all(meshable::mesh::Node::first_info_ms + 12000);
    CHECK(a.node.knows_key(bob) && b.node.knows_key(a.app->node_number()));
    // A new network, on the same frequency: the invitation reaches him there.
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::down);
    a.key(Key::select);
    all(500);
    CHECK(a.app->state().channel.aead && a.mt_radio.p.frequency_hz == b.mt_radio.p.frequency_hz);
    CHECK(a.app->match(*a.app->state().book.at(0), Network::meshtastic) != Match::different);
    CHECK(a.choose("BO Bob") && a.choose("Invite to my network") &&
          a.choose("Yes, send the invitation"));
    // His first receipt is on the public channel; the repeated one is sealed.
    for (int i = 0; i < 90 && last(a)->status != Status::delivered; ++i)
        all(1000);
    CHECK(last(a)->status == Status::delivered && last(a)->proven);
    CHECK(a.link.sends == 0 && b.link.sends == 0);
    w.home(b);
    CHECK(b.choose("AL Alice") && b.choose("Join their network") && b.choose("Join") &&
          same_channel(w));
    // Nobody else has seen the link, in any form.
    for (std::size_t i = 0; i < eve.app->chat().size(); ++i)
        CHECK(eve.app->chat().at(i)->text.view().find("https://") == std::string_view::npos);
    all(500);
    w.home(b);
    CHECK(b.choose("Alice"));
    b.type("made it");
    b.key(Key::select);
    all(4000);
    CHECK(last(a)->text.view() == "Bob: made it");
    // Leaving gives the frequency back to the public channel's own rule, and a
    // preset change moves both kinds to the public frequency of that preset.
    w.home(b);
    CHECK(b.choose("My network and tags") && b.choose("Region and radio settings") &&
          b.choose("Meshtastic preset") && b.choose("Medium Fast"));
    const auto medium = b.app->state().settings.meshtastic;
    CHECK(medium.slot && medium.slot == mtm::params({1, medium.preset, 0}, Channel{})->slot);
    w.home(b);
    CHECK(b.choose("My network and tags") && b.choose("Go back to the public channel") &&
          b.choose("Leave, use the public"));
    CHECK(b.app->state().settings.meshtastic.slot == 0);
}

// The channel name is made from the person's name: letters and digits, up to 11.
// One of the two has moved to a private network: private messages go on, and
// say "delivered" at once in both directions. Until v0.1.251 the receipt came on
// a channel the other could not read; the message had to be sent once more, or
// for a quarter of an hour if others passed it on.
void across_channels() {
    World w;
    w.both();
    auto &a = w.pager, &b = w.deck;
    w.run(meshable::mesh::Node::first_info_ms + 12000);  // both have told their names
    const auto open = [&](Phone& p, const char* row) {
        w.home(p);
        CHECK(p.choose("My network and tags") && p.choose("People nearby") && p.choose(row));
        if (p.app->view() != App::View::chat) CHECK(p.choose("Message"));
        CHECK(p.app->view() == App::View::chat);
    };
    const auto say = [&](Phone& p, const char* text) {
        const auto repeats = p.node.stats().repeats;
        p.type(text);
        p.key(Key::select);
        w.run(4000);
        const Entry* e = last(p);
        REQUIRE(e != nullptr);
        CHECK(e->text.view() == text && e->status == Status::delivered && e->proven);
        CHECK(p.node.stats().repeats == repeats);
    };
    open(a, "BO Bob");
    open(b, "AL Alice");
    say(a, "both public");
    say(b, "both here");
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    w.run(meshable::mesh::Node::first_info_ms + 12000);  // her name, on her channel
    CHECK(!same_channel(w));
    open(a, "BO Bob");
    say(a, "from my own network");
    say(b, "from the public one");
    // Back again: heard on the same channel, the receipts are on it as well.
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Go back to the public channel") &&
          a.choose("Leave, use the public"));
    w.run(meshable::mesh::Node::first_info_ms + 12000);
    CHECK(same_channel(w));
    open(a, "BO Bob");
    say(a, "together again");  // his receipt is the first she hears of him here
    const auto sealed = a.node.stats().pki_sent;
    say(b, "and again");
    CHECK(a.node.stats().pki_sent == sealed);
}

void channel_names() {
    for (const auto& [name, channel] : {std::pair{"Bo-09 @[`{/:ZAaz", "Bo09ZAaz"},
                                        {"Abcdefghijkl", "Abcdefghijk"},
                                        {"!?", "Meshable"}}) {
        World w;
        w.start(w.pager, name, "US");
        CHECK(w.pager.choose("My network and tags") && w.pager.choose("Start a private network"));
        w.pager.key(Key::select);
        CHECK(w.pager.app->state().channel.name.view() == channel);
    }
}

// Copying a contact's radio settings on a private network goes to the public
// frequency of those settings, and on the public channel leaves it open.
void adopting_settings() {
    for (const bool on_private : {false, true}) {
        World w;
        w.both();
        auto &a = w.pager, &b = w.deck;
        CHECK(b.choose("My network and tags") && b.choose("Region and radio settings") &&
              b.choose("Meshtastic preset") && b.choose("Medium Fast"));
        w.home(b);
        w.pair();
        if (on_private) {
            CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
            a.key(Key::select);
        }
        const auto& theirs = b.app->state().settings.meshtastic;
        const auto& bob = *a.app->state().book.at(0);
        CHECK(!a.app->adopt(DeviceId{}) && a.app->can_adopt(bob));
        CHECK(a.app->adopt(bob.card.id) && !a.app->can_adopt(bob));
        const auto& ours = a.app->state().settings.meshtastic;
        CHECK(ours.preset == theirs.preset && theirs.slot == 0 && (ours.slot != 0) == on_private);
        CHECK(mtm::params(ours, a.app->state().channel)->frequency_hz ==
              mtm::params(theirs, Channel{})->frequency_hz);
        CHECK(!a.app->adopt(bob.card.id));  // nothing left to copy
    }
}

// An invitation still waiting when the radio goes to a band where nothing may be
// encrypted: other messages go out in the clear there, the network key never.
void waiting_invitation_is_never_sent_in_the_clear() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    CHECK(a.choose("Turn Bluetooth off") && b.choose("Turn Bluetooth off"));
    CHECK(a.choose("BO Bob") && a.choose("Invite to my network") &&
          a.choose("Yes, send the invitation"));
    CHECK(a.app->chat().size() == 1);
    for (auto* p : {&a, &b}) {
        w.home(*p);
        CHECK(p->choose("My network and tags") && p->choose("Region and radio settings") &&
              p->choose("Meshtastic region") && p->choose("ITU2_70CM"));
        w.home(*p);
    }
    // Both on the same channel, so that only the encryption question is left.
    CHECK(a.choose("My network and tags") && a.choose("Go back to the public channel") &&
          a.choose("Leave, use the public"));
    w.home(a);
    CHECK(a.choose("BO Bob") && a.choose("Message"));
    a.type("in the clear");
    a.key(Key::select);
    for (int i = 0; i < 5; ++i) {
        w.run(30000);
        b.type("x");  // keeps Bob's clock and radio busy too
        b.key(Key::erase);
    }
    CHECK(!a.node.pki() && a.mt_radio.p.frequency_hz == b.mt_radio.p.frequency_hz);
    REQUIRE(b.app->chat().size() == 1);
    CHECK(last(b)->text.view() == "in the clear");
    CHECK(a.app->chat().at(0)->status != Status::delivered);
}

// Amateur bands: nothing is encrypted there, so nothing may be called private.
void licensed_region() {
    World w;
    w.both("ITU2_70CM");
    w.pair();
    auto& a = w.pager;
    CHECK(a.choose("My network and tags") && !a.shows("Start a private network") &&
          a.shows("public") && !a.shows("Help relay messages") && !a.shows("Passed on for others"));
    // A private network from before keeps its key, but is not shown as private.
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Region and radio settings"));
    CHECK(a.choose("Meshtastic region") && a.choose("US"));
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    CHECK(a.choose("My network and tags") && a.shows("private"));
    CHECK(a.choose("Region and radio settings") && a.choose("Meshtastic region") &&
          a.choose("ITU2_70CM"));
    w.home(a);
    CHECK(a.choose("My network and tags") && !a.shows("Tamper protection") && a.shows("public") &&
          a.shows("Go back to the public channel"));
    a.key(Key::back);
    CHECK(a.choose("BO Bob") && !a.shows("Invite to my network"));
}

// A network with its own key is a Meshtastic one: joining moves LoRa there.
void joining_from_meshcore() {
    World w;
    w.both();
    w.pair();
    auto &a = w.pager, &b = w.deck;
    CHECK(b.choose("My radio settings") || b.choose("My network and tags"));
    if (b.app->view() == App::View::network) CHECK(b.choose("Region and radio settings"));
    CHECK(b.choose("MeshCore:") && b.choose("USA/Canada"));
    CHECK(b.app->state().meshcore);
    w.home(b);
    CHECK(a.choose("My network and tags") && a.choose("Start a private network"));
    a.key(Key::select);
    w.home(a);
    CHECK(a.choose("BO Bob") && a.choose("Invite to my network") &&
          a.choose("Yes, send the invitation"));
    w.run(200);
    CHECK(b.choose("AL Alice") && b.choose("Join their network") &&
          b.shows("LoRa changes to Meshtastic for this.") && b.choose("Join"));
    CHECK(!b.app->state().meshcore && same_channel(w));
    w.run(500);
    CHECK(b.node.running() && !b.core.running());
    // While LoRa runs MeshCore there is no channel to share.
    w.home(a);
    CHECK(a.choose("My network and tags") && a.choose("Region and radio settings") &&
          a.choose("MeshCore:") && a.choose("USA/Canada"));
    w.home(a);
    CHECK(a.choose("BO Bob") && !a.shows("Invite to my network"));
}

// Green marks only for what nobody else could have confirmed.
void certain_and_other_deliveries() {
    World w;
    w.both();
    auto &a = w.pager, &b = w.deck;
    w.run(300);
    // Strangers so far: Bob writes to everyone, Alice opens a chat with him.
    CHECK(b.choose("LongFast"));
    CHECK(!b.shows("Private:"));
    b.type("anyone?");
    b.key(Key::select);
    w.run(meshable::mesh::Node::first_info_ms + 12000);  // both have told their names
    CHECK(last(b)->status == Status::sent);
    CHECK(a.choose("My network and tags") && a.choose("People nearby") && a.choose("Bob"));
    w.home(a);
    REQUIRE(a.app->state().book.size() == 1);
    CHECK(a.choose("BO Bob") || a.choose("!"));
    CHECK(a.app->view() == App::View::contact && a.choose("Message"));
    a.type("hi");
    a.key(Key::select);
    w.run(12000);
    REQUIRE(last(a));
    CHECK(last(a)->status == Status::delivered && last(a)->proven);
    CHECK(a.shows_with("hi", ui::ic::checks, ui::mk::ink_ok) && !a.shows("receipt"));
    // The same receipt without its proof, as from firmware before 2.8.1.
    b.mt_radio.in_range = false;
    a.type("again");
    a.key(Key::select);
    w.run(3000);
    const auto* e = last(a);
    CHECK(e->status == Status::sending);
    auto answer = [&](std::uint32_t from, std::uint32_t id) {
        std::uint8_t routing[4];
        mtm::Data d{};
        d.portnum = mtm::port_routing;
        d.payload = routing;
        d.payload_size = mtm::encode_routing_ack(routing, sizeof routing);
        d.request_id = static_cast<std::uint32_t>(e->id);
        mtm::Header h{};
        h.to = a.app->node_number();
        h.from = from;
        h.id = id;
        h.flags = mtm::flags(3, false);
        meshable::mesh::LoRaRadio::Frame f{};
        f.size = mtm::build(h, d, Channel{}, 0, f.data.data(), f.data.size());
        a.mt_radio.inbox.push_back(f);
        w.run(100);
    };
    // Someone else cannot confirm it for him, with or without the right number.
    answer(0x00c0ffee, 0x7101);
    CHECK(e->status == Status::sending);
    answer(b.app->node_number(), 0x7102);
    CHECK(e->status == Status::delivered && !e->proven);
    CHECK(a.shows_with("again", ui::ic::checks, ui::mk::ink_muted) &&
          a.shows("Delivered. Their receipt is not signed."));
}
// A new device has its identity without any radio, but a record that could not
// be read is not written over by the start alone.
void identity_at_the_start() {
    World w;
    auto &a = w.pager, &b = w.deck;
    CHECK(!a.store.bytes.empty() && a.app->state().has_identity && a.link.starts == 0);
    w.start(b, "Bob", "US");
    auto damaged = b.store.bytes;
    damaged[20] ^= 1;
    b.store.bytes = damaged;
    b.boot();
    for (int i = 0; i < 20; ++i)
        b.tick(500);
    CHECK(b.store.bytes == damaged && !b.app->state().has_identity);
    CHECK(b.app->view() == App::View::setup);
    // Setting it up again is such a choice; no Bluetooth is needed for it.
    b.key(Key::select);
    b.type("Bob");
    b.key(Key::select);
    CHECK(b.store.bytes != damaged);
    CHECK(b.choose("US"));
    b.key(Key::select);
    b.tick(500);
    CHECK(b.app->state().has_identity && b.app->state().name.view() == "Bob" && b.node.running() &&
          b.link.starts == 0);
}
}  // namespace

int main() {
    identity_at_the_start();
    protected_network_by_invitation();
    switching_protection();
    lora_without_bluetooth();
    waiting_messages_hold_up_nobody();
    invitation_over_lora();
    across_channels();
    channel_names();
    adopting_settings();
    waiting_invitation_is_never_sent_in_the_clear();
    licensed_region();
    joining_from_meshcore();
    certain_and_other_deliveries();
    return meshable_test::summary("invitations");
}
