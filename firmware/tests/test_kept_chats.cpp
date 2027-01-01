// Conversations on an SD card (v0.1.252): the file byte by byte, what a
// restart, a swapped card and a deletion leave of them, and which message goes
// when the log is full.
#include "meshable/base/bytes.hpp"
#include "check.hpp"
#include "contacts_sim.hpp"
#include "kept_card.hpp"
#include "mesh_air.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/place/path_note.hpp"
#include <memory>
#include <optional>
#include <string>
#include <utility>

using namespace sim;

namespace {
using Bytes = std::vector<std::uint8_t>;

DeviceId person(std::uint8_t n) {
    DeviceId id{};
    id.fill(n);
    return id;
}
MessageText words(std::string_view s) {
    MessageText t{};
    CHECK(t.assign(s));
    return t;
}
Frame frame(std::uint64_t id, std::string_view s) {
    Frame f{};
    f.id = id;
    f.text = words(s);
    return f;
}
Bytes payload(const DeviceId& owner, const Chat& chat) {
    Bytes b(chat_file::kind.payload_max);
    b.resize(chat_file::encode(owner, chat, b.data(), b.size()));
    return b;
}
bool reads(const DeviceId& owner, const Bytes& b, Chat& out,
           std::uint8_t version = chat_file::kind.version) {
    const Bytes exact(b.begin(), b.end());  // ASan sees a read past the end
    return chat_file::decode(owner, exact.data(), exact.size(), out, 5000, version);
}

// ---- the file -----------------------------------------------------------------
void byte_by_byte() {
    auto chat = std::make_unique<Chat>();
    CHECK(chat->receive(person(2), frame(0x1122334455667788u, "Hi"), 1, 0xa1b2c3d4u) ==
          Chat::Arrival::added);
    const auto token = chat->queue(person(3), words("Yo"), 0x99, 2);
    REQUIRE(token.has_value());
    CHECK(chat->passed_on(*token) && chat->delivered(*token, true));
    chat->stamp(0x6b2f4d18u, 2);  // both of the same second
    Bytes want(16, 1);
    const Bytes first{2,    0,    0,                                   // unread; received; -
                      0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,  // number
                      0xd4, 0xc3, 0xb2, 0xa1,                          // and on MeshCore
                      0x18, 0x4d, 0x2f, 0x6b};                         // when it came
    want.insert(want.end(), first.begin(), first.end());
    want.insert(want.end(), 16, 2);
    want.insert(want.end(), {2, 'H', 'i'});
    want.insert(want.end(),
                {1 | 4 | 8, 3, 0, 0x99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x18, 0x4d, 0x2f, 0x6b});
    want.insert(want.end(), 16, 3);
    want.insert(want.end(), {2, 'Y', 'o'});
    CHECK(payload(person(1), *chat) == want);

    auto back = std::make_unique<Chat>();
    REQUIRE(reads(person(1), want, *back));
    REQUIRE(back->size() == 2);
    const auto &in = *back->at(0), &out = *back->at(1);
    CHECK(in.direction == Direction::incoming && in.status == Status::received && in.unread &&
          in.id == 0x1122334455667788u && in.also == 0xa1b2c3d4u && in.peer == person(2) &&
          in.text.view() == "Hi" && !in.proven && !in.passed_on && in.when == 0x6b2f4d18u &&
          in.earlier);
    CHECK(out.direction == Direction::outgoing && out.status == Status::delivered && out.proven &&
          out.passed_on && !out.unread && out.id == 0x99 && out.peer == person(3) && out.token);
    CHECK(back->unread() == 1 && back->epoch() == 0 && back->erasures() == 0);
    // A copy that comes late, over either network, is still the same message.
    CHECK(back->receive(person(2), frame(0x55667788u, "Hi"), 9) == Chat::Arrival::duplicate);
    CHECK(back->receive(person(2), frame(0xa1b2c3d4u, "Hi"), 9) == Chat::Arrival::duplicate);
    CHECK(back->receive(person(4), frame(0x55667788u, "Hi"), 9) == Chat::Arrival::added);

    // Not somebody else's messages, and nothing that is cut off or damaged.
    for (const auto& [owner, bytes] : {std::pair{person(2), want}, std::pair{person(1), Bytes{}},
                                       std::pair{person(1), Bytes(15, 1)}}) {
        auto none = std::make_unique<Chat>();
        CHECK(!reads(owner, bytes, *none) && none->size() == 0);
    }
    const std::size_t seams[] = {16, 16 + 38};  // after the owner, after a message
    for (std::size_t n = 0; n < want.size(); ++n) {
        auto cut = std::make_unique<Chat>();
        const bool seam = n == seams[0] || n == seams[1];
        CHECK(reads(person(1), Bytes(want.begin(), want.begin() + static_cast<std::ptrdiff_t>(n)),
                    *cut) == seam);
        if (!seam) CHECK(cut->size() == 0);
    }
    const auto refuses = [&](std::size_t at, std::uint8_t value) {
        auto bad = want;
        bad[at] = value;
        auto none = std::make_unique<Chat>();
        return !reads(person(1), bad, *none) && none->size() == 0;
    };
    CHECK(refuses(16, 16) && refuses(17, 5) && refuses(18, 9));  // no such flag, state, failure
    CHECK(refuses(16, 3) && refuses(17, 1));                     // sent, but received; the reverse
    CHECK(refuses(51, 0) && refuses(52, 31) && refuses(53, 127));
    CHECK(refuses(51, 201));
    // The last of each kind is one of them.
    auto last = want;
    last[54] = 15;
    last[55] = 4;
    last[56] = static_cast<std::uint8_t>(Failure::too_long);
    auto kept = std::make_unique<Chat>();
    REQUIRE(reads(person(1), last, *kept) && kept->size() == 2);
    CHECK(kept->at(1)->status == Status::failed && kept->at(1)->failure == Failure::too_long &&
          kept->at(1)->unread && kept->at(1)->proven);

    // As v0.1.252 wrote them, without the times: read whole, times not known.
    auto before = want;
    before.erase(before.begin() + 16 + 38 + 15, before.begin() + 16 + 38 + 19);
    before.erase(before.begin() + 16 + 15, before.begin() + 16 + 19);
    auto old = std::make_unique<Chat>();
    REQUIRE(reads(person(1), before, *old, 1) && old->size() == 2);
    CHECK(old->at(0)->text.view() == "Hi" && old->at(0)->when == 0 && old->at(0)->earlier &&
          old->at(1)->text.view() == "Yo" && old->at(1)->peer == person(3));
    old->stamp(0x6b2f4d18u, 9000);  // nobody knows when that was
    CHECK(old->at(0)->when == 0 && old->epoch() == 0);
    auto mixed = std::make_unique<Chat>();
    CHECK(!reads(person(1), before, *mixed) && mixed->size() == 0);
}

void every_state() {
    auto chat = std::make_unique<Chat>();
    std::array<std::uint32_t, 5> t{};
    for (std::size_t i = 0; i < t.size(); ++i)
        t[i] = *chat->queue(person(2), words(std::string(1, static_cast<char>('a' + i))), i + 1, 0);
    chat->attempt(t[0], 0);  // on its way
    chat->not_delivered(t[1], Failure::out_of_range, 0);
    chat->sent(t[2]);
    chat->delivered(t[3], false);
    chat->not_delivered(t[4], Failure::security, 0);
    auto back = std::make_unique<Chat>();
    REQUIRE(reads(person(1), payload(person(1), *chat), *back) && back->size() == 5);
    const Status want[] = {Status::failed, Status::failed, Status::sent, Status::delivered,
                           Status::failed};
    for (std::size_t i = 0; i < 5; ++i)
        CHECK(back->at(i)->status == want[i]);
    CHECK(back->at(1)->failure == Failure::none && back->at(4)->failure == Failure::security);
    CHECK(!back->at(3)->proven);
    // Nothing goes out by itself, ever; asked for, it goes as the same message.
    CHECK(!back->due(0) && !back->due(~0ull));
    back->reachable(person(2), 6000);
    CHECK(!back->due(6000));
    CHECK(back->retry(back->at(0)->token, 6000));
    const auto* e = back->due(6000);
    CHECK(e && e->id == 1 && e->text.view() == "a");
    // What a card keeps does not change with every try.
    const auto epoch = back->epoch();
    back->attempt(e->token, 6001);
    back->not_delivered(e->token, Failure::out_of_range, 6002);
    back->reachable(person(2), 6003);
    CHECK(back->epoch() == epoch);
    back->read(person(2));  // nothing was unread
    CHECK(back->epoch() == epoch);
}

void largest() {
    auto chat = std::make_unique<Chat>();
    const std::string longest(text_max, 'x');
    for (std::size_t i = 0; i < Chat::capacity; ++i)
        CHECK(chat->receive(person(2), frame(i + 1, longest), 0) == Chat::Arrival::added);
    const auto b = payload(person(1), *chat);
    CHECK(b.size() == chat_file::kind.payload_max);
    Bytes file(chat_file::file_max);
    std::copy(b.begin(), b.end(), file.begin() + card_file::header);
    CHECK(card_file::finish(chat_file::kind, file.data(), file.size(), 7, b.size()) == file.size());
    CHECK(card_file::finish(chat_file::kind, file.data(), file.size() - 1, 7, b.size()) == 0);
    const auto f = card_file::read(chat_file::kind, file.data(), file.size());
    CHECK(f.state == card_file::Check::ok && f.generation == 7 && f.length == b.size());
    auto back = std::make_unique<Chat>();
    CHECK(chat_file::decode(person(1), f.payload, f.length, *back, 0) &&
          back->size() == Chat::capacity && back->unread() == Chat::capacity);
    // One more message than there is room for: the rest is taken.
    auto more = b;
    more.insert(more.end(), b.begin() + 16, b.begin() + 16 + chat_file::message_max);
    auto full = std::make_unique<Chat>();
    CHECK(reads(person(1), more, *full) && full->size() == Chat::capacity);
    CHECK(f.version == 2);
    // A later format is told from damage, and so is one that never was.
    file[4] = 3;
    CHECK(card_file::read(chat_file::kind, file.data(), file.size()).state ==
          card_file::Check::damaged);
    const auto sum = crc32(file.data(), file.size() - 4);
    meshable::base::put_little32(file.data() + file.size() - 4, sum);
    CHECK(card_file::read(chat_file::kind, file.data(), file.size()).state ==
          card_file::Check::newer);
    file[4] = 0;
    meshable::base::put_little32(file.data() + file.size() - 4,
                                 crc32(file.data(), file.size() - 4));
    CHECK(card_file::read(chat_file::kind, file.data(), file.size()).state ==
          card_file::Check::newer);
}

// ---- a full log ------------------------------------------------------------------
void friends_stay() {
    auto chat = std::make_unique<Chat>();
    const auto channel = App::everyone_id();
    for (std::uint64_t i = 0; i < 3; ++i)
        CHECK(chat->receive(person(2), frame(100 + i, "from a friend"), i) == Chat::Arrival::added);
    const auto waits = chat->queue(channel, words("mine"), 1, 3);
    for (std::uint64_t i = 0; i < 500; ++i)
        CHECK(chat->receive(channel, frame(1000 + i, std::to_string(i)), 10 + i) ==
              Chat::Arrival::added);
    CHECK(chat->size() == Chat::capacity && chat->count(person(2)) == 3);
    CHECK(std::as_const(*chat).find(*waits) != nullptr);  // not sent yet, so it stays
    // The newest of the channel are there, in order.
    const auto n = chat->count(channel) - 1;
    CHECK(n == Chat::capacity - 4);
    for (std::size_t i = 0; i < n; ++i)
        CHECK(chat->at(chat->size() - n + i)->text.view() == std::to_string(500 - n + i));
    // The longest conversation gives way, whoever it is with.
    for (std::uint64_t i = 0; i < 60; ++i)
        (void)chat->receive(person(3), frame(5000 + i, "talks a lot"), 900 + i);
    CHECK(chat->count(person(2)) == 3);
    const auto a = chat->count(channel), b = chat->count(person(3));
    CHECK(a + b + 3 == Chat::capacity && (a > b ? a - b : b - a) <= 1);
}

// ---- whole devices ------------------------------------------------------------------
struct CardDevice : Hands<CardDevice> {
    FakeLink link;
    MemoryStore own;
    std::optional<CardSlot> slot{std::in_place, own};
    std::optional<App> app;
    std::uint64_t now = 1000;
    CardDevice(Air& air, std::uint8_t last) : link(air, last) { air.links.push_back(&link); }
    void boot() {
        app.reset();
        slot.emplace(own, slot->card);
        app.emplace(link, slot->ids, Model::pager, Version{0, 1, 252}, pager_keys);
        app->show();
        tick();
        tick();
    }
    void tick(std::uint64_t ms = 10) {
        now += ms;
        slot->step();
        app->service(now);
        slot->step();
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
    std::vector<std::string> log() const {
        std::vector<std::string> v;
        for (std::size_t i = 0; i < app->chat().size(); ++i)
            v.emplace_back(app->chat().at(i)->text.view());
        return v;
    }
};
using Log = std::vector<std::string>;

struct Pair {
    Air air;
    CardFiles card, other;
    CardDevice a{air, 0x10}, b{air, 0x20};
    Pair() {
        a.slot->insert(card);
        a.boot();
        b.boot();
        for (auto* d : {&a, &b})
            CHECK(d->choose("Turn Bluetooth on"));
        run(3);
        for (auto* d : {&a, &b})
            CHECK(d->choose("Pair a nearby device"));
        run(4, App::settle_ms);
        for (auto* d : {&a, &b})
            d->key(Key::character, 'y');
        run(4);
        for (auto* d : {&a, &b})
            d->key(Key::back);
        CHECK(a.app->state().book.size() == 1 && b.app->state().book.size() == 1);
    }
    void run(int n, std::uint64_t ms = 10) {
        for (int i = 0; i < n; ++i) {
            a.tick(ms);
            b.tick(ms);
        }
    }
    void say(CardDevice& from, const char* text) {
        while (from.app->view() != App::View::list)
            from.key(Key::back);
        CHECK(from.choose(&from == &a ? "Pager 3F20" : "Pager 3F10") && from.choose("Message"));
        from.type(text);
        from.key(Key::select);
        run(3);
        while (from.app->view() != App::View::list)
            from.key(Key::back);
    }
};

void over_a_restart() {
    Pair p;
    p.say(p.a, "one");
    p.say(p.b, "two");
    CHECK(p.a.app->unread() == 1);
    p.a.boot();
    CHECK(p.a.log() == Log({"one", "two"}) && p.a.app->unread() == 1);
    p.run(3);
    p.b.link.in_range = false;
    p.say(p.a, "three");  // on its way when the device goes off
    CHECK(p.card.chat_writes > 0 && p.card.holds("three"));
    p.a.boot();
    p.run(3);
    REQUIRE(p.a.log() == Log({"one", "two", "three"}) && p.a.app->unread() == 0);
    CHECK(p.a.app->chat().at(0)->status == Status::delivered);
    CHECK(p.a.app->chat().at(2)->status == Status::failed);
    const auto writes = p.card.chat_writes;
    p.run(50);
    CHECK(p.card.chat_writes == writes);  // nothing changed, nothing written
    // It stays unsent until its writer says so, and is then sent once.
    p.b.link.in_range = true;
    p.say(p.b, "back");
    p.run(20, 60000);
    CHECK(p.b.app->unread() == 0);
    CHECK(p.a.choose("Pager 3F20") && p.a.choose("Message"));
    CHECK(p.a.shows("Not sent. Send empty to retry.") && p.a.app->unread() == 0);
    p.a.key(Key::select);
    p.run(3);
    CHECK(p.b.app->unread() == 1 && p.b.log().back() == "three");
    // Read is kept as well.
    p.a.boot();
    CHECK(p.a.app->unread() == 0 && p.a.app->chat().at(2)->status == Status::delivered);
    // Without a card, a restart is the end of it, and nothing was stored.
    CHECK(p.b.log().size() == 4);
    CHECK(!p.b.shows("Messages") && p.b.choose("My radio settings") &&
          p.b.shows("Messages: kept until a restart"));
    p.b.boot();
    CHECK(p.b.log().empty() && p.b.own.blobs.empty());
    CHECK(p.a.choose("My radio settings") && p.a.shows("Messages: kept on this SD card"));
}

void swapped_cards() {
    Pair p;
    p.say(p.b, "for the card");
    p.a.slot->remove();
    p.run(3);
    CHECK(p.a.log().empty() && p.a.app->unread() == 0);  // the device's own identity
    p.a.slot->insert(p.other);                           // a new card: a new identity
    p.run(3);
    CHECK(p.a.log().empty());
    p.a.slot->remove();
    p.run(3);
    p.a.slot->insert(p.card);
    p.run(3);
    CHECK(p.a.log() == Log({"for the card"}) && p.a.app->unread() == 1);
    CHECK(p.other.chats[0].empty() && p.other.chats[1].empty());
    // The conversation files of one card copied to another: not its messages.
    p.a.slot->remove();
    p.run(3);
    CardFiles copy;
    p.a.slot->insert(copy);
    p.run(3);
    CHECK(p.a.choose("Turn Bluetooth on"));
    p.run(3);
    CHECK(p.a.choose("Pair a nearby device"));  // makes an identity
    p.run(3);
    CHECK(!copy.identity[1].empty());
    p.a.slot->remove();
    p.run(3);
    copy.chats[0] = p.card.chats[0];
    copy.chats[1] = p.card.chats[1];
    CHECK(copy.holds("for the card"));
    p.a.slot->insert(copy);
    p.run(5);
    CHECK(p.a.log().empty() && !copy.holds("for the card"));
}

void deleted_is_deleted() {
    Pair p;
    p.say(p.a, "secret one");
    p.say(p.b, "secret two");
    CHECK(p.card.holds("secret one") && p.card.holds("secret two"));
    CHECK(p.a.choose("Pager 3F20") && p.a.choose("Delete messages"));
    CHECK(p.a.app->view() == App::View::clear && p.a.shows("Your conversation with") &&
          p.a.shows("> Keep them"));
    p.a.key(Key::select);
    CHECK(p.a.app->view() == App::View::contact && p.a.log().size() == 2);
    CHECK(p.a.choose("Delete messages"));
    p.a.key(Key::back);
    CHECK(p.a.log().size() == 2);
    CHECK(p.a.choose("Delete messages") && p.a.choose("Delete them"));
    p.run(4);
    CHECK(p.a.log().empty() && p.a.shows("Messages deleted.") && !p.a.shows("Delete messages"));
    CHECK(!p.card.holds("secret"));  // in neither copy
    CHECK(p.a.app->state().book.size() == 1);
    // All of them, from the settings; the row is there while there are any.
    p.say(p.b, "secret three");
    p.a.key(Key::back);
    CHECK(p.a.choose("My radio settings") && p.a.choose("Delete all messages"));
    CHECK(p.a.shows("All conversations are deleted") && p.a.choose("Delete them"));
    p.run(4);
    CHECK(p.a.app->view() == App::View::settings && !p.a.shows("Delete all messages"));
    CHECK(p.a.log().empty() && !p.card.holds("secret"));
    // With the contact.
    p.say(p.b, "secret four");
    CHECK(p.card.holds("secret four"));
    p.a.key(Key::back);
    CHECK(p.a.choose("Pager 3F20") && p.a.choose("Remove contact"));
    p.a.key(Key::character, 'y');
    p.run(4);
    CHECK(!p.card.holds("secret") && p.a.app->state().book.size() == 0);
    p.a.boot();
    CHECK(p.a.log().empty());
}

// Messages of someone who was removed on a device that does not know these
// files: they are not in the list, so they must not count as unread.
void removed_elsewhere() {
    Pair p;
    const auto before = p.card.identity[p.card.identity_writes & 1u];
    p.say(p.b, "from nobody");
    p.a.slot->remove();
    p.run(3);
    Saved s{};
    const auto f = CardFiles::newest(identity_file::kind, p.card.identity);
    REQUIRE(f.payload);
    {
        CardSlot old{p.b.own};
        old.insert(p.card);
        old.ids.switch_identity();
        CHECK(old.ids.load(s) == StoreRead::ok && s.book.size() == 1);
        s.book.remove(0);
        CHECK(old.ids.save(s));
        old.step();
    }
    p.a.slot->insert(p.card);
    p.run(5);
    CHECK(p.a.app->state().book.size() == 0 && p.a.app->unread() == 0 && p.a.log().empty());
    CHECK(!p.card.holds("from nobody"));
}

// A version from before v263 took the pieces of a path for messages and kept them
// (owner's photo of 2026-12-31). The words around them stay.
void pieces_of_a_path() {
    meshable::places::PathWriter w(5, 0, false);
    CHECK(w.add({{40000000, -90000000}, 1798000000}) && w.add({{40001000, -90001000}, 1798000060}));
    const char* piece = w.line();
    Pair p;
    p.say(p.b, "one");
    const auto peer = p.a.app->state().book.at(0)->card.id;
    const auto me = p.a.app->state().id;
    p.a.slot->remove();
    p.run(3);
    {
        CardSlot old{p.b.own};
        old.insert(p.card);
        old.ids.switch_identity();
        auto log = std::make_unique<Chat>();
        REQUIRE(old.ids.load_chats(me, *log, 0));
        (void)log->receive(peer, frame(77, piece), 1);
        (void)log->receive(peer, frame(78, "My path: by the river"), 2);
        old.ids.keep_chats(me, *log, false);
        old.step();
    }
    CHECK(p.card.holds("My path: A"));
    p.a.slot->insert(p.card);
    p.run(5);
    CHECK(p.a.log() == Log({"one", "My path: by the river"}));
    p.a.boot();
    p.run(3);
    CHECK(p.a.log().size() == 2);
    // One that comes now is no message either, on a device without places too.
    p.say(p.b, "two");
    const auto before = p.a.log().size();
    CHECK(before == 3);
}

// Starting over with a card whose record cannot be read takes the messages too.
void starting_over() {
    Pair p;
    p.say(p.b, "left behind");
    p.a.slot->remove();
    p.run(3);
    {
        CardSlot edit{p.b.own};
        edit.insert(p.card);
        edit.ids.switch_identity();
        Saved s{};
        CHECK(edit.ids.load(s) == StoreRead::ok);
        std::uint8_t record[saved_max];
        const auto n = encode(s, record, sizeof record);
        const auto newer = from_a_newer_version({record, record + n});
        CHECK(edit.ids.save_blob(records::contacts, newer.data(), newer.size()));
        edit.step();
    }
    p.a.slot->insert(p.card);
    p.run(3);
    CHECK(p.a.app->view() == App::View::unreadable && p.a.log().empty());
    CHECK(p.card.holds("left behind"));  // nothing is lost before the user decides
    CHECK(p.a.choose("Erase them"));
    p.run(3);
    CHECK(p.a.choose("Turn Bluetooth on"));
    p.run(3);
    CHECK(p.a.choose("Pair a nearby device"));  // a new identity
    p.run(4);
    CHECK(!p.card.holds("left behind") && p.a.log().empty());
}

// ---- channels -----------------------------------------------------------------------
struct Radio : Hands<Radio> {
    FakeLink link;
    MemoryStore own;
    std::optional<CardSlot> slot{std::in_place, own};
    MeshRadio &mt_radio, &mc_radio;
    meshable::mesh::Node node;
    meshable::mesh::CoreNode core;
    std::optional<App> app;
    std::uint64_t now = 1000;
    Radio(Air& air, MeshAir& mesh, std::uint8_t last)
        : link(air, last),
          mt_radio(mesh.add()),
          mc_radio(mesh.add()),
          node(mt_radio),
          core(mc_radio) {
        air.links.push_back(&link);
    }
    void boot() {
        app.reset();
        node.stop();
        core.stop();
        slot.emplace(own, slot->card);
        app.emplace(link, slot->ids, Model::pager, Version{0, 1, 252}, pager_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        app->set_first_run_setup(true);
        app->show();
        app->service(now);
        app->service(now);
    }
    void home() {
        for (int i = 0; i < 8 && app->view() != App::View::list; ++i)
            key(Key::back);
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
};
struct Two {
    Air air;
    MeshAir mesh;
    CardFiles card;
    Radio a{air, mesh, 0x10}, b{air, mesh, 0x20};
    explicit Two(bool meshcore) {
        mesh.link(a.mt_radio.index, b.mt_radio.index);
        mesh.link(a.mc_radio.index, b.mc_radio.index);
        a.slot->insert(card);
        for (auto* d : {&a, &b}) {
            d->boot();
            d->key(Key::select);
            d->type(d == &a ? "Ann" : "Ben");
            d->key(Key::select);
            CHECK(d->choose("US"));
            d->key(Key::select);
            d->home();
            if (!meshcore) continue;
            CHECK(d->choose("My network and tags") && d->choose("Region and radio settings") &&
                  d->choose("MeshCore:") && d->choose("USA"));
            d->home();
        }
        run(20000);
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            mesh.advance(20);
            for (auto* d : {&a, &b}) {
                d->now = mesh.now;
                d->app->service(mesh.now);
                d->slot->step();
            }
        }
    }
    void say(Radio& d, const char* where, const char* text) {
        d.home();
        CHECK(d.choose(where));
        d.type(text);
        d.key(Key::select);
        run(8000);
        d.home();
    }
};
void channels() {
    Two t(true);
    for (auto* d : {&t.a, &t.b}) {
        CHECK(d->choose("My network and tags") && d->choose("MeshCore channels"));
        d->type("walk");
        d->key(Key::select);
        d->home();
    }
    t.say(t.b, "#walk", "at the lake");
    t.say(t.b, "Public", "hello all");
    CHECK(t.a.app->unread() == 2 && t.card.holds("at the lake") && t.card.holds("hello all"));
    t.a.boot();
    t.run(5000);
    CHECK(t.a.app->unread() == 2 && t.a.choose("#walk") && t.a.shows("Ben: at the lake"));
    t.a.home();
    // Leaving it on this device takes its messages; the others stay.
    CHECK(t.a.choose("My network and tags") && t.a.choose("MeshCore channels") &&
          t.a.choose("#walk"));
    t.run(100);
    CHECK(!t.card.holds("at the lake") && t.card.holds("hello all"));
    t.a.boot();
    t.run(5000);
    CHECK(t.a.app->chat().size() == 1 && t.a.app->unread() == 1);
}
// A Meshtastic channel takes its messages along when another one takes its
// place: under the new name they would seem to be said there.
void other_channel() {
    Two t(false);
    t.say(t.b, "LongFast", "said in public");
    CHECK(t.a.app->unread() == 1 && t.a.choose("LongFast"));
    t.a.type("half a line");
    t.a.home();
    CHECK(t.a.choose("My network and tags") && t.a.choose("Start a private network") &&
          t.a.choose("Yes, for all Meshtastic"));
    t.run(100);
    CHECK(t.a.app->state().channel.key_size == 16 && !t.a.app->state().channel.public_key());
    CHECK(t.a.app->chat().size() == 0 && !t.card.holds("said in public"));
    t.a.home();
    CHECK(t.a.choose("Ann") && t.a.app->draft().empty());
    t.a.type("only for us");
    t.a.key(Key::select);
    t.run(8000);
    CHECK(t.card.holds("only for us"));
    // Protection is a setting of the same network.
    t.a.home();
    CHECK(t.a.choose("My network and tags") && t.a.choose("Tamper protection"));
    CHECK(t.a.app->chat().size() == 1);
    CHECK(t.a.choose("Go back to the public channel") && t.a.choose("Leave, use the public"));
    t.run(100);
    CHECK(t.a.app->chat().size() == 0 && !t.card.holds("only for us"));
}

// ---- the store alone ---------------------------------------------------------------
void store_rules() {
    MemoryStore own;
    IdentityStore ids{own};
    auto log = std::make_unique<Chat>();
    (void)log->receive(person(2), frame(1, "hello"), 0);
    Bytes out(chat_file::file_max);
    std::size_t n = 0;
    std::uint32_t serial = 0, generation = 0;
    const auto take = [&] { return ids.take_chats(out.data(), out.size(), n, serial, generation); };
    // Without a card there is nowhere to keep them.
    CHECK(!ids.keeps_chats() && ids.load_chats(person(1), *log, 0));
    ids.keep_chats(person(1), *log, true);
    CHECK(!ids.chats_dirty() && !take());
    // Not before the app uses the card's identity.
    ids.card_in(IdentityStore::CardRead::empty, nullptr, 0, 0, true, {});
    CHECK(!ids.keeps_chats());
    ids.switch_identity();
    CHECK(ids.keeps_chats() && ids.load_chats(person(1), *log, 0) && !ids.chats_dirty());
    ids.keep_chats(person(1), *log, false);
    CHECK(ids.chats_dirty() && !ids.take_chats(out.data(), out.size() - 1, n, serial, generation));
    CHECK(take() && generation == 1 && !ids.chats_dirty() && !take());
    // A failed write comes again for the same copy; one of a card that is gone counts for nothing.
    ids.chats_written(serial, generation, false);
    CHECK(ids.chats_dirty() && take() && generation == 1);
    ids.chats_written(serial + 1, generation, false);
    ids.chats_written(0, generation, false);
    CHECK(!ids.chats_dirty());
    ids.chats_written(serial, generation, true);
    // Something deleted: both copies are written.
    ids.keep_chats(person(1), *log, true);
    CHECK(take() && generation == 2);
    ids.chats_written(serial, generation, true);
    CHECK(ids.chats_dirty() && take() && generation == 3);
    ids.chats_written(serial, generation, true);
    CHECK(!ids.chats_dirty());
    ids.keep_chats(person(1), *log, true);
    ids.keep_chats(person(1), *log, false);  // and does not undo that
    CHECK(take() && ids.chats_dirty());
    // The card goes: what waits is dropped with it.
    ids.card_out();
    CHECK(!ids.chats_dirty() && !take() && !ids.keeps_chats());
    ids.switch_identity();
    // A card whose conversations cannot be read keeps what it has.
    ids.card_in(IdentityStore::CardRead::empty, nullptr, 0, 0, false, {});
    ids.switch_identity();
    CHECK(ids.identity() == Identity::card && !ids.keeps_chats());
    ids.keep_chats(person(1), *log, true);
    CHECK(!ids.chats_dirty() && ids.start_over() && ids.load_chats(person(1), *log, 0));
}
}  // namespace

int main() {
    byte_by_byte();
    every_state();
    largest();
    friends_stay();
    store_rules();
    over_a_restart();
    swapped_cards();
    deleted_is_deleted();
    removed_elsewhere();
    pieces_of_a_path();
    starting_over();
    channels();
    other_channel();
    return meshable_test::summary("kept_chats");
}
