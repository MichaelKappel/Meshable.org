// Two simulated devices running the Bluetooth contacts app end to end.
#include "check.hpp"
#include "contacts_sim.hpp"
#include <string>

using namespace sim;

namespace {

// Opens the app's list and runs pairing on both devices until both finish.
void pair_both(Device& a, Device& b, bool a_yes = true, bool b_yes = true) {
    a.app.show();
    b.app.show();
    a.tick();
    b.tick();
    a.key(Key::character, 'p');
    b.key(Key::character, 'p');
    for (int i = 0; i < 6; ++i) {
        a.tick();
        b.tick();
    }
    a.tick(App::settle_ms);
    b.tick();
    a.tick();
    if (a.app.stage() == App::Stage::code) a.key(a_yes ? Key::select : Key::back);
    b.tick();
    if (b.app.stage() == App::Stage::code)
        b.key(b_yes ? Key::character : Key::character, b_yes ? 'y' : 'n');
    for (int i = 0; i < 4; ++i) {
        a.tick();
        b.tick();
    }
}

bool all_rows_clean(const App::Rows& rows) {
    for (const auto& row : rows) {
        bool end = false;
        for (const char c : row) {
            if (!c)
                end = true;
            else if (end || c < 32 || c > 126)
                return false;
        }
        if (!end) return false;
    }
    return true;
}

void first_start_is_off_and_honest() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.app.show();
    a.tick();
    CHECK(a.app.power() == App::Power::off);
    CHECK(a.link.starts == 0);  // Bluetooth stays off until asked
    CHECK(a.shows("Bluetooth OFF"));
    CHECK(a.shows("No contacts yet"));
    char badge[16];
    a.app.badge(badge, sizeof badge);
    CHECK(std::string(badge) == "BT OFF");
    // Turning it on creates the identity once, from the running radio.
    CHECK(a.choose("Turn Bluetooth on"));
    a.tick();
    CHECK(a.app.power() == App::Power::on);
    CHECK(a.app.state().has_identity);
    CHECK(a.app.state().name.view() == "Pager 3F10");
    CHECK(a.link.published && a.link.card.name.view() == "Pager 3F10");
    CHECK(a.store.saves >= 1);
    const auto id = a.app.state().id;
    CHECK(a.choose("Turn Bluetooth off"));
    CHECK(a.app.power() == App::Power::off && a.link.stops == 1);
    CHECK(a.choose("Turn Bluetooth on"));
    a.tick();
    CHECK(a.app.state().id == id);  // identity is permanent
}

void pairing_side_by_side() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::tdeck_plus, deck_keys);
    pair_both(a, b);
    // The lower address connected; both saw the same code and confirmed.
    CHECK(a.link.confirms.size() == 1 && a.link.confirms[0].second);
    CHECK(b.link.confirms.size() == 1 && b.link.confirms[0].second);
    REQUIRE(a.app.state().book.size() == 1);
    REQUIRE(b.app.state().book.size() == 1);
    CHECK(a.app.state().book.at(0)->card.name.view() == "T-Deck 3F20");
    CHECK(b.app.state().book.at(0)->card.name.view() == "Pager 3F10");
    CHECK(a.app.state().book.at(0)->card.model == Model::tdeck_plus);
    CHECK(a.link.trusts(b.link.address) && b.link.trusts(a.link.address));
    CHECK(!a.link.pairing && !b.link.pairing);  // no longer visible
    // Same (unset) settings on both: no warning, straight to the result.
    CHECK(a.app.view() == App::View::pairing && a.app.stage() == App::Stage::done);
    CHECK(a.shows("Paired with T-Deck 3F20."));
    // Contacts survive a restart.
    Device a2(air, 0x10, Model::pager);
    a2.store.bytes = a.store.bytes;
    a2.tick();
    CHECK(a2.app.state().book.size() == 1);
    CHECK(a2.app.power() == App::Power::starting || a2.app.power() == App::Power::on);
}

void code_shown_and_rejected() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    a.app.show();
    b.app.show();
    a.tick();
    b.tick();
    a.key(Key::character, 'p');
    b.key(Key::character, 'p');
    for (int i = 0; i < 4; ++i) {
        a.tick();
        b.tick();
    }
    CHECK(a.app.stage() == App::Stage::searching);  // settling: is anyone else here?
    CHECK(a.shows("Found Pager 3F20"));
    a.tick(App::settle_ms);
    b.tick();
    a.tick();
    CHECK(a.app.stage() == App::Stage::code && b.app.stage() == App::Stage::code);
    CHECK(a.app.code() == 482913 && b.app.code() == 482913);
    CHECK(a.shows("482 913") && b.shows("482 913"));
    CHECK(a.shows("Only say yes if both codes match."));
    a.key(Key::character, 'n');
    for (int i = 0; i < 3; ++i) {
        a.tick();
        b.tick();
    }
    CHECK(a.app.stage() == App::Stage::failed && b.app.stage() == App::Stage::failed);
    CHECK(b.shows("the code was not confirmed"));
    CHECK(a.app.state().book.size() == 0 && b.app.state().book.size() == 0);
    CHECK(a.link.bonds.empty() && b.link.bonds.empty());
}

// The owner's scenario: settings differ, the contact is still saved, the
// user is offered their settings, and a later message clears the warning.
void mismatch_warning_switch_and_clear() {
    Air air;
    Device pager(air, 0x10, Model::pager), deck(air, 0x20, Model::tdeck_plus, deck_keys);
    // The Pager is set up for the US; the T-Deck is not set up yet.
    pager.app.show();
    pager.tick();
    CHECK(pager.choose("My radio settings"));
    pager.key(Key::select);  // Meshtastic region
    CHECK(pager.choose("US"));
    CHECK(pager.app.state().settings.meshtastic.region == 1);
    CHECK(pager.app.state().settings.meshtastic.preset == meshtastic::long_fast);
    pager.key(Key::back);

    pair_both(pager, deck);
    REQUIRE(deck.app.state().book.size() == 1);
    REQUIRE(pager.app.state().book.size() == 1);
    // Saved on both, with a warning.
    CHECK(deck.app.view() == App::View::compare);
    CHECK(deck.shows("Settings differ: Pager 3F10"));
    CHECK(deck.shows("Contact saved."));
    CHECK(deck.shows("you:  Not set"));
    CHECK(deck.shows("them: US Long Fast"));
    CHECK(deck.shows("Switch to their settings? Only if legal"));
    CHECK(deck.shows("902-928 MHz."));
    CHECK(deck.shows("Y: switch   N: keep mine"));
    // The configured side cannot adopt "not set": it is told what to do.
    CHECK(pager.app.view() == App::View::compare);
    CHECK(pager.shows("They have not set this up."));
    const auto* deck_on_pager = pager.app.state().book.at(0);
    CHECK(pager.app.any_mismatch(*deck_on_pager));
    CHECK(pager.app.match(*deck_on_pager, Network::meshtastic) == Match::they_unset);
    pager.key(Key::select);  // OK
    CHECK(pager.app.view() == App::View::contact);
    CHECK(pager.shows("! they have not set it"));

    deck.key(Key::character, 'y');
    CHECK(deck.app.state().settings.meshtastic == pager.app.state().settings.meshtastic);
    CHECK(deck.app.view() == App::View::contact);
    CHECK(deck.shows("Meshtastic: same settings"));
    CHECK(deck.link.card.settings.meshtastic.region == 1);  // republished
    // The Pager still holds the old copy until the T-Deck says something.
    CHECK(pager.app.any_mismatch(*pager.app.state().book.at(0)));
    // A message from the T-Deck carries its new settings: warning cleared.
    deck.key(Key::select);  // Message
    deck.type("hello pager");
    deck.key(Key::select);
    for (int i = 0; i < 3; ++i) {
        deck.tick();
        pager.tick();
    }
    CHECK(!pager.app.any_mismatch(*pager.app.state().book.at(0)));
    CHECK(pager.app.unread() == 1);
    // Saved, so it stays cleared after a restart.
    Saved reloaded{};
    REQUIRE(decode(pager.store.bytes.data(), pager.store.bytes.size(), reloaded) == Load::ok);
    CHECK(reloaded.book.at(0)->card.settings.meshtastic.region == 1);
}

void keep_mine_and_switch_later() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    a.app.show();
    a.tick();
    a.choose("My radio settings");
    a.key(Key::down);
    a.key(Key::down);
    a.key(Key::select);  // MeshCore
    CHECK(a.choose("USA/Canada"));
    CHECK(a.app.state().settings.meshcore == meshcore::presets[0].settings);
    a.key(Key::back);
    pair_both(a, b);
    CHECK(b.app.view() == App::View::compare);
    CHECK(b.shows("910.525 MHz."));
    b.key(Key::back);  // keep mine
    CHECK(b.app.view() == App::View::contact && !b.app.state().settings.meshcore.set());
    CHECK(b.shows("Switch to their settings"));  // the action remains available
    b.key(Key::down);
    b.key(Key::select);
    CHECK(b.app.view() == App::View::compare);
    b.key(Key::character, 'y');
    CHECK(b.app.state().settings.meshcore == meshcore::presets[0].settings);
    CHECK(b.shows("Radio settings"));
}

void licensed_and_different_regions() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    a.app.show();
    a.tick();
    a.choose("My radio settings");
    a.key(Key::select);
    CHECK(a.choose("ITU2_2M"));
    CHECK(a.app.state().settings.meshtastic.preset == meshtastic::tiny_fast);  // region default
    a.key(Key::back);
    b.app.show();
    b.tick();
    b.choose("My radio settings");
    b.key(Key::select);
    b.choose("EU_868");
    b.key(Key::back);
    pair_both(a, b);
    CHECK(b.shows("Needs an amateur radio license."));
    CHECK(b.shows("144-148 MHz."));
    CHECK(a.shows("869.4-869.65 MHz."));
    CHECK(!a.shows("amateur"));
    CHECK(a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::different);
}

void preset_choices_follow_region() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.app.show();
    a.tick();
    a.choose("My radio settings");
    a.key(Key::down);
    a.key(Key::select);  // preset without a region
    CHECK(a.app.view() == App::View::settings);
    CHECK(a.shows("Choose a Meshtastic region first."));
    a.key(Key::up);
    a.key(Key::select);
    CHECK(a.choose("US"));
    a.key(Key::down);
    a.key(Key::select);
    CHECK(a.choose("Long Turbo"));
    CHECK(a.app.state().settings.meshtastic.preset == meshtastic::long_turbo);
    // EU_868 does not allow Long Turbo: the region default is used.
    a.key(Key::up);
    a.key(Key::select);
    CHECK(a.choose("EU_868"));
    CHECK(a.app.state().settings.meshtastic.preset == meshtastic::long_fast);
    a.key(Key::down);
    a.key(Key::select);
    CHECK(!a.shows("Long Turbo"));
    CHECK(a.shows("Long Moderate"));
    a.key(Key::back);
    a.key(Key::up);
    a.key(Key::select);
    CHECK(a.choose("Not set"));
    CHECK(!a.app.state().settings.meshtastic.set() &&
          a.app.state().settings.meshtastic.preset == 0);
    for (const auto& r : meshtastic::regions)
        CHECK(r.code != 15);
}

void messaging_delivery_and_retry() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::tdeck_plus, deck_keys);
    pair_both(a, b);
    a.key(Key::select);  // open the contact from the result screen
    CHECK(a.app.view() == App::View::contact);
    a.key(Key::select);  // Message
    CHECK(a.app.view() == App::View::chat);
    CHECK(a.shows("No messages yet. Say hello."));
    a.type(" hi there");  // a leading space is ignored
    CHECK(a.app.draft().view() == "hi there");
    a.key(Key::erase);
    a.type("e");
    a.key(Key::select);
    a.tick();
    b.tick();
    CHECK(a.shows_with("hi there", meshable::ui::ic::checks));  // delivered: green check marks
    CHECK(b.app.unread() == 1 && b.app.arrivals() == 1);
    char badge[16];
    b.app.badge(badge, sizeof badge);
    CHECK(std::string(badge) == "BT 1 NEW");
    b.key(Key::back);  // pairing result -> list
    CHECK(b.shows("1 new"));

    // Out of range: waits and retries, then delivers when heard from.
    b.link.in_range = false;
    a.type("are you there");
    a.key(Key::select);
    a.tick();
    CHECK(a.shows("are you there") && a.shows_with("waiting", meshable::ui::ic::clock));
    CHECK(a.shows("Not delivered yet - out of range"));
    const auto sends = a.link.sends;
    a.tick(5000);
    CHECK(a.link.sends == sends);  // backoff
    b.link.in_range = true;
    // The T-Deck writes back; the Pager hears it and retries at once.
    CHECK(b.choose("Pager 3F10"));
    b.key(Key::select);  // Message
    b.type("yes");
    b.key(Key::select);
    b.tick();
    a.tick();
    a.tick();
    b.tick();
    CHECK(a.shows_with("are you there", meshable::ui::ic::checks));
    CHECK(b.shows("are you there"));
    // Chat view marks messages read.
    CHECK(b.app.unread() == 0);
    // Delivered duplicates are suppressed.
    CHECK(b.app.chat().count(b.app.state().book.at(0)->card.id) == 3);
}

void bluetooth_off_queues_and_failed_retry() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    pair_both(a, b);
    a.key(Key::back);  // pairing result -> list
    b.key(Key::back);
    CHECK(a.choose("Turn Bluetooth off"));
    CHECK(a.choose("Pager 3F20"));
    a.key(Key::select);
    a.type("later");
    a.key(Key::select);
    CHECK(a.shows("Bluetooth is off. Message waits."));
    a.tick(60000);
    CHECK(a.link.sends == 0);
    a.key(Key::back);
    a.key(Key::back);
    CHECK(a.choose("Turn Bluetooth on"));
    a.tick();
    a.tick();
    CHECK(b.app.unread() == 0);
    b.tick();
    CHECK(b.app.unread() == 1);

    // B removes A: A's next message is refused and stops retrying.
    CHECK(b.choose("Pager 3F10"));
    b.key(Key::down);
    b.key(Key::down);
    b.key(Key::select);
    CHECK(b.shows("Remove Pager 3F10?"));
    b.key(Key::character, 'y');
    CHECK(b.app.state().book.size() == 0 && b.link.forgets == 1);
    a.key(Key::back);
    a.key(Key::back);
    CHECK(a.choose("Pager 3F20"));
    a.key(Key::select);
    a.type("hello?");
    a.key(Key::select);
    a.tick();
    CHECK(a.shows("Not sent: pair with them again."));
    CHECK(b.app.unread() == 0);
}

void timeouts_and_choices() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.app.show();
    a.tick();
    a.key(Key::character, 'p');
    a.tick();
    CHECK(a.app.stage() == App::Stage::searching);
    CHECK(a.shows("Open Pair on the other device too."));
    a.tick(App::search_ms);
    CHECK(a.app.stage() == App::Stage::not_found && !a.link.pairing);
    CHECK(a.shows("No device found."));
    a.key(Key::select);
    CHECK(a.app.stage() == App::Stage::searching);
    a.key(Key::back);
    CHECK(a.app.view() == App::View::list && !a.link.pairing);

    // Several devices in pairing mode: the user chooses.
    Device b(air, 0x30, Model::pager), c(air, 0x40, Model::tdeck_plus, deck_keys);
    for (auto* d : {&b, &c}) {
        d->app.show();
        d->tick();
        d->key(Key::character, 'p');
        d->tick();
    }
    b.tick();
    c.tick();
    b.tick(App::settle_ms);
    c.tick();
    b.tick();
    // b and c found each other; b (lower) connected to c.
    CHECK(b.app.stage() == App::Stage::code);
    b.key(Key::back);  // "no" to the code
    CHECK(b.app.stage() == App::Stage::failed);
    b.key(Key::back);  // leave pairing
    c.tick();
    CHECK(c.app.stage() == App::Stage::failed);
    c.key(Key::back);
    CHECK(b.app.view() == App::View::list && c.app.view() == App::View::list);
    a.key(Key::character, 'p');
    b.key(Key::character, 'p');
    c.key(Key::character, 'p');
    for (int i = 0; i < 3; ++i) {
        a.tick();
        b.tick();
        c.tick();
    }
    CHECK(a.shows("Choose the device to pair:"));
    a.key(Key::down);
    a.key(Key::select);
    a.tick();
    CHECK(a.app.stage() == App::Stage::code);

    // The higher address starts on its own if the lower one stalls (for
    // example while its user is still choosing between several devices).
    Air air2;
    Device low(air2, 0x01, Model::pager), high(air2, 0x02, Model::pager);
    for (auto* d : {&low, &high}) {
        d->app.show();
        d->tick();
        d->key(Key::character, 'p');
        d->tick();
    }
    high.tick(App::settle_ms);
    CHECK(high.app.stage() == App::Stage::searching);  // waits for the lower address
    high.tick(App::fallback_ms);
    high.tick();
    CHECK(high.app.stage() == App::Stage::code);
}

void unsolicited_events_are_refused() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.app.show();
    a.tick();
    a.choose("Turn Bluetooth on");
    a.tick();
    Event e{};
    e.kind = EventKind::code;
    e.peer.bytes = {9, 9, 9, 9, 9, 9};
    e.value = 123456;
    a.link.push(e);
    a.tick();
    REQUIRE(a.link.confirms.size() == 1);
    CHECK(!a.link.confirms[0].second);  // not pairing: declined
    Event p{};
    p.kind = EventKind::paired;
    p.peer = e.peer;
    p.card.id[0] = 1;
    p.card.name.assign("Stranger");
    a.link.push(p);
    a.tick();
    CHECK(a.app.state().book.size() == 0 && a.link.forgets == 1);
    Event m{};
    m.kind = EventKind::received;
    m.peer = e.peer;
    m.frame.id = 1;
    m.frame.text.assign("spam");
    a.link.push(m);
    a.tick();
    CHECK(a.app.unread() == 0);
    // A peer presenting our own card is refused during pairing too.
    a.key(Key::character, 'p');
    a.tick();
    Event self{};
    self.kind = EventKind::paired;
    self.peer = e.peer;
    self.card.id = a.app.state().id;
    self.card.name.assign("Mirror");
    a.link.push(self);
    a.tick();
    CHECK(a.app.state().book.size() == 0 && a.app.stage() == App::Stage::failed);
}

void heard_on_lora_counts_as_working() {
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::pager);
    a.app.show();
    a.tick();
    a.choose("My radio settings");
    a.key(Key::select);
    a.choose("ANZ");
    a.key(Key::back);
    pair_both(a, b);
    const auto id = a.app.state().book.at(0)->card.id;
    CHECK(a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::they_unset);
    CHECK(a.app.heard(id, Network::meshtastic));
    CHECK(a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::heard);
    CHECK(!a.app.any_mismatch(*a.app.state().book.at(0)));
    CHECK(!a.app.heard(id, Network::bluetooth));
    // Changing our own settings invalidates the proof.
    a.key(Key::back);
    a.key(Key::back);
    a.choose("My radio settings");
    a.key(Key::select);
    a.choose("US");
    CHECK(a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::they_unset);
}

void storage_problems_are_reported() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.store.bytes = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    a.app.show();
    a.tick();
    CHECK(a.shows("Saved contacts were damaged; not loaded."));
    Device b(air, 0x20, Model::pager);
    b.store.fail_load = true;
    b.app.show();
    b.tick();
    CHECK(b.shows("Device storage unavailable."));
    CHECK(!b.app.storage_ok());
    Device c(air, 0x30, Model::pager);
    c.store.fail_save = true;
    c.app.show();
    c.tick();
    c.choose("Turn Bluetooth on");
    c.tick();
    CHECK(c.shows("Could not save contacts."));
    Device d(air, 0x40, Model::pager);
    d.link.fail_start = true;
    d.app.show();
    d.tick();
    d.choose("Turn Bluetooth on");
    d.tick();
    CHECK(d.app.power() == App::Power::failed);
    CHECK(d.shows("Bluetooth failed - restart the device"));
    char badge[16];
    d.app.badge(badge, sizeof badge);
    CHECK(std::string(badge) == "BT ERROR");
}

// v0.1.249: a record from a newer version, as after installing an older one.
// It stays byte for byte as it was until the user gives it up.
void a_newer_record_is_never_overwritten() {
    Air air;
    Device a(air, 0x10, Model::pager);
    a.app.set_first_run_setup(true);
    a.app.show();
    a.tick();
    a.key(Key::back);  // leave the setup: the name is saved
    a.choose("Turn Bluetooth on");
    a.tick();
    CHECK(!a.store.bytes.empty());
    const auto kept = from_a_newer_version(a.store.bytes);
    Saved s{};
    CHECK(decode(kept.data(), kept.size(), s) == Load::newer && s.name.empty());

    for (const Model model : {Model::pager, Model::tdeck_plus}) {
        Device b(air, 0x20, model, model == Model::pager ? pager_keys : deck_keys);
        b.app.set_first_run_setup(true);
        b.store.bytes = kept;
        b.app.show();
        b.tick();
        // Asked before the setup, whose first answer would be saved over it.
        CHECK(b.app.view() == App::View::unreadable && !b.app.storage_ok());
        CHECK(b.shows("Saved data not readable") && b.shows("on this device."));
        CHECK(b.shows("> ") && b.shows("Go on, but save nothing"));
        for (const auto rows : {std::size_t{8}, std::size_t{13}}) {
            b.app.set_rows(rows);
            meshable::ui::Screen screen{};
            b.app.draw(screen);
            CHECK(screen.count <= rows && !screen.hidden_below);
        }
        b.key(Key::select);
        CHECK(b.app.view() == App::View::setup);
        b.key(Key::back);
        b.choose("Turn Bluetooth on");
        for (int i = 0; i < 50; ++i)
            b.tick(100);
        CHECK(b.store.bytes == kept && b.store.saves == 0 && b.store.others == 0);
        b.app.hide();
        b.app.show();
        CHECK(b.app.view() == App::View::list);  // asked once per start
        CHECK(b.choose("My radio settings") && b.shows("Nothing is saved: storage unreadable"));
    }

    // Opened later, as the T-Deck Plus opens it: still the first question.
    Device c(air, 0x30, Model::tdeck_plus, deck_keys);
    c.store.bytes = kept;
    c.tick();
    CHECK(c.app.view() == App::View::list);
    c.app.show();
    CHECK(c.app.view() == App::View::unreadable);
    // Erasing needs the other row. A failure is said, and nothing is lost.
    c.key(Key::down);
    c.store.fail_save = true;
    c.key(Key::select);
    c.tick();
    CHECK(c.app.view() == App::View::unreadable && c.shows("Could not erase the saved data."));
    CHECK(c.store.bytes == kept);
    c.store.fail_save = false;
    c.key(Key::select);
    c.tick();
    CHECK(c.app.view() == App::View::list && c.app.storage_ok() && c.store.bytes.empty());
    CHECK(!c.shows("base identity"));
    c.choose("Turn Bluetooth on");
    c.tick();
    CHECK(c.store.load(s) == StoreRead::ok && s.has_identity);
}

void contacts_full_blocks_pairing() {
    Air air;
    Device a(air, 0x10, Model::pager);
    Saved s{};
    s.has_identity = true;
    s.id[0] = 0xee;
    s.name.assign("Pager 3F10");
    for (unsigned i = 0; i < ContactBook::capacity; ++i) {
        Card c{};
        c.id[0] = static_cast<std::uint8_t>(i + 1);
        c.name.assign("Friend");
        Address ad{};
        ad.bytes = {static_cast<std::uint8_t>(i + 1), 1, 1, 1, 1, 1};
        s.book.put(ad, c);
    }
    a.store.save(s);
    a.app.show();
    a.tick();
    a.key(Key::character, 'p');
    CHECK(a.shows("Contacts are full (16)."));
    CHECK(!a.link.pairing);
}

void extra_item_and_screens_stay_clean() {
    Air air;
    Device a(air, 0x10, Model::tdeck_plus, deck_keys), b(air, 0x20, Model::pager);
    a.app.set_extra("Notes (RAM only)");
    a.app.show();
    a.tick();
    CHECK(a.shows("Roll: move  Click: open  Left: back"));
    CHECK(a.choose("Notes (RAM only)"));
    CHECK(!a.app.active() && a.app.take_extra() && !a.app.take_extra());
    a.app.show();
    pair_both(a, b);
    // Walk every view with long names and text; rows stay printable and bounded.
    bool clean = all_rows_clean(a.screen()) && all_rows_clean(b.screen());
    a.key(Key::select);
    a.key(Key::select);
    a.type(
        "a message long enough to wrap across several rows of the forty column screen "
        "and then some more words to be sure it wraps four times or so at least");
    clean &= all_rows_clean(a.screen());
    a.key(Key::select);
    a.tick();
    b.tick();
    clean &= all_rows_clean(a.screen());
    for (int i = 0; i < 5; ++i) {
        a.key(Key::up);
        clean &= all_rows_clean(a.screen());
    }
    a.key(Key::back);
    clean &= all_rows_clean(a.screen());
    a.key(Key::down);
    a.key(Key::select);
    clean &= all_rows_clean(a.screen());
    a.key(Key::back);
    a.key(Key::back);
    a.choose("My radio settings");
    for (int s = 0; s < 3; ++s) {
        a.key(Key::select);
        for (int i = 0; i < 40; ++i) {
            clean &= all_rows_clean(a.screen());
            a.key(Key::down);
        }
        a.key(Key::back);
        a.key(Key::down);
    }
    CHECK(clean);
    b.key(Key::back);
    CHECK(b.choose("T-Deck 3F10"));
    b.key(Key::select);
    CHECK(b.shows("a message long enough"));
}

// v0.1.246: what the app wants to be heard, once each and the most important
// first, and the Sound row that the host fills in.
void chimes_and_the_sound_row() {
    using meshable::sound::Chime;
    const auto take = [](Device& d) {
        std::vector<Chime> all;
        while (const auto c = d.app.take_chime())
            all.push_back(*c);
        return all;
    };
    using Chimes = std::vector<Chime>;
    Air air;
    Device a(air, 0x10, Model::pager), b(air, 0x20, Model::tdeck_plus, deck_keys);
    a.app.show();
    a.tick();
    CHECK(!a.shows("Sound") && take(a).empty());  // a host without a speaker
    pair_both(a, b);
    CHECK((take(a) == Chimes{Chime::pairing, Chime::paired} &&
           take(b) == Chimes{Chime::pairing, Chime::paired} && take(a).empty()));
    a.key(Key::select);
    a.key(Key::select);
    for (const char* text : {"one", "two"}) {
        a.type(text);
        a.key(Key::select);
        a.tick();
        b.tick();
    }
    // Two messages at once are one chime, and nothing sounds at the sender.
    CHECK(b.app.arrivals() == 2 && (take(b) == Chimes{Chime::message}) && take(a).empty());
    // The row: its value, one wish per choice, and the app stays open.
    b.key(Key::back);
    b.app.set_extra("Notes (RAM only)");
    b.app.set_key_light(App::KeyLight::on);
    b.app.set_sound(App::Sound::ready, 60);
    CHECK(b.shows("Sound") && b.shows("60%") && !b.app.take_sound());
    CHECK(b.choose("Sound") && b.app.active());
    CHECK(b.shows("Click: change"));
    CHECK(b.app.take_sound() && !b.app.take_sound() && !b.app.take_key_light());
    CHECK(b.choose("Turn keyboard light off") && b.app.take_key_light() && !b.app.take_sound());
    CHECK(b.choose("My radio settings") && b.app.view() == App::View::settings);
    b.key(Key::back);
    CHECK(b.shows("Click: open"));
    b.app.set_sound(App::Sound::ready, 0);
    CHECK(b.shows("off") && !b.shows("0%"));
    b.app.set_sound(App::Sound::failed, 60);
    CHECK(b.shows("not working") && !b.shows("60%"));
    b.app.set_sound(App::Sound::ready, 250);
    CHECK(b.shows("100%"));
    // Vibration, where there is a motor, sits between the two.
    b.app.set_vibration(App::Toggle::on);
    CHECK(b.choose("Vibration") && b.app.take_vibration() && !b.app.take_vibration() &&
          !b.app.take_sound() && !b.app.take_key_light());
    b.app.set_vibration(App::Toggle::off);
    CHECK(b.shows("Click: change") && b.choose("Sound") && b.app.take_sound());
    CHECK(b.choose("Turn keyboard light off") && b.app.take_key_light() && !b.app.take_vibration());
    b.app.set_key_light(App::KeyLight::absent);
    CHECK(b.choose("Vibration") && b.app.take_vibration());
    b.app.set_vibration(App::Toggle::absent);
    CHECK(!b.shows("Vibration"));
    b.app.set_key_light(App::KeyLight::on);
    // Without the light the last row is the sound, and choosing works.
    b.app.set_key_light(App::KeyLight::absent);
    CHECK(b.choose("Sound") && b.app.take_sound());
    CHECK(b.choose("Notes (RAM only)") && b.app.take_extra() && !b.app.take_sound());
}

}  // namespace

int main() {
    first_start_is_off_and_honest();
    pairing_side_by_side();
    code_shown_and_rejected();
    mismatch_warning_switch_and_clear();
    keep_mine_and_switch_later();
    licensed_and_different_regions();
    preset_choices_follow_region();
    messaging_delivery_and_retry();
    bluetooth_off_queues_and_failed_retry();
    timeouts_and_choices();
    unsolicited_events_are_refused();
    heard_on_lora_counts_as_working();
    storage_problems_are_reported();
    a_newer_record_is_never_overwritten();
    contacts_full_blocks_pairing();
    extra_item_and_screens_stay_clean();
    chimes_and_the_sound_row();
    return meshable_test::summary("contacts_app");
}
