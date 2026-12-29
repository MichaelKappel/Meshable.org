// Exercise assertions and their side effects in Release builds too.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../native-idf/main/idf_portable.hpp"
extern "C" std::int64_t esp_timer_get_time() {
    return 0;
}
#include <cassert>
#include <iostream>
#include <string>
#include <optional>
#include <vector>
using namespace meshable::portable;
struct Card {
    std::optional<Record> slots[2];
    unsigned writes{}, formats{};
    int fail_write{}, short_slot = -1;
    bool corrupt{};
    int partial = -1;
    // v0.1.236: the identity files (MESHABLE/IDENT0.DAT and IDENT1.DAT).
    std::optional<std::vector<std::uint8_t>> ident[2];
    unsigned ident_writes{};
    int fail_ident{};
    // v0.1.252: the conversations (CHATS0.DAT and CHATS1.DAT).
    std::optional<std::vector<std::uint8_t>> chats[2];
};
struct Slot : Media {
    inline static Card* inserted{};
    Card* held{};
    ProfileId new_id() override {
        static unsigned n = 0;
        ProfileId id{};
        if (!zero_id) id[0] = ++n;
        return id;
    }
    bool format() {
        if (!same()) return false;
        ++held->formats;
        return true;
    }
    inline static unsigned missed{};
    inline static bool broken{}, zero_id{};
    Mount mount(int) {
        if (broken) return Mount::uncertain;
        if (missed) {
            --missed;
            return Mount::absent;
        }
        held = inserted;
        return held ? Mount::connected : Mount::absent;
    }
    bool same() override { return held && held == inserted; }
    bool eject() override {
        held = nullptr;
        return true;
    }
    Read read(unsigned n, Record& out) override {
        if (!same()) return Read::error;
        if (!held->slots[n]) return Read::missing;
        if (held->short_slot == int(n)) return Read::short_header;
        out = *held->slots[n];
        return held->partial == int(n) ? Read::torn : Read::ok;
    }
    bool write(unsigned n, const Record& data, bool create) override {
        if (!same() || held->slots[n].has_value() == create) return false;
        if (held->partial == int(n)) held->partial = -1;
        if (held->fail_write == int(++held->writes)) return false;
        held->slots[n] = data;
        if (held->corrupt) (*held->slots[n])[55] ^= 1;
        return true;
    }
    enum class File { identity, chats };
    Read read_file(File f, unsigned n, std::uint8_t* out, std::size_t capacity, std::size_t& size) {
        size = 0;
        if (!same()) return Read::error;
        const auto& kept = f == File::chats ? held->chats[n] : held->ident[n];
        if (!kept) return Read::missing;
        const auto& v = *kept;
        if (v.size() > capacity) return Read::torn;
        std::copy(v.begin(), v.end(), out);
        size = v.size();
        return Read::ok;
    }
    bool write_file(File f, unsigned n, const std::uint8_t* data, std::size_t size) {
        if (!same()) return false;
        if (f == File::chats) {
            held->chats[n] = std::vector<std::uint8_t>(data, data + size);
            return true;
        }
        if (held->fail_ident) {
            --held->fail_ident;
            held->ident[n] = std::vector<std::uint8_t>(data, data + size / 2);
            return false;
        }
        held->ident[n] = std::vector<std::uint8_t>(data, data + size);
        ++held->ident_writes;
        return true;
    }
};
struct Device {
    CardService<Slot> service;
    Notebook& book = service.book;
    std::uint64_t time{};
    explicit Device(int pin, meshable::contacts::IdentityStore* ids = nullptr) {
        service.attach_identity(ids);
        service.start(pin);
    }
    void advance(unsigned ms) {
        time += ms;
        for (int i = 0; i < 5; ++i) {
            service.poll(time);
            service.run_one();
        }
    }
    void type(const std::string& s, const Profile* p = nullptr) {
        for (unsigned char c : s)
            book.input(c, false, time, p);
    }
    std::string row(unsigned i) {
        book.draw(service.rows, false);
        return service.rows[i].data();
    }
};
// v0.1.236: the identity on the card, written by the card service.
namespace mc = meshable::contacts;
struct NullStore final : mc::Store {
    mc::StoreRead load(mc::Saved&) noexcept override { return mc::StoreRead::empty; }
    bool save(const mc::Saved&) noexcept override { return true; }
};
static std::uint32_t gen_of(const std::optional<std::vector<std::uint8_t>>& f) {
    std::uint32_t g = 0;
    const std::uint8_t* p = nullptr;
    std::size_t l = 0;
    return f && mc::identity_file::check(f->data(), f->size(), g, p, l) ? g : 0;
}
static void identity_on_card() {
    NullStore base;
    Card carol, dave;
    Slot::inserted = &carol;
    mc::IdentityStore ids(base);
    Device dev(21, &ids);
    // A blank card: a new identity there once the app switches.
    assert(ids.identity_waiting());
    ids.switch_identity();
    assert(ids.identity() == mc::Identity::card && !dev.book.visible());
    const std::uint8_t one[3] = {1, 2, 3}, two[2] = {4, 5};
    assert(ids.save_blob("corechans", one, 3));
    dev.advance(1);
    assert(carol.ident_writes == 1 && gen_of(carol.ident[1]) == 1 && !carol.ident[0]);
    assert(ids.save_blob("corechans", one, 3));
    dev.advance(1);
    assert(carol.ident_writes == 1);  // unchanged: nothing written
    assert(ids.save_blob("corechans", two, 2));
    dev.advance(1);
    assert(carol.ident_writes == 2 && gen_of(carol.ident[0]) == 2 && gen_of(carol.ident[1]) == 1);
    // A failed write leaves a torn copy; it is tried again on the same copy.
    carol.fail_ident = 1;
    assert(ids.save_blob("meshpeers", one, 3));
    dev.advance(1);
    assert(carol.ident_writes == 2 && gen_of(carol.ident[1]) == 0 && gen_of(carol.ident[0]) == 2);
    dev.advance(1000);
    assert(carol.ident_writes == 2);
    dev.advance(1100);
    assert(carol.ident_writes == 3 && gen_of(carol.ident[1]) == 3);
    // After a restart the newest copy is read, whole.
    {
        mc::IdentityStore again(base);
        Device boot(39, &again);
        again.switch_identity();
        std::uint8_t b[8];
        std::size_t n = sizeof b;
        assert(again.load_blob("corechans", b, n) && n == 2 && b[0] == 4);
        n = sizeof b;
        assert(again.load_blob("meshpeers", b, n) && n == 3);
    }
    // A torn newest copy: the other one is used.
    (*carol.ident[1])[20] ^= 1;
    {
        mc::IdentityStore again(base);
        Device boot(39, &again);
        again.switch_identity();
        std::uint8_t b[8];
        std::size_t n = sizeof b;
        assert(again.identity() == mc::Identity::card && again.load_blob("corechans", b, n) &&
               n == 2);
        n = sizeof b;
        assert(!again.load_blob("meshpeers", b, n));
        // The next write goes to the torn copy's place (generation 3).
        assert(again.save_blob("meshpeers", two, 2));
        boot.advance(1);
        assert(gen_of(carol.ident[1]) == 3 && gen_of(carol.ident[0]) == 2);
    }
    // Neither copy valid: the card is not used and never written.
    (*carol.ident[0])[20] ^= 1;
    (*carol.ident[1])[20] ^= 1;
    {
        const auto writes = carol.ident_writes;
        mc::IdentityStore again(base);
        Device boot(39, &again);
        assert(!again.identity_waiting() && again.identity() == mc::Identity::card_unreadable);
        (void)again.save_blob("corechans", one, 3);
        boot.advance(3000);  // to the base store
        assert(carol.ident_writes == writes);
    }
    (*carol.ident[0])[20] ^= 1;
    (*carol.ident[1])[20] ^= 1;
    // Removal: the base identity is waiting.
    Slot::inserted = nullptr;
    dev.advance(500);
    dev.advance(250);
    dev.advance(2000);
    assert(ids.identity_waiting() && !dev.service.present());
    ids.switch_identity();
    assert(ids.identity() == mc::Identity::device);
    // A queued write never lands on another card.
    Slot::inserted = &carol;
    dev.advance(2100);
    assert(dev.service.present() && ids.identity_waiting());
    ids.switch_identity();
    std::uint8_t b[8];
    std::size_t n = sizeof b;
    assert(ids.load_blob("meshpeers", b, n) && n == 2);
    assert(ids.save_blob("corechans", one, 3));
    dev.service.poll(dev.time + 1);  // the write is handed to the worker
    Slot::inserted = &dave;
    dev.service.run_one();
    dev.advance(3000);
    assert(!dave.ident[0] && !dave.ident[1] && !dave.ident_writes);
    Slot::inserted = nullptr;
}
// v0.1.252: "safe to move the card" is said once the messages are on it.
static void messages_before_the_card_goes() {
    NullStore base;
    Card erin;
    Slot::inserted = &erin;
    mc::IdentityStore ids(base);
    Device dev(21, &ids);
    ids.switch_identity();
    static mc::Chat log;
    const auto hear = [&](std::uint64_t id) {
        mc::Frame f{};
        f.id = id;
        assert(f.text.assign("hello"));
        assert(log.receive({1}, f, 0) == mc::Chat::Arrival::added);
        ids.keep_chats({2}, log, false);
    };
    hear(1);
    dev.advance(1);
    assert(erin.chats[1] && !erin.chats[0]);
    hear(2);  // within the pause after a write
    dev.type("nerin\ry");
    dev.advance(1);
    dev.type("\r");
    dev.advance(1);
    assert(dev.book.leaving() && !dev.book.ejected() && !erin.chats[0]);
    dev.advance(500);
    assert(!dev.book.ejected() && ids.chats_dirty());
    dev.advance(600);
    assert(erin.chats[0] && erin.chats[0]->size() > erin.chats[1]->size());
    dev.advance(1);
    assert(dev.book.ejected() && !ids.chats_dirty());
    Slot::inserted = nullptr;
}

int main() {
    sdk_task_stub::accept_worker = true;
    messages_before_the_card_goes();
    Card alice, bob;
    Device pager(21);
    assert(!pager.book.active());
    Slot::inserted = &alice;
    pager.advance(2100);
    assert(pager.book.active() && alice.writes == 0);
    pager.type("nalice\ry");
    pager.advance(1);
    assert(pager.row(1) == "alice" && alice.writes == 2);
    pager.type("keep this\r");
    pager.advance(1);
    pager.type("draft");
    pager.advance(900);
    assert(alice.writes == 3);
    pager.advance(700);
    assert(pager.row(11) == "SD saved");
    const auto old = alice.writes;
    // Replace all internal state, just as after a reflash.
    Device deck(39);
    assert(deck.row(1) == "alice" && deck.row(3) == "draft_" && alice.writes == old);
    deck.book.input(0, true, 0);
    assert(deck.row(3) == "keep this");
    deck.type("\r");
    deck.advance(1);
    assert(deck.book.ejected() && deck.row(3) == "Safe to move the card.");
    deck.type("\rhello");
    deck.book.input(0, true, 0);
    deck.book.hide();
    deck.advance(1000);
    assert(deck.book.ejected() && deck.book.active());
    Slot::inserted = nullptr;
    deck.advance(500);
    assert(deck.book.active());
    deck.advance(250);
    assert(!deck.book.active() && !deck.service.present());
    Slot::inserted = &bob;
    deck.advance(2000);
    assert(deck.book.menu() && bob.writes == 0);
    deck.type("nbob\ry");
    deck.advance(1);
    deck.type("personal");
    deck.service.poll(deck.time + 1600);
    // A queued save may never be applied to another card.
    Slot::inserted = &alice;
    const auto before = alice.writes;
    deck.service.run_one();
    deck.advance(1700);
    assert(deck.service.present() && deck.row(1) == "alice" && alice.writes == before);
    deck.advance(2100);
    assert(deck.row(1) == "alice" && deck.row(3) == "keep this");
    deck.type(" plus");
    deck.advance(1600);
    Device back(21);
    assert(back.row(3) == "draft plus_");
    alice.corrupt = true;
    back.type("lost");
    back.advance(1600);
    assert(back.book.failed() && back.row(3) == "draft pluslost_" &&
           back.row(11).find("SAVE FAILED") == 0);
    back.type("x");
    assert(back.row(3) == "draft pluslost_");
    Device recover(39);
    assert(recover.row(3) == "draft plus_");
    (*alice.slots[0])[7] = '3';
    Device future(21);
    assert(future.book.failed());
    Slot::inserted = nullptr;
    future.advance(500);
    future.advance(250);
    assert(!future.book.active());
    Slot::inserted = &bob;
    future.advance(2100);
    assert(future.row(1) == "bob");
    future.type("one");
    future.service.poll(future.time + 1600);
    future.type("two");
    future.service.run_one();
    future.advance(1700);
    Device recent(39);
    assert(recent.row(3) == "onetwo_");
    Card cards[10];
    Profile local{};
    std::strcpy(local.note.data(), "on device");
    for (int i = 0; i < 10; ++i) {
        Slot::inserted = &cards[i];
        Device origin(i % 2 ? 21 : 39);
        origin.type("\r");
        assert(!origin.book.active() && !cards[i].writes);
        origin.book.show();
        origin.type("mwrong\rn", &local);
        origin.advance(3000);
        assert(!cards[i].writes);
        origin.book.show();
        auto name = "person" + std::to_string(i);
        auto draft = "draft" + std::to_string(i);
        std::strcpy(local.draft.data(), draft.c_str());
        origin.type("m" + name + "\ry", &local);
        origin.advance(1);
        assert(cards[i].writes == 2 && !cards[i].formats);
        assert(origin.row(3) == draft + "_");
        origin.book.input(0, true, origin.time);
        assert(origin.row(3) == "on device");
        origin.advance(1600);
    }
    Slot::inserted = nullptr;
    Device reader(21);
    for (int i = 9; i >= 0; --i) {
        Slot::inserted = &cards[i];
        reader.advance(2100);
        assert(reader.row(1) == "person" + std::to_string(i) && reader.row(3) == "on device");
        reader.book.input(0, true, reader.time);
        assert(reader.row(3) == "draft" + std::to_string(i) + "_");
        reader.advance(1600);
        Slot::inserted = nullptr;
        reader.advance(500);
        reader.advance(250);
        assert(!reader.book.active());
        Device fresh(39);
        Slot::inserted = &cards[i];
        fresh.advance(2100);
        assert(fresh.row(3) == "draft" + std::to_string(i) + "_");
    }
    Card spare;
    Slot::inserted = &spare;
    Device setup(39);
    setup.type("ftest\ryeraze", &local);
    setup.advance(1);
    assert(!spare.formats && !spare.writes);
    setup.book.show();
    setup.type("ftest\ryerase sd\r", &local);
    setup.service.poll(setup.time);
    Slot::inserted = &cards[0];
    setup.service.run_one();
    setup.advance(10);
    assert(!spare.formats && !cards[0].formats);
    Slot::inserted = &spare;
    setup.advance(500);
    setup.advance(2100);
    setup.type("ftest\ryERASE SD\r", &local);
    setup.advance(1);
    assert(spare.formats == 1 && spare.writes == 2);
    assert(setup.row(1) == "test" && setup.row(3) == "draft9_");
    setup.type("ftest\ryerase sd\r", &local);
    setup.advance(100);
    assert(spare.formats == 1);
    setup.type("n");  // cancel overwrite review
    setup.book.hide();
    setup.advance(1);
    assert(setup.book.ejected() && setup.book.active());
    setup.type("\r");
    assert(setup.book.active());
    Slot::inserted = &cards[1];
    setup.advance(500);
    assert(setup.book.active() && setup.row(1) == "person1");
    setup.book.hide();
    setup.advance(1);
    setup.type("\r");
    assert(setup.book.active() && setup.book.ejected());
    Slot::inserted = nullptr;
    setup.advance(500);
    setup.advance(250);
    assert(!setup.book.active());
    future.book.fail();
    future.book.hide();
    future.type("\r");
    assert(future.book.active());
    cards[1].partial = 0;
    Slot::inserted = &cards[1];
    Device torn(39);
    assert(torn.row(1) == "person1");
    torn.type("!");
    torn.advance(1600);
    assert(cards[1].partial == -1 && torn.row(11) == "SD saved");
    Card first, second;
    for (auto* card : {&first, &second}) {
        Slot::inserted = card;
        Device writer(21);
        writer.type("nsame\ry");
        writer.advance(1);
        writer.type("text");
        writer.advance(1600);
    }
    std::swap(first.slots[0], second.slots[0]);
    Slot::inserted = &first;
    Device mixed(39);
    assert(mixed.book.failed() && first.writes == 3);
    std::swap(first.slots[0], second.slots[0]);
    for (auto& slot : first.slots) {
        auto& r = *slot;
        r[7] = '1';
        for (unsigned i = 676; i < 692; ++i)
            r[i] = 0;
        put32(r, 700, checksum(r));
    }
    Device legacy(21);
    assert(legacy.row(3) == "text_");
    for (int i = 0; i < 11; ++i) {
        legacy.type("a");
        legacy.advance(1000);
    }
    assert(first.writes == 4 && (*first.slots[0])[7] == '1');
    Device restart(39);
    assert(restart.row(3) == "textaaaaaaaaaa_");
    // Flip every bit of the newest record, one at a time.
    Slot drive;
    drive.mount(39);
    Journal journal(drive);
    Profile out;
    auto& latest = *first.slots[1];
    for (unsigned i = 0; i < 704 * 8; ++i) {
        latest[i / 8] ^= 1u << (i % 8);
        const auto result = journal.load(out);
        assert(result == Read::error || (result == Read::ok && journal.recovered() &&
                                         std::string(out.draft.data()) == "text"));
        latest[i / 8] ^= 1u << (i % 8);
    }
    put32(latest, 8, 99);
    put32(latest, 700, checksum(latest));
    assert(journal.load(out) == Read::error);
    Card blank;
    Slot::inserted = &blank;
    Device invalid(21);
    Profile malformed{};
    malformed.note[0] = 1;
    invalid.type("fabc\ryerase sd\r", &malformed);
    invalid.advance(100);
    assert(blank.formats == 0 && blank.writes == 0 && invalid.book.failed());
    Slot::inserted = &cards[6];
    Device transient(21);
    Slot::inserted = &cards[7];
    Slot::missed = 1;
    transient.advance(500);
    transient.advance(250);
    assert(transient.row(1) == "person7");
    transient.type(std::string(330, 'z'));
    assert(transient.row(2) == "Draft full - 320 characters");
    transient.book.hide();
    transient.advance(50);
    assert(transient.book.ejected());
    Device full(39);
    assert(full.row(2) == "Draft full - 320 characters");
    Card ro = cards[3];
    Slot::inserted = &ro;
    Device changed(21);
    changed.type("pending");
    ro.slots[0].reset();
    changed.advance(1600);
    assert(changed.book.failed() && ro.writes == cards[3].writes);
    // Exercise real CMD10 parsing and mount identity against the SDK double.
    SdFiles disk;
    sdmmc_card_t sdk{};
    portable_stub::card = &sdk;
    assert(disk.mount(39) == Mount::connected && disk.same());
    sdk_sd_stub::wire_cid[9] ^= 1;
    assert(!disk.same() && disk.eject());
    assert(disk.mount(39) == Mount::uncertain);
    sdk_sd_stub::wire_cid[9] ^= 1;
    portable_stub::card = nullptr;
    assert(disk.mount(39) == Mount::absent);

    Card initial;
    initial.fail_write = 2;
    Slot::inserted = &initial;
    Device interrupted(21);
    interrupted.type("mnew\ry", &local);
    interrupted.advance(1);
    assert(interrupted.book.failed() && initial.slots[0] && !initial.slots[1]);
    Device intact(39);
    assert(intact.row(3) == "draft9_");
    initial.slots[1] = Record{};
    initial.short_slot = 1;
    Device tiny(39);
    assert(tiny.row(11).find("Read only") == 0);
    tiny.type("junk");
    tiny.advance(2500);
    assert(initial.writes == 2 && tiny.row(3) == "draft9_");
    Card never;
    Slot::inserted = &never;
    Device timeout(39);
    timeout.type("fx\ryerase sd", &local);
    timeout.advance(30000);
    timeout.type("\r");
    timeout.advance(1);
    assert(!never.formats && !never.writes);
    timeout.book.show();
    Slot::zero_id = true;
    timeout.type("fx\ryerase sd\r", &local);
    timeout.advance(10);
    Slot::zero_id = false;
    assert(timeout.book.failed() && !never.formats && !never.writes);
    Slot::broken = true;
    Slot::inserted = nullptr;
    timeout.advance(500);
    timeout.advance(2000);
    timeout.advance(2000);
    assert(timeout.book.active() && timeout.book.failed() && timeout.service.present());
    Slot::broken = false;
    timeout.advance(2000);
    assert(timeout.book.active());
    timeout.advance(249);
    assert(timeout.book.active());
    timeout.advance(1);
    assert(!timeout.service.present());
    Card replace;
    Slot::inserted = &replace;
    Device edit(39);
    edit.type("ma\ry", &local);
    edit.advance(1);
    edit.type("\r");
    assert(edit.row(11).find("Replace") == 0);
    edit.type("n");
    edit.book.input(0, true, edit.time);
    assert(edit.row(3) == "on device");
    edit.book.input(0, true, edit.time);
    edit.type("\ry");
    edit.advance(10);
    assert(edit.row(3) == "draft9");
    // Simulate overwriting an existing inactive slot. A cut may only
    // expose the complete previous or complete new snapshot.
    Slot media;
    media.mount(39);
    Journal j(media);
    assert(j.load(out) == Read::ok);
    const auto before_update = replace;
    std::strcpy(out.draft.data(), "next");
    assert(j.save(out));
    const auto complete = *replace.slots[1];
    for (unsigned cut = 0; cut <= complete.size(); ++cut) {
        replace = before_update;
        std::memcpy(replace.slots[1]->data(), complete.data(), cut);
        assert(j.load(out) == Read::ok);
        assert(std::string(out.note.data()) == "draft9");
        assert(!out.draft[0] || std::string(out.draft.data()) == "next");
    }
    sdk_task_stub::accept_worker = false;
    Device low_memory(21);
    assert(low_memory.service.unavailable() && low_memory.book.active());
    low_memory.type("\r");
    assert(low_memory.row(3) == "SD service unavailable.");
    Slot::inserted = nullptr;
    Device no_reader(39);
    assert(no_reader.service.unavailable() && !no_reader.book.active());
    sdk_task_stub::accept_worker = true;

    // Repeated cold opens with no device-side identity registry. Interrupt
    // each save with additional typing, then request eject before completion.
    for (unsigned turn = 0; turn < 1000; ++turn) {
        const auto index = (turn * 7) % 10;
        auto& card = cards[index];
        Slot::inserted = &card;
        Device current(turn % 2 ? 39 : 21);
        assert(current.row(1) == "person" + std::to_string(index));
        current.type(std::string(320, '\b'));
        const auto text = std::to_string(turn);
        current.type(text);
        current.service.poll(1600);
        current.time = 1600;
        current.type("!");
        current.book.hide();
        current.service.run_one();
        current.advance(1);
        assert(current.book.ejected());
        Device restored(turn % 2 ? 21 : 39);
        assert(restored.row(3) == text + "!_");
    }
    identity_on_card();
    std::cout << "Identity on the card: two copies, retry on the same copy, torn and unreadable "
                 "copies, swap safety passed\n";
    std::cout
        << "Worker allocation failure and 1000 cross-device save/eject/reopen cycles passed\n";
    std::cout << "705 interrupted write boundaries, mount identity, timeout, read-only fallback "
                 "and replacement passed\n";
    std::cout << "Transient mount failure, capacity, ejecting dirty edits and external file change "
                 "passed\n";
    std::cout << "Same-name isolation, legacy writes, bounded autosave, 5632 bit flips and format "
                 "preflight passed\n";
    std::cout << "Removal required, rapid swap, and partial record recovery passed\n";
    std::cout << "Ten independent profiles, menu cancellation, move, format and replacement checks "
                 "passed\n";
    std::cout << "Portable card: both directions, boot restore, hot insert/remove, pending edits, "
                 "corrupt and future records passed\n";
}
