// "The way to ..." (v0.1.250) as its owner sees it: whole simulated devices in
// a row, on Meshtastic and on MeshCore. The packets are tested in
// test_trace.cpp and test_mesh_*.cpp.
#include "check.hpp"
#include "meshable/contacts/touch.hpp"
#include "phone_sim.hpp"
#include <string>

using namespace sim;
namespace mc = meshable::mesh::meshcore;
namespace ui = meshable::ui;
using State = meshable::mesh::Node::Trace::State;

namespace {
void to_contact(Phone& p, const char* who) {
    home(p);
    CHECK(p.choose("My network and tags") && p.choose("People nearby") && p.choose(who));
    CHECK(p.app->view() == App::View::contact);
}

void meshtastic_way() {
    Row r;
    r.all();
    r.run(40000);
    auto& a = r.a;
    to_contact(a, "Cat");
    CHECK(a.choose("Show the way") && a.app->view() == App::View::way);
    CHECK(a.shows("The way to Cat") && a.shows("Asking them...") && !a.shows("Ask again"));
    a.key(Key::select);  // nothing to choose while the question is out
    CHECK(a.node.tracing().state == State::waiting);
    r.run(9000);
    REQUIRE(a.node.tracing().state == State::known);
    CHECK(a.shows("There: over 1 device") && a.shows("Back: over 1 device") && a.shows("Ben") &&
          a.shows("Cat") && a.shows("You") && a.shows("good 6 dB") && a.shows("Asked now."));
    CHECK(a.shows("> Ask again") && a.shows("Enter: choose"));
    readable(a, "the way");
    // The one in between and the one asked see nothing of it.
    CHECK(!last(r.b) && !last(r.c) && !a.app->unread());

    // Asked again too early: it waits, says so, and asks by itself.
    a.app->set_rows(13);
    a.key(Key::select);
    r.run(100);
    CHECK(a.shows("Asking in ") && a.node.tracing().state == State::known);
    readable(a, "waiting to ask");
    a.app->set_rows(13);
    for (int i = 0; i < 2000 && a.node.tracing().state != State::waiting; ++i)
        r.run(20);
    CHECK(a.shows("Asking them..."));
    r.run(9000);
    CHECK(a.shows("There: over 1 device"));

    // Leaving keeps the answer, with its age; nothing is asked by looking.
    a.key(Key::back);
    CHECK(a.app->view() == App::View::contact);
    r.run(130000);
    const auto sent = a.node.stats().sent;
    CHECK(a.choose("Show the way") && a.shows("Asked 2m ago.") && a.shows("There: over 1 device"));
    r.run(1000);
    CHECK(a.node.stats().sent == sent);

    // Someone else: a new question. Next to us, nobody is in between.
    to_contact(a, "Ben");
    CHECK(a.choose("Show the way") && a.shows("Asking them..."));
    r.run(6000);
    CHECK(a.shows("There: directly") && a.shows("Back: directly") && a.shows("Ben") &&
          !a.shows("Cat"));
    // Cat's way is asked again, once the node allows it; leaving calls it off.
    to_contact(a, "Cat");
    CHECK(a.choose("Show the way") && !a.shows("directly"));
    r.run(100);
    CHECK(a.shows("Asking in "));
    a.key(Key::back);
    r.run(40000);
    CHECK(a.node.tracing().node == r.b.node.config().node);

    // Ben goes away: no answer.
    CHECK(a.choose("Show the way"));
    r.b.mt_radio.in_range = false;
    r.ether.apart.push_back({&r.a.mt_radio, &r.b.mt_radio});
    r.run(70000);
    CHECK(a.shows("No answer.") && a.shows("> Ask again"));
    readable(a, "no answer");
    // LoRa off: nothing to show, nothing to choose; the action is gone too.
    a.app->set_rows(13);
    CHECK(a.app->view() == App::View::way);
    a.app->pause_radio();
    a.node.stop();
    CHECK(a.shows("LoRa is not running") && !a.shows("Ask again"));
    a.key(Key::select);
    CHECK(a.app->view() == App::View::contact && !a.shows("Show the way"));
}

// An answer without the list: reached, but not which way.
void only_reached() {
    Row r;
    r.all();
    r.run(40000);
    to_contact(r.a, "Ben");
    CHECK(r.a.choose("Show the way"));
    r.a.tick(20);
    r.a.mt_radio.inbox.clear();
    r.b.mt_radio.inbox.clear();
    meshable::mesh::meshtastic::Data d{};
    const std::uint8_t ok[] = {0x18, 0};
    d.portnum = meshable::mesh::meshtastic::port_routing;
    d.payload = ok;
    d.payload_size = sizeof ok;
    d.request_id = r.a.node.tracing().id;
    meshable::mesh::meshtastic::Header h{};
    h.to = r.a.node.config().node;
    h.from = r.b.node.config().node;
    h.id = 77;
    h.flags = 3 << 5 | 3;
    AirRadio::Frame f{};
    const auto& c = r.a.node.config();
    f.size = meshable::mesh::meshtastic::build(h, d, c.channel, c.settings.preset, f.data.data(),
                                               f.data.size());
    r.a.mt_radio.inbox.push_back(f);
    r.a.tick(20);
    CHECK(r.a.shows("They were reached.") && r.a.shows("Ask again"));
}

// A device on the way whose name nobody told us, one that did not write itself
// down, and the words for the strength of a signal.
void names_and_signals() {
    Row r;
    r.all();
    r.run(40000);
    to_contact(r.a, "Ben");
    CHECK(r.a.choose("Show the way"));
    r.a.tick(20);
    r.b.mt_radio.inbox.clear();
    r.a.mt_radio.inbox.clear();
    namespace mt = meshable::mesh::meshtastic;
    mt::Route way{};
    way.there.node = {0x1234abcd, mt::node_unknown, r.c.node.config().node};
    way.there.nodes = 3;
    // SF11 reads down to -17.5 dB: 1 dB, 4 dB and 10 dB better than that.
    way.there.signal = {-66, mt::signal_unknown, -54, -30};
    way.there.signals = 4;
    std::uint8_t list[mt::route_bytes_max];
    mt::Data d{};
    d.portnum = mt::port_traceroute;
    d.payload = list;
    d.payload_size = mt::encode_route(way, list, sizeof list);
    d.request_id = r.a.node.tracing().id;
    mt::Header h{};
    h.to = r.a.node.config().node;
    h.from = r.b.node.config().node;
    h.id = 78;
    h.flags = 3 << 5 | 1;  // two devices passed it on, neither wrote itself down
    AirRadio::Frame f{};
    const auto& c = r.a.node.config();
    f.snr_db = -3;
    f.size = mt::build(h, d, c.channel, c.settings.preset, f.data.data(), f.data.size());
    r.a.mt_radio.inbox.push_back(f);
    r.a.tick(20);
    r.a.app->set_rows(15);
    CHECK(r.a.node.params().spreading_factor == 11);
    CHECK(r.a.shows("There: over 3 devices") && r.a.shows("!1234abcd") &&
          r.a.shows("weak -16 dB") && r.a.shows("unknown device") && r.a.shows("?") &&
          r.a.shows("Cat") && r.a.shows("fair -13 dB") && r.a.shows("good -7 dB"));
    CHECK(r.a.shows("Back: over 2 devices") && r.a.shows("good -3 dB"));
    // The colours say the same as the words.
    CHECK(r.a.shows_with("weak -16 dB", ui::mk::ink(ui::coral)) &&
          r.a.shows_with("fair -13 dB", ui::mk::ink(ui::amber)) &&
          r.a.shows_with("good -7 dB", ui::mk::ink(ui::mint)));
}

void meshcore_way() {
    Row r;
    r.all();
    for (auto* p : {&r.a, &r.b, &r.c})
        use_meshcore(*p, "USA/Canada, no repeaters");
    r.run(60000);
    auto& a = r.a;
    home(a);
    REQUIRE(a.choose("Cat"));
    if (a.app->view() == App::View::chat) a.key(Key::back);
    CHECK(a.choose("Show the way") && a.shows("Not known yet.") && !a.shows("Find a new way"));
    readable(a, "not known yet");
    a.app->set_rows(13);
    a.key(Key::back);
    CHECK(a.choose("Message"));
    a.type("over Ben");
    a.key(Key::select);
    r.run(15000);
    CHECK(reads(r.c, "over Ben"));
    a.key(Key::back);
    CHECK(a.choose("Show the way") && a.shows("There: over 1 device") && a.shows("Ben") &&
          a.shows("Cat") && a.shows("a name can be wrong"));
    char id[4];
    fit(id, sizeof id, "%02X", r.b.app->meshcore_key()[0]);
    CHECK(a.shows(id));
    // The devices on the way are asked how well they hear each other. The last
    // step is unknown: a person's device does not measure for others.
    CHECK(a.shows("Asking the repeaters for signals..."));
    const auto asked = a.core.stats().sent;
    r.run(5000);
    CHECK(a.core.stats().sent == asked + 1 && a.shows("Back: over 1 device") && a.shows("You") &&
          a.shows_with("Ben", ui::mk::ink(ui::mint)) &&
          a.shows_with("You", ui::mk::ink(ui::mint)) &&
          !a.shows_with("Cat", ui::mk::ink(ui::mint)) && !a.shows("Asking"));
    readable(a, "a MeshCore way");
    a.app->set_rows(13);
    CHECK(a.app->view() == App::View::way);
    // Looking again at once asks nobody; a minute later it does, and says so
    // when nobody answers any more.
    a.key(Key::back);
    CHECK(a.choose("Show the way") && a.shows("Back: over 1 device"));
    r.run(2000);
    CHECK(a.core.stats().sent == asked + 1);
    CHECK(r.b.choose("My network and tags") && r.b.choose("Help relay messages"));
    a.key(Key::back);
    r.run(61000);
    CHECK(a.choose("Show the way"));
    r.run(1000);
    CHECK(a.shows("Asking the repeaters for signals..."));
    r.run(14000);
    CHECK(a.shows("The repeaters sent no signals.") && !a.shows("Back:"));
    readable(a, "a MeshCore way without signals");
    a.app->set_rows(13);
    CHECK(r.b.choose("Help relay messages"));
    // Forgotten on request; the next message finds it again.
    CHECK(a.choose("Find a new way") && a.shows("Not known yet.") &&
          a.shows("The next message finds the way again."));
    a.key(Key::select);
    CHECK(a.app->view() == App::View::way);
    a.key(Key::back);
    CHECK(a.shows("Route: not learned yet") && a.choose("Message"));
    a.type("again");
    a.key(Key::select);
    r.run(15000);
    CHECK(reads(r.c, "again"));
    a.key(Key::back);
    CHECK(a.shows("Route: over 1 other device"));
    // In range: nobody in between.
    home(a);
    REQUIRE(a.choose("Ben"));
    if (a.app->view() == App::View::chat) a.key(Key::back);
    CHECK(a.choose("Message"));
    a.type("hi");
    a.key(Key::select);
    r.run(8000);
    a.key(Key::back);
    CHECK(a.choose("Show the way") && a.shows("There: directly") && !a.shows("can be wrong"));
}

// By finger: the choice below the text is marked already, so one tap makes it;
// the lines above are only text.
void by_touch() {
    Row r;
    r.all();
    r.run(40000);
    auto& p = r.b;  // the T-Deck Plus
    to_contact(p, "Cat");
    CHECK(p.choose("Show the way"));
    r.run(5000);
    ui::Screen s{};
    p.app->draw(s);
    const auto at = focus_row(s);
    REQUIRE(at > 1);
    CHECK(tap(*p.app, s, 1, p.now) == TapResult::none && p.shows("There: directly"));
    CHECK(tap(*p.app, s, static_cast<std::size_t>(at), p.now) == TapResult::selected);
    r.run(100);
    CHECK(p.shows("Asking in "));
}
}  // namespace

int main() {
    meshtastic_way();
    only_reached();
    names_and_signals();
    meshcore_way();
    by_touch();
    return meshable_test::summary("show_way");
}
