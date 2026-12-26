// Private MeshCore channels (v0.1.250): made with a key of their own, shared as
// the MeshCore apps share them (docs/qr_codes.md), joined, used and left by
// whole simulated devices; and what a version without them leaves alone.
#include "check.hpp"
#include "phone_sim.hpp"
#include <string>

using namespace sim;
namespace mc = meshable::mesh::meshcore;
namespace ui = meshable::ui;

namespace {
std::string link_of(const PrivateChannel& c) {
    char b[core_link::link_max];
    return std::string(b, channel_link(c, b, sizeof b));
}

void links() {
    // The example from MeshCore's own documentation is the Public channel.
    const auto pub = parse_channel_link(
        "meshcore://channel/add?name=Public&secret=8b3387e9c5cdea6ac9e5edbaa115cd72");
    REQUIRE(pub.has_value());
    CHECK(pub->name.view() == "Public" && pub->channel().secret == mc::public_channel().secret);
    CHECK(link_of(*pub) ==
          "meshcore://channel/add?name=Public&secret=8b3387e9c5cdea6ac9e5edbaa115cd72");
    PrivateChannel c = *pub;
    c.name.assign("Team A&B #1 100%");
    CHECK(link_of(c) ==
          "meshcore://channel/add?name=Team%20A%26B%20%231%20100%25&"
          "secret=8b3387e9c5cdea6ac9e5edbaa115cd72");
    const auto again = parse_channel_link(link_of(c));
    CHECK(again && again->name == c.name && again->key == c.key);
    // What needs no encoding, at the ends of each range.
    c.name.assign("azAZ09-_.~@`[{/:");
    CHECK(link_of(c).find("name=azAZ09-_.~%40%60%5B%7B%2F%3A&") != std::string::npos);
    const auto parse = [](const char* s) { return parse_channel_link(s); };
    // Any order, capitals, "+" for a space, unknown fields, text after it.
    const auto other = parse(
        "meshcore://channel/add?region_scope=%23de&secret=8B3387E9C5CDEA6AC9E5EDBAA115CD72&"
        "name=My+Team see you there");
    CHECK(other && other->name.view() == "My Team" && other->key == pub->key);
    // A name in another script, one that is too long, none, or a damaged one.
    const auto name = [&](const char* n) {
        const auto r = parse_channel_link("meshcore://channel/add?name=" + std::string(n) +
                                          "&secret=8b3387e9c5cdea6ac9e5edbaa115cd72");
        return r ? std::string(r->name.view()) : "none";
    };
    CHECK(name("Gr%C3%BC%C3%9Fe") == "Gr??e");
    CHECK(name("%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC%C3%BC") ==
          "????????????");
    CHECK(name("abcdefghijklmnopqrstuvwxyz") == "abcdefghijklmnopqrst");
    CHECK(name("") == "Channel" && name("a%2") == "Channel" && name("a%") == "Channel" &&
          name("a%zz") == "Channel" && name("a%0Ab") == "a?b" && name("a%4x") == "Channel" &&
          name("a%41") == "aA");
    CHECK(!parse("meshcore://channel/add?name=x"));
    CHECK(!parse("meshcore://channel/add?secret=8b3387e9c5cdea6ac9e5edbaa115cd7"));
    CHECK(!parse("meshcore://channel/add?secret=8b3387e9c5cdea6ac9e5edbaa115cd7g"));
    CHECK(!parse("meshcore://channel/add?secret=g b3387e9c5cdea6ac9e5edbaa115cd72"));
    CHECK(!parse("meshcore://contact/add?name=x&secret=8b3387e9c5cdea6ac9e5edbaa115cd72"));
    CHECK(!parse("") && !parse("meshcore://channel/add?") && !parse("hello"));
    // The longest name still fits a message and a code; a short buffer does not.
    c.name.assign("####################");
    const auto longest = link_of(c);
    CHECK(longest.size() == 23 + 5 + 60 + 8 + 32 && longest.size() <= mc::max_text);
    char small[64];
    CHECK(!channel_link(c, small, sizeof small));
    char exact[129];
    CHECK(channel_link(c, exact, sizeof exact) == 128);
    exact[127] = 'x';
    CHECK(!channel_link(c, exact, 127) && exact[127] == 'x');  // nothing past its end
    CHECK(!channel_link(c, exact, 128));
    CHECK(name((std::string(200, 'n')).c_str()) == std::string(20, 'n'));
    // A person: the same documentation's example.
    meshable::mesh::ed25519::PublicKey key{};
    const char* hex = "9cd8fcf22a47333b591d96a2b848b73f457b1bb1a3ea2453a885f9e5787765b1";
    for (std::size_t i = 0; i < key.size(); ++i)
        key[i] = static_cast<std::uint8_t>(std::stoi(std::string(hex + 2 * i, 2), nullptr, 16));
    Name who{};
    who.assign("Example Contact");
    char b[core_link::link_max];
    const auto n = contact_link(who, key, b, sizeof b);
    CHECK(std::string(b, n) == std::string("meshcore://contact/add?name=Example%20Contact&") +
                                   "public_key=" + hex + "&type=1");
    who.assign("####################");
    CHECK(contact_link(who, key, b, sizeof b) == core_link::link_max - 1);
}

void records_kept() {
    PrivateChannels list{};
    list[0].name.assign("One");
    list[0].key[15] = 7;
    list[2].name.assign("Twenty characters it");
    list[2].key[0] = 9;
    std::uint8_t b[records::channel_keys_max];
    const auto n = encode_private(list, b);
    CHECK(n == 4 + 4 + (3 + 16) + (20 + 16));
    const auto back = decode_private(b, n);
    for (std::size_t i = 0; i < list.size(); ++i)
        CHECK(back[i].name == list[i].name && back[i].key == list[i].key);
    // Cut short: what is whole is kept, nothing half read.
    for (std::size_t cut = 0; cut < n; ++cut) {
        const auto part = decode_private(b, cut);
        CHECK(!part[2].used() || part[2].key == list[2].key);
        CHECK(part[0].used() == (cut >= 4 + 1 + 3 + 16));
    }
    b[5] = 7;  // not a letter
    CHECK(!decode_private(b, n)[0].used());
    b[3] = 2;
    CHECK(!decode_private(b, n)[2].used());
    for (auto& c : list)
        c.name.assign("Twenty characters it");
    CHECK(encode_private(list, b) == sizeof b);
}

struct Group {
    Row r;
    Group() {
        r.all();
        r.ether.apart.clear();  // everyone hears everyone
        for (auto* p : {&r.a, &r.b, &r.c})
            use_meshcore(*p, "USA/Canada (Recommended)");
        r.run(60000);
    }
    void channels(Phone& p) {
        home(p);
        CHECK(p.choose("My network and tags") && p.choose("MeshCore channels"));
    }
    void contact(Phone& p, const char* who) {
        home(p);
        CHECK(p.choose(who));
        if (p.app->view() == App::View::chat) p.key(Key::back);
        CHECK(p.app->view() == App::View::contact);
    }
    void say(Phone& p, const char* where, const char* text) {
        home(p);
        CHECK(p.choose(where));
        p.type(text);
        p.key(Key::select);
        r.run(8000);
    }
    void make(Phone& p, const char* name) {
        channels(p);
        p.key(Key::down);
        CHECK(p.shows("> New private channel: _"));
        p.type(name);
        p.key(Key::select);
    }
};

void made_shared_and_used() {
    Group g;
    auto &a = g.r.a, &b = g.r.b, &c = g.r.c;
    g.contact(a, "Ben");
    CHECK(!a.shows("Invite to my channel"));  // nothing to share yet
    g.channels(a);
    CHECK(a.shows("> Join #_") && a.shows("New private channel") &&
          a.shows("Anyone who knows a #name can read it"));
    a.key(Key::down);
    CHECK(a.shows("Only people you invite can read it") && a.shows("Enter: make"));
    a.key(Key::select);
    CHECK(a.shows("Type a name for it first."));
    a.type("Teax");
    a.key(Key::erase);
    a.type("m");
    CHECK(a.shows("New private channel: Team_") && a.shows("Join #team"));
    a.link.seeded = false;  // no good start value, and Bluetooth is off
    a.key(Key::select);
    CHECK(a.shows("Could not make a key") && a.app->view() == App::View::channels);
    a.link.seeded = true;
    a.key(Key::select);
    CHECK(a.app->view() == App::View::channel && a.shows("Private channel made."));
    CHECK(a.shows("Team") && a.shows("Show as a QR code") && a.shows("Leave the channel"));
    readable(a, "a private channel");
    a.app->set_rows(13);

    // The code holds the link the MeshCore app adds a channel from.
    CHECK(a.choose("Show as a QR code") && a.shows("Scan to join"));
    ui::Page page{};
    a.app->draw(page);
    REQUIRE(page.code != nullptr);
    const auto& keys = a.store.blobs["corekeys"];
    const auto mine = decode_private(keys.data(), keys.size())[0];
    ui::qr::Code expected{};
    CHECK(ui::qr::encode(link_of(mine), expected) && page.code->size == expected.size &&
          page.code->bits == expected.bits);
    a.key(Key::back);
    CHECK(a.shows("Show as a QR code"));

    // Ben is invited by a private message and joins from the chat; Cat hears
    // the channel's packets and can read none.
    g.contact(a, "Ben");
    CHECK(a.choose("Invite to my channel") && a.app->view() == App::View::invite);
    CHECK(a.shows("Invite Ben?") && a.shows("Team") && a.shows("> No"));
    readable(a, "which channel");
    a.app->set_rows(13);
    a.key(Key::back);
    CHECK(a.choose("Invite to my channel"));
    a.key(Key::select);  // "No" stands first
    CHECK(a.app->view() == App::View::contact && a.app->chat().size() == 0);
    CHECK(a.choose("Invite to my channel") && a.choose("Team"));
    CHECK(a.app->view() == App::View::chat && a.shows("Invitation to my channel") &&
          !a.shows("secret="));
    g.r.run(12000);
    CHECK(last(a)->status == Status::delivered && last(b)->text.view() == link_of(mine));
    g.contact(b, "Ann");
    CHECK(b.shows("Join their channel Team") && b.choose("Message"));
    CHECK(b.shows("Invitation to their channel") && b.shows("Enter: join Team"));
    b.key(Key::select);
    CHECK(b.shows("Joined Team. It is in your list.") && !b.shows("Enter: join"));
    b.key(Key::back);
    CHECK(!b.shows("Join their channel"));
    g.say(a, "Team", "for us two");
    CHECK(reads(b, "Ann: for us two") && !last(c));
    CHECK(c.core.stats().channel_texts == 0);
    home(b);
    CHECK(b.shows_with("Team", ui::ic::lock) && b.shows("1 new"));
    CHECK(b.choose("Team") && b.shows("Team - private channel") &&
          b.shows("Only people with its key can read this"));
    g.say(b, "Team", "heard you");
    CHECK(reads(a, "Ben: heard you"));

    // Still there after a restart, and in a record of their own.
    b.boot();
    g.r.run(40000);
    CHECK(b.shows("Team") && b.app->channel_count() == 1);
    CHECK(b.store.blobs["corechans"].empty());
    g.say(a, "Team", "after your restart");
    CHECK(reads(b, "Ann: after your restart"));

    // Left only on purpose: the key is gone, and so is what was said.
    g.channels(b);
    CHECK(b.choose("Team ") && b.app->view() == App::View::channel);
    CHECK(b.choose("Leave the channel") && b.shows("Leave Team?") && b.shows("> Stay"));
    readable(b, "leaving a channel");
    b.app->set_rows(11);
    b.key(Key::back);
    CHECK(b.shows("Show as a QR code") && b.choose("Leave the channel"));
    b.key(Key::down);
    b.key(Key::select);
    CHECK(b.shows("Show as a QR code") && b.choose("Leave the channel"));
    b.key(Key::up);
    b.key(Key::select);
    CHECK(b.app->view() == App::View::channels && b.shows("Left Team.") &&
          b.app->channel_count() == 0);
    const auto& left = b.store.blobs["corekeys"];
    CHECK(left.size() == 8 && !decode_private(left.data(), left.size())[0].used());
    const auto before = b.app->chat().size();
    g.say(a, "Team", "without you");
    CHECK(b.app->chat().size() == before && !reads(b, "Ann: without you"));
    // Invited again, he can come back, from the contact's page this time.
    g.contact(b, "Ann");
    CHECK(!b.shows("Join their channel"));  // the first one went with the restart
    g.contact(a, "Ben");
    CHECK(a.choose("Invite to my channel") && a.choose("Team"));
    g.r.run(12000);
    CHECK(b.choose("Join their channel Team") && b.app->channel_count() == 1 &&
          b.app->view() == App::View::contact && b.shows("Joined Team."));
    g.say(a, "Team", "welcome back");
    CHECK(reads(b, "Ann: welcome back"));
}

// Links that say something we know already, and full lists.
void joining_twice_and_too_many() {
    Group g;
    auto &a = g.r.a, &b = g.r.b;
    const auto send = [&](const std::string& text) {
        g.contact(a, "Ben");
        CHECK(a.choose("Message"));
        a.type(text.c_str());
        a.key(Key::select);
        g.r.run(12000);
        CHECK(reads(b, text.c_str()));
        g.contact(b, "Ann");
    };
    // The Public channel and one's own channels need no joining.
    send("meshcore://channel/add?name=Everybody&secret=8b3387e9c5cdea6ac9e5edbaa115cd72");
    CHECK(!b.shows("Join their channel"));
    // A topic's link joins the topic, once.
    send("meshcore://channel/add?name=%23test&secret=9cd8fcf22a47333b591d96a2b848b73f");
    CHECK(b.choose("Join their channel #test") && b.shows("Joined #test."));
    CHECK(!b.shows("Join their channel") && b.store.blobs["corekeys"].empty());
    send("meshcore://channel/add?name=Other&secret=9cd8fcf22a47333b591d96a2b848b73f");
    CHECK(!b.shows("Join their channel"));
    // A key that only looks like a topic by its name is a private channel.
    send("meshcore://channel/add?name=%23test&secret=00d8fcf22a47333b591d96a2b848b73f");
    CHECK(b.choose("Join their channel #test") && b.app->channel_count() == 2);
    // Four at most, beside four topics.
    for (const char* name : {"two", "three", "four"})
        g.make(b, name);
    CHECK(b.app->view() == App::View::channel && b.app->channel_count() == 5);
    g.make(b, "five");
    CHECK(b.shows("Leave a private channel first") && b.app->channel_count() == 5);
    g.channels(b);
    for (const char* name : {"x", "y", "z"}) {
        for (int i = 0; i < 6; ++i)
            b.key(Key::erase);
        b.type(name);
        b.key(Key::select);
        CHECK(b.shows("Joined #"));
    }
    CHECK(b.app->channel_count() == 8);
    b.type("w");
    b.key(Key::select);
    CHECK(b.shows("Leave a channel first (4 at most)."));
    readable(b, "eight channels");
    b.app->set_rows(11);
    // One left makes room, and the others stay.
    CHECK(b.choose("three ") && b.choose("Leave the channel"));
    b.key(Key::up);
    b.key(Key::select);
    CHECK(b.app->channel_count() == 7);
    send("meshcore://channel/add?name=late&secret=11d8fcf22a47333b591d96a2b848b73f");
    CHECK(b.choose("Join their channel late") && b.app->channel_count() == 8);
    // Several to choose from when inviting; the list shows them all.
    CHECK(b.choose("Invite to my channel") && b.shows("two") && b.shows("late") &&
          b.shows("four") && b.shows("> No"));
    b.key(Key::character, 'y');  // which one? not answered by "yes"
    CHECK(b.app->view() == App::View::invite);
    CHECK(b.choose("four") && b.shows("Invitation to my channel"));
    g.r.run(12000);
    const auto got = parse_channel_link(last(a)->text.view());
    CHECK(got && got->name.view() == "four");
}

// A repeater on the way gets its name back after a restart: it announces itself
// once or twice a day only.
void repeaters_keep_their_names() {
    Row r;
    r.all();
    auto& a = r.a;
    use_meshcore(a, "USA/Canada (Recommended)");
    r.run(30000);
    // An advert of "Hilltop", signed with a key of its own.
    meshable::mesh::ed25519::PublicKey pub{};
    meshable::mesh::ed25519::PrivateKey prv{};
    std::array<std::uint8_t, 32> seed{};
    do {
        ++seed[0];
        meshable::mesh::ed25519::keypair(seed, pub, prv);
    } while (!pub[0] || pub[0] == 0xff);
    mc::Packet p{};
    REQUIRE(mc::make_advert(p, pub, prv, 1800000000u, mc::advert_repeater, "Hilltop"));
    AirRadio::Frame f{};
    f.size = mc::serialize(p, f.data.data(), f.data.size());
    a.mc_radio.inbox.push_back(f);
    a.tick(20);
    CHECK(a.core.name_of(pub.data(), 1).view() == "Hilltop");
    CHECK(a.store.blobs["corereps"].empty());  // written after a minute, not at once
    r.run(61000);
    CHECK(a.store.blobs["corereps"].size() == 5 + 4 + 7);
    const auto saves = a.store.others;
    mc::make_advert(p, pub, prv, 1800000001u, mc::advert_repeater, "Hilltop 2");
    f.size = mc::serialize(p, f.data.data(), f.data.size());
    a.mc_radio.inbox.push_back(f);
    r.run(120000);
    CHECK(a.store.blobs["corereps"].size() == 5 + 4 + 7 && a.store.others <= saves + 6);
    r.run(500000);
    CHECK(a.store.blobs["corereps"].size() == 5 + 4 + 9);
    CHECK(a.core.forget_identity() && a.core.name_of(pub.data(), 1).empty());
    a.boot();
    r.run(2000);
    CHECK(a.core.name_of(pub.data(), 3).view() == "Hilltop 2");
}

// This device as a contact for the MeshCore apps.
void my_own_code() {
    Row r;
    r.all();
    auto& a = r.a;
    CHECK(a.choose("My network and tags") && !a.shows("My MeshCore contact"));
    use_meshcore(a, "USA/Canada (Recommended)");
    r.run(1000);
    CHECK(a.choose("My network and tags") && a.choose("My MeshCore contact as QR code"));
    CHECK(a.shows("Scan to add me"));
    ui::Page page{};
    a.app->draw(page);
    char link[core_link::link_max];
    const auto n = contact_link(a.app->state().name, a.app->meshcore_key(), link, sizeof link);
    ui::qr::Code expected{};
    REQUIRE(page.code && ui::qr::encode(std::string_view(link, n), expected));
    CHECK(page.code->size == expected.size && page.code->bits == expected.bits &&
          std::string(link, n).find("name=Ann&public_key=") != std::string::npos);
    a.key(Key::back);
    CHECK(a.app->view() == App::View::network);
}

// The link's key goes to one person alone. On Meshtastic the same contact may
// be reached by a number whose key we do not know yet: then it waits.
void never_in_the_open() {
    Row r;
    r.all();
    r.ether.apart.clear();
    auto &a = r.a, &b = r.b;
    r.run(40000);
    home(a);
    CHECK(a.choose("My network and tags") && a.choose("People nearby") && a.choose("Ben"));
    CHECK(!a.shows("Invite to my channel") && a.choose("Message"));
    const std::string link =
        "meshcore://channel/add?name=Team&secret=11d8fcf22a47333b591d96a2b848b73f";
    REQUIRE(a.node.knows_key(b.node.config().node));
    a.type(link.c_str());
    a.key(Key::select);
    r.run(12000);
    CHECK(reads(b, link.c_str()) && last(b)->status == Status::received);
    // He joins while LoRa runs Meshtastic: kept for later, and said so.
    home(b);
    CHECK(b.choose("Ann") && b.shows("Join their channel Team"));
    CHECK(b.choose("Join their channel Team") && b.shows("Joined Team. Shown while LoRa"));
    CHECK(b.app->channel_count() == 0 && !b.shows("Join their channel"));
    use_meshcore(b, "USA/Canada (Recommended)");
    r.run(3000);
    CHECK(b.app->channel_count() == 1 && b.shows("Team"));
    // Paired, but out of reach since: without his key the link waits, though a
    // message without a key in it would be sent.
    Row q;
    q.start(q.a, "Ann");
    q.start(q.b, "Ben");
    q.b.mt_radio.in_range = false;
    q.a.link.in_range = q.b.link.in_range = true;
    REQUIRE(pair(q.a, q.b));
    CHECK(q.a.choose("Turn Bluetooth off") && q.a.choose("BE Ben") && q.a.choose("Message"));
    q.a.type(link.c_str());
    q.a.key(Key::select);
    q.run(8000);
    CHECK(!q.a.node.knows_key(q.b.app->node_number()) && !last(q.a)->attempts);
    CHECK(q.a.shows("Waits until only they can read it."));
}
}  // namespace

int main() {
    links();
    records_kept();
    made_shared_and_used();
    joining_twice_and_too_many();
    never_in_the_open();
    my_own_code();
    repeaters_keep_their_names();
    return meshable_test::summary("private_channels");
}
