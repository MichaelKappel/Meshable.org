// Contact card, message, storage, radio-settings and chat-log contracts.
#include "check.hpp"
#include "meshable/contacts/chat.hpp"
#include "meshable/version.hpp"
#include <set>
#include <string>

using namespace meshable::contacts;

namespace {

Card sample_card(std::uint8_t seed = 1) {
    Card c{};
    for (std::size_t i = 0; i < c.id.size(); ++i)
        c.id[i] = static_cast<std::uint8_t>(seed + i);
    c.model = Model::pager;
    c.firmware = {0, 1, 213};
    c.name.assign("Pager 3F2A");
    c.settings.meshtastic = {1, meshtastic::long_fast, 0};
    c.settings.meshcore = meshcore::presets[0].settings;
    return c;
}

Address addr(std::uint8_t last) {
    Address a{};
    a.bytes = {last, 2, 3, 4, 5, 6};
    return a;
}

void version_matches() {
    char text[16];
    std::snprintf(text, sizeof text, "%u.%u.%u",
                  static_cast<unsigned>(meshable::firmware_version.major),
                  static_cast<unsigned>(meshable::firmware_version.minor),
                  static_cast<unsigned>(meshable::firmware_version.patch));
    CHECK(std::string(text) == meshable::version_text);
#ifdef MESHABLE_PROJECT_VERSION
    CHECK(std::string(meshable::version_text) == MESHABLE_PROJECT_VERSION);
#endif
}

void text_fields() {
    Name n{};
    CHECK(n.empty());
    CHECK(n.assign("Pager 3F2A"));
    CHECK(n.view() == "Pager 3F2A");
    CHECK(!n.assign("this name is longer than twenty"));
    CHECK(n.view() == "Pager 3F2A");  // unchanged on rejection
    CHECK(!n.assign("tab\tname"));
    CHECK(n.assign(""));
    CHECK(n.empty());
}

void meshtastic_table() {
    std::set<unsigned> codes;
    for (const auto& r : meshtastic::regions) {
        CHECK(r.code != 0);
        CHECK(codes.insert(r.code).second);  // unique
        CHECK(r.lower_khz < r.upper_khz);
        CHECK(meshtastic::allows(r, r.default_preset));
        CHECK(meshtastic::region(r.code) == &r);
    }
    CHECK(codes.size() == 34);
    CHECK(!codes.count(15));  // UA_868 is undefined at the pinned commit
    CHECK(meshtastic::region(0) == nullptr);
    CHECK(meshtastic::region(15) == nullptr);
    CHECK(meshtastic::region(99) == nullptr);
    // Spot checks against the pinned source.
    const auto* us = meshtastic::region(1);
    REQUIRE(us);
    CHECK(std::string(us->name) == "US" && us->lower_khz == 902000 && us->upper_khz == 928000);
    const auto* eu = meshtastic::region(3);
    REQUIRE(eu);
    CHECK(eu->lower_khz == 869400 && eu->upper_khz == 869650 &&
          !meshtastic::allows(*eu, meshtastic::long_turbo));
    CHECK(meshtastic::allows(*eu, meshtastic::long_moderate));
    const auto* eu866 = meshtastic::region(29);
    REQUIRE(eu866);
    CHECK(eu866->default_preset == meshtastic::lite_fast &&
          !meshtastic::allows(*eu866, meshtastic::long_fast));
    const auto* ham = meshtastic::region(27);
    REQUIRE(ham);
    CHECK(ham->licensed && ham->default_preset == meshtastic::tiny_fast);
    CHECK(meshtastic::region(13)->upper_khz == 2483500);
    for (const auto& r : meshtastic::regions)
        CHECK(!meshtastic::allows(r, meshtastic::very_long_slow));
    CHECK(std::string(meshtastic::preset_name(meshtastic::medium_turbo)) == "Medium Turbo");
    CHECK(std::string(meshtastic::preset_name(200)) == "Unknown preset");
}

void settings_validity_and_match() {
    MeshtasticSettings none{}, us_lf{1, meshtastic::long_fast, 0},
        us_ls{1, meshtastic::long_slow, 0};
    CHECK(meshtastic::valid(none));
    CHECK(meshtastic::valid(us_lf));
    CHECK(!meshtastic::valid(MeshtasticSettings{0, 3, 0}));  // preset without a region
    CHECK(!meshtastic::valid(MeshtasticSettings{3, meshtastic::long_turbo, 0}));  // not in EU_868
    CHECK(!meshtastic::valid(MeshtasticSettings{15, 0, 0}));  // undefined region
    CHECK(compare(none, none) == Match::unset);
    CHECK(compare(us_lf, us_lf) == Match::same);
    CHECK(compare(us_lf, us_ls) == Match::different);
    CHECK(compare(us_lf, MeshtasticSettings{1, 0, 7}) == Match::different);  // other slot
    CHECK(compare(us_lf, none) == Match::they_unset);
    CHECK(compare(none, us_lf) == Match::we_unset);
    CHECK(compare(us_lf, MeshtasticSettings{99, 0, 0}) == Match::unsupported);
    CHECK(mismatch(Match::different) && mismatch(Match::we_unset) && mismatch(Match::they_unset));
    CHECK(!mismatch(Match::same) && !mismatch(Match::heard) && !mismatch(Match::unset));
    CHECK(adoptable(Match::different) && adoptable(Match::we_unset));
    CHECK(!adoptable(Match::they_unset) && !adoptable(Match::unsupported));

    const auto us = meshcore::presets[0].settings;
    CHECK(meshcore::valid(us));
    CHECK(us.frequency_khz == 910525 && us.bandwidth_hz == 62500 && us.spreading_factor == 7 &&
          us.coding_rate == 5);
    auto cr8 = us;
    cr8.coding_rate = 8;
    CHECK(compare(us, cr8) == Match::same);  // coding rate need not match
    auto sf8 = us;
    sf8.spreading_factor = 8;
    CHECK(compare(us, sf8) == Match::different);
    CHECK(!meshcore::valid(MeshCoreSettings{910525, 62000, 7, 5}));   // not a LoRa bandwidth
    CHECK(!meshcore::valid(MeshCoreSettings{910525, 62500, 13, 5}));  // SF out of range
    CHECK(!meshcore::valid(MeshCoreSettings{50000, 62500, 7, 5}));    // frequency out of range
    CHECK(meshcore::valid(MeshCoreSettings{2425000, 812500, 9, 5}));
    CHECK(!meshcore::valid(MeshCoreSettings{2425000, 62500, 9, 5}));
    CHECK(!meshcore::valid(MeshCoreSettings{0, 62500, 0, 0}));  // partial "not set"

    char text[40];
    describe(us_lf, text, sizeof text);
    CHECK(std::string(text) == "US Long Fast");
    describe(none, text, sizeof text);
    CHECK(std::string(text) == "Not set");
    describe(us, text, sizeof text);
    CHECK(std::string(text) == "910.525 MHz BW62.5 SF7 CR5");
    describe(MeshCoreSettings{869525, 250000, 11, 5}, text, sizeof text);
    CHECK(std::string(text) == "869.525 MHz BW250 SF11 CR5");
    char tiny[4];
    describe(us, tiny, sizeof tiny);
    CHECK(std::string(tiny) == "910");  // always terminated
}

void card_codec() {
    const auto card = sample_card();
    std::uint8_t wire[card_max];
    const auto n = encode(card, wire, sizeof wire);
    REQUIRE(n > 0);
    CHECK(n <= card_max);
    const auto back = decode_card(wire, n);
    REQUIRE(back);
    CHECK(*back == card);

    // Every truncation is rejected.
    for (std::size_t len = 0; len < n; ++len) {
        const auto cut = decode_card(wire, len);
        // A cut exactly at an extension boundary is a valid shorter card.
        if (cut) CHECK(cut->id == card.id);
    }
    CHECK(!decode_card(wire, 10));
    // Unknown extension from a newer release is skipped.
    std::uint8_t longer[card_max];
    std::memcpy(longer, wire, n);
    longer[n] = 0x7e;
    longer[n + 1] = 3;
    longer[n + 2] = longer[n + 3] = longer[n + 4] = 0xaa;
    const auto newer = decode_card(longer, n + 5);
    REQUIRE(newer);
    CHECK(newer->settings == card.settings);
    // Malformed extension lengths and duplicates reject the card.
    longer[n + 1] = 9;
    CHECK(!decode_card(longer, n + 5));
    std::uint8_t dup[card_max];
    std::memcpy(dup, wire, n);
    std::memcpy(dup + n, wire + n - 18, 6);  // repeat the Meshtastic extension
    CHECK(!decode_card(dup, n + 6));
    // Bad header, version, name.
    auto bad = [&](std::size_t at, std::uint8_t v) {
        std::uint8_t copy[card_max];
        std::memcpy(copy, wire, n);
        copy[at] = v;
        return !decode_card(copy, n);
    };
    CHECK(bad(0, 'X'));
    CHECK(bad(2, 2));
    CHECK(bad(24, 0));     // empty name
    CHECK(bad(25, 0x07));  // control character in name
    CHECK(bad(24, 21));    // name length beyond the field
    // Zero ID or empty name never encodes.
    auto zero = card;
    zero.id = {};
    CHECK(encode(zero, wire, sizeof wire) == 0);
    auto unnamed = card;
    unnamed.name = Name{};
    CHECK(encode(unnamed, wire, sizeof wire) == 0);
    CHECK(encode(card, wire, 10) == 0);  // capacity respected
    // Unknown model decodes as unknown, not rejected.
    std::uint8_t other[card_max];
    std::memcpy(other, wire, n);
    other[20] = 9;
    const auto unknown = decode_card(other, n);
    REQUIRE(unknown);
    CHECK(unknown->model == Model::unknown);
    // One byte for each part of the version, and 0.1.256 comes after 0.1.255.
    for (const unsigned patch : {0u, 236u, 255u, 256u, 257u, 511u, 512u, 999u}) {
        Card one{};
        one.id.fill(3);
        one.name.assign("Ann");
        one.firmware = {0, 1, static_cast<std::uint16_t>(patch)};
        std::uint8_t b[card_max];
        const auto length = encode(one, b, sizeof b);
        CHECK(b[21] == 0 && b[22] == 1 + patch / 256 && b[23] == patch % 256);
        const auto read = decode_card(b, length);
        REQUIRE(read);
        CHECK(read->firmware == one.firmware);
    }
}

void frame_codec() {
    Frame f{};
    f.id = 0x1122334455667788ull;
    f.text.assign("hello from the pager");
    f.sender.meshtastic = {1, meshtastic::long_fast, 0};
    std::uint8_t wire[frame_max];
    const auto n = encode(f, wire, sizeof wire);
    REQUIRE(n > 0);
    const auto back = decode_frame(wire, n);
    REQUIRE(back);
    CHECK(back->id == f.id && back->text == f.text && back->sender == f.sender);

    Frame full{};
    full.id = 1;
    std::string text(text_max, 'x');
    CHECK(full.text.assign(text));
    full.sender.meshcore = meshcore::presets[0].settings;
    const auto m = encode(full, wire, sizeof wire);
    CHECK(m == frame_max);
    CHECK(m <= 244);  // fits one ATT write at MTU 247
    REQUIRE(decode_frame(wire, m));

    Frame empty{};
    empty.id = 5;
    CHECK(encode(empty, wire, sizeof wire) == 0);
    Frame noid{};
    noid.text.assign("x");
    CHECK(encode(noid, wire, sizeof wire) == 0);
    const auto len = encode(f, wire, sizeof wire);
    std::uint8_t copy[frame_max];
    std::memcpy(copy, wire, len);
    copy[13] = 0x01;  // control character in text
    CHECK(!decode_frame(copy, len));
    std::memcpy(copy, wire, len);
    copy[3] = 2;  // unknown kind
    CHECK(!decode_frame(copy, len));
    std::memcpy(copy, wire, len);
    for (int i = 4; i < 12; ++i)
        copy[i] = 0;  // zero id
    CHECK(!decode_frame(copy, len));
    CHECK(!decode_frame(wire, 12));
    CHECK(!decode_frame(nullptr, 0));
}

void contact_book() {
    ContactBook book;
    const auto a = sample_card(1), b = sample_card(50);
    CHECK(book.put(addr(1), a) == ContactBook::Put::added);
    CHECK(book.put(addr(2), b) == ContactBook::Put::added);
    CHECK(book.size() == 2);
    CHECK(book.put(Address{}, a) == ContactBook::Put::invalid);
    // Same device, new address: updated in place.
    CHECK(book.put(addr(9), a) == ContactBook::Put::updated);
    CHECK(book.size() == 2 && book.find(addr(9)) && !book.find(addr(1)));
    // Same address now used by a reset device (new ID): replaces the stale entry.
    const auto c = sample_card(100);
    CHECK(book.put(addr(2), c) == ContactBook::Put::updated);
    CHECK(book.size() == 2 && book.find(c.id) && !book.find(b.id));
    // Known device takes an address another entry holds: the other is dropped.
    CHECK(book.put(addr(2), a) == ContactBook::Put::updated);
    CHECK(book.size() == 1 && book.find(a.id)->address == addr(2));

    auto* entry = book.find(addr(2));
    REQUIRE(entry);
    entry->heard = 2;
    auto changed = entry->card.settings;
    CHECK(!book.refresh(*entry, changed));
    CHECK(entry->heard == 2);
    changed.meshtastic.preset = meshtastic::long_slow;
    CHECK(book.refresh(*entry, changed));
    CHECK(entry->heard == 0);
    entry->heard = 6;
    book.forget_heard(Network::meshtastic);
    CHECK(entry->heard == 4);

    ContactBook full;
    for (unsigned i = 0; i < ContactBook::capacity; ++i)
        CHECK(full.put(addr(static_cast<std::uint8_t>(10 + i)),
                       sample_card(static_cast<std::uint8_t>(i * 7 + 1))) ==
              ContactBook::Put::added);
    CHECK(full.full());
    CHECK(full.put(addr(200), sample_card(222)) == ContactBook::Put::full);
    CHECK(full.remove(0) && !full.remove(99));
    CHECK(full.size() == ContactBook::capacity - 1);
}

// Known by what LoRa heard, before a card. These IDs are in saved lists since
// v0.1.222 and v0.1.232, so they stay as they are, byte for byte.
void people_heard_first() {
    std::array<std::uint8_t, 32> key{};
    for (std::size_t i = 0; i < key.size(); ++i)
        key[i] = static_cast<std::uint8_t>(0x40 + i);
    CHECK(heard_id(key) == (DeviceId{'M', 'C', 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
                                     0x49, 0x4a, 0x4b, 0x4c, 0x4d}));
    CHECK(heard_id(0x12345678u) == (DeviceId{'M', 'T', 0x78, 0x56, 0x34, 0x12}));

    ContactBook book;
    CHECK(!book.anyone_unpaired());
    auto by_key = sample_card(3);
    by_key.id = heard_id(key);
    by_key.meshcore_key = key;
    auto by_number = sample_card(4);
    by_number.id = heard_id(77u);
    by_number.node = 77;
    CHECK(book.put(addr(1), sample_card(20)) == ContactBook::Put::added && !book.anyone_unpaired());
    CHECK(book.put_remote(by_key) == ContactBook::Put::added && book.anyone_unpaired());
    CHECK(book.put_remote(by_number) == ContactBook::Put::added);
    auto card = sample_card(60);
    CHECK(!book.heard_as(card));
    card.meshcore_key = key;
    CHECK(book.heard_as(card) == std::size_t{1});
    card.node = 78;
    CHECK(book.heard_as(card) == std::size_t{1});
    card.node = 77;
    CHECK(book.heard_as(card) == std::size_t{2});
    // An entry is not its own double.
    CHECK(!book.heard_as(by_key) && !book.heard_as(by_number));

    // What proves a working network goes when the settings it stands for do.
    auto* third = book.at(2);
    third->heard = 2;
    by_number.name.assign("New name");
    CHECK(book.put_remote(by_number) == ContactBook::Put::updated && third->heard == 2 &&
          third->card.name == by_number.name);
    by_number.settings.meshtastic.preset = meshtastic::long_slow;
    CHECK(book.put_remote(by_number) == ContactBook::Put::updated && third->heard == 0);
    // A paired one keeps its settings and address; name, number and key are news.
    auto* first = book.at(0);
    first->heard = 4;
    auto news = sample_card(20);
    news.name.assign("Newest name");
    news.node = 5;
    news.meshcore_key = key;
    news.settings.meshtastic.preset = meshtastic::long_slow;
    CHECK(book.put_remote(news) == ContactBook::Put::updated && first->paired() &&
          first->heard == 4 && first->card.name == news.name && first->card.node == 5 &&
          first->card.meshcore_key == key && first->card.settings != news.settings);
    news.node = 0;
    news.meshcore_key = {};
    CHECK(book.put_remote(news) == ContactBook::Put::updated && first->card.node == 5 &&
          first->card.has_meshcore_key());
    // The last of several is found by its ID, and its new address is kept.
    CHECK(book.put(addr(9), by_number) == ContactBook::Put::updated && book.size() == 3 &&
          third->address == addr(9) && third->heard == 0);
    // It takes the address of an earlier one, which goes: the same person still.
    CHECK(book.put(addr(1), by_number) == ContactBook::Put::updated && book.size() == 2 &&
          book.find(by_number.id)->address == addr(1) && !book.find(news.id));
    auto* second = book.at(1);
    second->heard = 2;
    CHECK(second->heard_on(Network::meshtastic) && !second->heard_on(Network::meshcore));
    auto same = second->card;
    CHECK(book.put(addr(30), same) == ContactBook::Put::updated && second->heard == 2);
    same.settings.meshtastic.preset = meshtastic::long_fast;
    CHECK(book.put(addr(30), same) == ContactBook::Put::updated && second->heard == 0);
    const auto& read = book;
    CHECK(read.at(1) && !read.at(2) && !book.at(2) && !book.remove(2));
    CHECK(read.find_meshcore(second->card.meshcore_key) == nullptr && !read.find_node(0) &&
          read.find_node(77) == read.at(1));
    // Neither an ID, a name nor an address may be missing.
    auto bad = sample_card(90);
    bad.name = Name{};
    CHECK(book.put(addr(3), bad) == ContactBook::Put::invalid &&
          book.put_remote(bad) == ContactBook::Put::invalid);
    bad = sample_card(90);
    bad.id = DeviceId{};
    CHECK(book.put(addr(3), bad) == ContactBook::Put::invalid &&
          book.put_remote(bad) == ContactBook::Put::invalid);
    CHECK(book.put(Address{}, sample_card(90)) == ContactBook::Put::invalid && book.size() == 2);
}

// The messages of someone who turns out to be somebody on the list.
void chat_moves() {
    Chat chat;
    const auto old = sample_card(1).id, now_known = sample_card(2).id, other = sample_card(3).id;
    const auto text = [](const char* t) {
        MessageText m{};
        m.assign(t);
        return m;
    };
    // More than fit, so that the log has wrapped round.
    for (std::uint64_t i = 1; i <= Chat::capacity + 5; ++i) {
        Frame f{};
        f.id = i;
        f.text = text("x");
        CHECK(chat.receive(i % 2 ? old : other, f, i) == Chat::Arrival::added);
    }
    const auto mine = chat.queue(old, text("mine"), 900, 100);
    REQUIRE(mine);
    const auto unread = chat.unread(old);
    const auto n = chat.count(old), others = chat.count(other);
    CHECK(n > 20 && others > 20 && unread == n - 1);
    chat.move(old, now_known);
    CHECK(chat.count(old) == 0 && chat.unread(old) == 0 && chat.count(now_known) == n &&
          chat.unread(now_known) == unread && chat.count(other) == others);
    CHECK(static_cast<const Chat&>(chat).find(*mine)->peer == now_known);
    // A copy of a message that came before is known under the new ID as well.
    Frame again{};
    again.id = Chat::capacity + 5;
    again.text = text("x");
    CHECK(chat.receive(now_known, again, 200) == Chat::Arrival::duplicate);
    again.id = Chat::capacity + 4;
    CHECK(chat.receive(other, again, 200) == Chat::Arrival::duplicate);
    CHECK(chat.passed_on(*mine) && !chat.passed_on(*mine) && !chat.passed_on(12345));
    chat.erase(now_known);
    CHECK(chat.count(now_known) == 0 && chat.count(other) == others && chat.size() == others);
    std::uint64_t last = 0;
    for (std::size_t i = 0; i < chat.size(); ++i) {  // in their order still
        CHECK(chat.at(i)->id > last);
        last = chat.at(i)->id;
    }
}

void saved_record() {
    Saved s{};
    s.has_identity = true;
    s.id = sample_card(7).id;
    s.name.assign("T-Deck 91C0");
    s.bluetooth = true;
    s.settings.meshtastic = {3, meshtastic::long_moderate, 0};
    CHECK(s.book.put(addr(1), sample_card(1)) == ContactBook::Put::added);
    CHECK(s.book.put(addr(2), sample_card(60)) == ContactBook::Put::added);
    s.book.at(1)->heard = 2;
    std::uint8_t buf[saved_max];
    const auto n = encode(s, buf, sizeof buf);
    REQUIRE(n > 0);
    Saved back{};
    REQUIRE(decode(buf, n, back) == Load::ok);
    CHECK(back.has_identity && back.id == s.id && back.name == s.name && back.bluetooth);
    CHECK(back.settings == s.settings && back.book.size() == 2);
    CHECK(back.book.at(1)->heard == 2 && back.book.at(0)->card == sample_card(1));

    // Every single-byte corruption and truncation is detected.
    unsigned detected = 0;
    for (std::size_t i = 0; i < n; ++i) {
        std::uint8_t copy[saved_max];
        std::memcpy(copy, buf, n);
        copy[i] ^= 0x40;
        Saved out{};
        detected += decode(copy, n, out) == Load::corrupt;
        CHECK(!out.has_identity && !out.book.size());  // nothing partial leaks out
    }
    CHECK(detected == n);
    for (std::size_t len = 0; len < n; ++len) {
        Saved out{};
        CHECK(decode(buf, len, out) == Load::corrupt);
    }
    // A fresh device with no identity round-trips too.
    Saved fresh{};
    const auto m = encode(fresh, buf, sizeof buf);
    REQUIRE(m > 0);
    Saved out{};
    CHECK(decode(buf, m, out) == Load::ok && !out.has_identity && !out.bluetooth);
    // Invalid own settings are never written.
    Saved bad = s;
    bad.settings.meshtastic.region = 15;
    CHECK(encode(bad, buf, sizeof buf) == 0);
    Saved worst{};
    worst.has_identity = true;
    worst.id = sample_card(3).id;
    worst.name.assign("12345678901234567890");
    for (unsigned i = 0; i < ContactBook::capacity; ++i) {
        auto c = sample_card(static_cast<std::uint8_t>(i * 9 + 1));
        c.name.assign("abcdefghijklmnopqrst");
        worst.book.put(addr(static_cast<std::uint8_t>(i + 1)), c);
    }
    CHECK(encode(worst, buf, sizeof buf) > 0);
}

DeviceId peer(std::uint8_t seed) {
    return sample_card(seed).id;
}

MessageText text(const char* s) {
    MessageText t{};
    t.assign(s);
    return t;
}

void chat_delivery() {
    Chat chat;
    const auto p = peer(1);
    const auto token = chat.queue(p, text("hi"), 11, 1000);
    REQUIRE(token);
    CHECK(chat.due(1000) && chat.due(1000)->token == *token);
    chat.attempt(*token, 1000);
    // On its way: not sent again, and shown as on its way, until its result is
    // in or was lost.
    CHECK(!chat.due(1000) && !chat.due(1000 + Chat::flight_ms - 1) &&
          chat.at(0)->status == Status::sending && chat.due(1000 + Chat::flight_ms));
    CHECK(chat.not_delivered(*token, Failure::out_of_range, 2000));
    CHECK(chat.at(0)->status == Status::waiting);
    CHECK(!chat.due(2000));
    CHECK(!chat.due(11999));
    CHECK(chat.due(12000));  // first retry after 10 s
    chat.attempt(*token, 12000);
    chat.not_delivered(*token, Failure::out_of_range, 12000);
    CHECK(!chat.due(31999) && chat.due(32000));  // then 20 s
    chat.reachable(p, 15000);
    CHECK(chat.due(15000));  // heard from them: retry now
    chat.attempt(*token, 15000);
    CHECK(chat.delivered(*token, false) && !chat.at(0)->proven);
    CHECK(!chat.delivered(*token, false));  // idempotent
    CHECK(chat.at(0)->status == Status::delivered && !chat.due(99999999));
    // A receipt that proves itself counts even after one that does not; one
    // without proof takes nothing back, and a late failure changes nothing.
    CHECK(chat.delivered(*token, true) && chat.at(0)->proven);
    CHECK(!chat.delivered(*token, false) && chat.at(0)->proven);
    CHECK(!chat.not_delivered(*token, Failure::out_of_range, 16000) && chat.at(0)->proven);

    // Busy retries quickly; rejection and broken bonds stop at once.
    const auto t2 = chat.queue(p, text("two"), 12, 0);
    chat.attempt(*t2, 0);
    chat.not_delivered(*t2, Failure::busy, 100);
    CHECK(!chat.due(2099) && chat.due(2100));
    chat.not_delivered(*t2, Failure::security, 3000);
    CHECK(chat.at(1)->status == Status::failed);
    CHECK(!chat.not_delivered(*t2, Failure::out_of_range, 4000));
    CHECK(chat.retry(*t2, 5000) && chat.due(5000));
    // Gives up after the retry window.
    chat.attempt(*t2, 5000);
    chat.not_delivered(*t2, Failure::out_of_range, 5000 + Chat::give_up_ms);
    CHECK(chat.at(1)->status == Status::failed);
    CHECK(!chat.delivered(0, true) && !chat.sent(0) && !chat.not_delivered(999, Failure::busy, 0));
    // Over the air the pauses are longer (v0.1.251), since others pass every
    // try on; the last try comes when it is time to give up, not after it.
    MessageText words{};
    words.assign("far away");
    const auto far = chat.queue(p, words, 9, 0);
    REQUIRE(far);
    const auto* entry = static_cast<const Chat&>(chat).find(*far);
    std::uint64_t now = 0;
    for (const std::uint64_t pause : {20000u, 60000u, 120000u, 240000u, 240000u}) {
        chat.attempt(*far, now);
        chat.not_delivered(*far, Failure::out_of_range, now, true);
        CHECK(entry->status == Status::waiting && entry->due == now + pause);
        now = entry->due;
    }
    chat.attempt(*far, now);
    chat.not_delivered(*far, Failure::out_of_range, now, true);
    CHECK(entry->due == Chat::give_up_ms);
    chat.reachable(p, now + 5);
    CHECK(entry->due == now + 5);
    chat.not_delivered(*far, Failure::busy, now, true);
    CHECK(entry->due == now + 2000);
    chat.attempt(*far, Chat::give_up_ms);
    chat.not_delivered(*far, Failure::out_of_range, Chat::give_up_ms, true);
    CHECK(entry->status == Status::failed);

    // A message written before a random source exists gets its id once.
    const auto t3 = chat.queue(p, text("offline"), 0, 0);
    REQUIRE(t3);
    CHECK(chat.due(0)->id == 0);
    CHECK(!chat.assign(*t3, 0));
    CHECK(chat.assign(*t3, 4242));
    CHECK(!chat.assign(*t3, 5151));  // fixed across retries
    CHECK(chat.at(chat.size() - 1)->id == 4242);
}

void chat_receive_and_capacity() {
    Chat chat;
    const auto a = peer(1), b = peer(2);
    Frame f{};
    f.id = 77;
    f.text = text("hello");
    CHECK(chat.receive(a, f, 1) == Chat::Arrival::added);
    CHECK(chat.receive(a, f, 2) == Chat::Arrival::duplicate);
    CHECK(chat.receive(b, f, 3) == Chat::Arrival::added);  // same id, other sender
    CHECK(chat.unread() == 2 && chat.unread(a) == 1);
    chat.read(a);
    CHECK(chat.unread() == 1 && chat.unread(a) == 0);
    CHECK(chat.count(a) == 1);

    // Undelivered messages are never evicted; finished ones are, oldest first.
    Chat log;
    for (unsigned i = 0; i < Chat::capacity; ++i)
        CHECK(log.queue(a, text("x"), i + 1, 0));
    CHECK(!log.queue(a, text("overflow"), 999, 0));
    Frame g{};
    g.id = 5000;
    g.text = text("in");
    CHECK(log.receive(b, g, 0) == Chat::Arrival::full);
    CHECK(log.sent(1) && !log.sent(1));  // to a channel: finished once it is on the air
    CHECK(!log.not_delivered(1, Failure::busy, 0) && log.at(0)->status == Status::sent);
    CHECK(log.queue(a, text("fits"), 1000, 0));
    CHECK(log.size() == Chat::capacity);
    CHECK(log.at(0)->id == 2);  // the finished first entry made room
    log.erase(a);
    CHECK(log.size() == 0);

    // Duplicate suppression covers the most recent 32 arrivals, which spans
    // the sender's retry window; older ids are not remembered.
    Chat ring;
    Frame first{};
    first.id = 1;
    first.text = text("first");
    ring.receive(a, first, 0);
    for (unsigned i = 0; i + 1 < Chat::seen_capacity; ++i) {
        Frame h{};
        h.id = 100 + i;
        h.text = text("y");
        ring.receive(b, h, 0);
    }
    CHECK(ring.receive(a, first, 0) == Chat::Arrival::duplicate);
    Frame last{};
    last.id = 999;
    last.text = text("z");
    ring.receive(b, last, 0);
    CHECK(ring.receive(a, first, 0) == Chat::Arrival::added);
}

// Details nothing checked until planted bugs survived there (v0.1.247).
void chat_details() {
    const auto a = peer(1), b = peer(2);
    Chat chat;
    CHECK(!chat.at(0) && !chat.retry(1, 0) && !chat.assign(1, 5));
    // Hearing from one contact speeds up only what waits for that contact.
    const auto ta = chat.queue(a, text("to a"), 1, 0), tb = chat.queue(b, text("to b"), 2, 0);
    REQUIRE(ta && tb);
    for (const auto t : {*ta, *tb}) {
        chat.attempt(t, 0);
        chat.not_delivered(t, Failure::out_of_range, 0);
    }
    chat.reachable(b, 100);
    REQUIRE(chat.due(100));
    CHECK(chat.due(100)->peer == b && !Chat::is_due(*chat.at(0), 100) && !chat.at(2));
    // Later tries come after 10, 20, 40 and then always 60 seconds.
    std::uint64_t now = 10000;
    for (const std::uint64_t pause : {20000u, 40000u, 60000u, 60000u}) {
        chat.attempt(*ta, now);
        chat.not_delivered(*ta, Failure::out_of_range, now);
        CHECK(!Chat::is_due(*chat.at(0), now + pause - 1) &&
              Chat::is_due(*chat.at(0), now + pause));
        now += pause;
    }
    // Only a message given up can be sent again by hand.
    CHECK(!chat.retry(*ta, now) && chat.delivered(*tb, false) && !chat.retry(*tb, now));
    // Making room in the middle keeps the order of the rest.
    Chat log;
    for (unsigned i = 0; i < Chat::capacity; ++i)
        CHECK(log.queue(i % 2 ? a : b, text("x"), i + 1, 0));
    CHECK(log.delivered(6, true) && log.queue(a, text("new"), 1000, 0));
    for (std::size_t i = 0; i + 1 < Chat::capacity; ++i)
        CHECK(log.at(i)->id == i + 1 + (i >= 5));
    CHECK(log.at(Chat::capacity - 1)->id == 1000);
    // Forgetting a contact forgets what they sent, and nobody else's.
    Chat two;
    Frame f{};
    f.id = 7;
    f.text = text("hello");
    CHECK(two.receive(a, f, 0) == Chat::Arrival::added &&
          two.receive(b, f, 0) == Chat::Arrival::added);
    two.erase(a);
    CHECK(two.size() == 1 && two.at(0)->peer == b);
    CHECK(two.receive(b, f, 0) == Chat::Arrival::duplicate &&
          two.receive(a, f, 0) == Chat::Arrival::added);
}

}  // namespace

int main() {
    version_matches();
    text_fields();
    meshtastic_table();
    settings_validity_and_match();
    card_codec();
    frame_codec();
    contact_book();
    people_heard_first();
    chat_moves();
    saved_record();
    chat_delivery();
    chat_receive_and_capacity();
    chat_details();
    return meshable_test::summary("contacts_contract");
}
