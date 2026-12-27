// The identity file format and the store over it (v0.1.244). Mutation testing
// (tools/mutate.py) showed that the end-to-end tests ran every line here but
// missed 23 of 60 planted bugs: limits, argument checks and routing. This
// checks the format byte by byte against bytes written out by hand, every
// limit from both sides, and the store against a simple model.
#include "check.hpp"
#include "meshable/contacts/identity_store.hpp"
#include <map>
#include <string>
#include <vector>

using namespace meshable::contacts;
namespace file = identity_file;
using Bytes = std::vector<std::uint8_t>;
using CardRead = IdentityStore::CardRead;

namespace {
Bytes record(const std::string& name, const Bytes& data) {
    Bytes b{static_cast<std::uint8_t>(name.size())};
    b.insert(b.end(), name.begin(), name.end());
    b.push_back(static_cast<std::uint8_t>(data.size()));
    b.push_back(static_cast<std::uint8_t>(data.size() >> 8));
    b.insert(b.end(), data.begin(), data.end());
    return b;
}
bool well_formed(const Bytes& b) {
    // An exact allocation, so a read past the end is seen by ASan.
    const Bytes exact(b.begin(), b.end());
    return file::well_formed(exact.data(), exact.size());
}
void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        b[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void seal(Bytes& b) {
    put32(b, b.size() - 4, crc32(b.data(), b.size() - 4));
}
bool accepts(const Bytes& b, std::uint32_t* generation = nullptr, Bytes* payload = nullptr) {
    std::uint32_t g = 0;
    const std::uint8_t* p = nullptr;
    std::size_t n = 0;
    if (!file::check(b.data(), b.size(), g, p, n)) return false;
    CHECK(p == b.data() + 16);
    if (!p) return true;
    if (generation) *generation = g;
    if (payload) payload->assign(p, p + n);
    return true;
}

void record_format() {
    CHECK(well_formed({}));
    CHECK(well_formed(record("a", {})) && well_formed(record("a", {1, 2, 3})));
    CHECK(well_formed(record(std::string(15, 'n'), {1})));   // the longest name
    CHECK(!well_formed(record(std::string(16, 'n'), {1})));  // one more
    CHECK(!well_formed(record("", {1})));
    // Every truncation of two records is refused, except at the seam.
    Bytes two = record("first", Bytes(300, 7));  // a length above 255: both bytes count
    const auto seam = two.size();
    const auto second = record("second", {9, 8});
    two.insert(two.end(), second.begin(), second.end());
    for (std::size_t n = 0; n <= two.size(); ++n)
        CHECK(well_formed(Bytes(two.begin(), two.begin() + static_cast<std::ptrdiff_t>(n))) ==
              (n == 0 || n == seam || n == two.size()));
}

void files() {
    const Bytes payload = record("meshkey", Bytes(32, 0xA5));
    Bytes out(200, 0xEE);
    const auto n = file::build(out.data(), out.size(), 0x01020304, payload.data(), payload.size());
    CHECK(n == 16 + payload.size() + 4);
    // By hand: "MSID", version 1, three zeros, generation, length, payload, CRC-32.
    Bytes hand{
        'M', 'S', 'I', 'D', 1, 0, 0, 0, 4, 3, 2, 1, static_cast<std::uint8_t>(payload.size()),
        0,   0,   0};
    hand.insert(hand.end(), payload.begin(), payload.end());
    hand.resize(hand.size() + 4);
    seal(hand);
    CHECK(Bytes(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n)) == hand &&
          out[n] == 0xEE);
    std::uint32_t g = 0;
    Bytes back;
    CHECK(accepts(hand, &g, &back) && g == 0x01020304 && back == payload);
    // Room: exactly enough, one short, no buffer; an empty identity.
    CHECK(file::build(out.data(), n, 1, payload.data(), payload.size()) == n);
    CHECK(file::build(out.data(), n - 1, 1, payload.data(), payload.size()) == 0);
    CHECK(file::build(nullptr, n, 1, payload.data(), payload.size()) == 0);
    CHECK(file::build(out.data(), 20, 5, nullptr, 0) == 20);
    CHECK(accepts(Bytes(out.begin(), out.begin() + 20), &g, &back) && g == 5 && back.empty());
    // The largest payload fits; one byte more is refused by both sides.
    Bytes big(file::file_max + 1);
    Bytes huge = record("x", Bytes(file::payload_max - 4, 1));
    CHECK(huge.size() == file::payload_max);
    CHECK(file::build(big.data(), big.size(), 1, huge.data(), huge.size()) == file::file_max);
    CHECK(accepts(Bytes(big.begin(), big.end() - 1)));
    huge = record("x", Bytes(file::payload_max - 3, 1));
    CHECK(file::build(big.data(), big.size(), 1, huge.data(), huge.size()) == 0);
    Bytes over{'M', 'S', 'I', 'D', 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    put32(over, 12, static_cast<std::uint32_t>(huge.size()));
    over.insert(over.end(), huge.begin(), huge.end());
    over.resize(over.size() + 4);
    seal(over);
    CHECK(!accepts(over));
    // Any single wrong byte, any truncation and any extra byte is refused.
    for (std::size_t i = 0; i < hand.size(); ++i) {
        auto bad = hand;
        bad[i] ^= 0x10;
        CHECK(!accepts(bad));
        CHECK(!accepts(Bytes(hand.begin(), hand.begin() + static_cast<std::ptrdiff_t>(i))));
    }
    auto longer = hand;
    longer.push_back(0);
    CHECK(!accepts(longer));
    // Right checksum, wrong content: each rule on its own.
    auto other = hand;
    other[0] = 'X';
    seal(other);
    CHECK(!accepts(other));
    other = hand;
    other[4] = 2;  // a later format is left alone
    seal(other);
    CHECK(!accepts(other));
    other = hand;
    other[16] = 0;  // a record without a name
    seal(other);
    CHECK(!accepts(other));
    std::size_t len = 0;
    const std::uint8_t* p = nullptr;
    CHECK(!file::check(nullptr, 100, g, p, len));
}

// The device's own storage, remembering what reached it.
struct Base final : Store {
    std::map<std::string, Bytes> blobs;
    int loads{}, saves{};
    bool ok{true};
    StoreRead load(Saved& out) noexcept override {
        ++loads;
        out.name.assign("Base");
        return StoreRead::ok;
    }
    bool save(const Saved&) noexcept override { return ++saves, ok; }
    bool load_secret(std::array<std::uint8_t, 32>& k) noexcept override {
        return k.fill(0xBB), true;
    }
    bool save_secret(const std::array<std::uint8_t, 32>&) noexcept override { return ++saves, ok; }
    bool load_blob(const char*, std::uint8_t* out, std::size_t& n) noexcept override {
        return out[0] = 0xBB, n = 1, true;
    }
    bool save_blob(const char*, const std::uint8_t*, std::size_t) noexcept override {
        return ++saves, ok;
    }
};
Saved named(const char* name) {
    Saved s{};
    s.has_identity = true;
    s.id[0] = 1;
    s.name.assign(name);
    return s;
}
bool blob(IdentityStore& s, const char* name, const Bytes& want) {
    std::uint8_t b[4096];
    std::size_t n = sizeof b;
    return s.load_blob(name, b, n) && Bytes(b, b + n) == want;
}

void routing() {
    Base base;
    IdentityStore s(base);
    Saved got{};
    std::array<std::uint8_t, 32> key{};
    const std::uint8_t one = 1;
    std::uint8_t b[8];
    std::size_t n = sizeof b;
    // No card: everything is the device's own.
    CHECK(s.identity() == Identity::device && !s.identity_waiting() && !s.dirty());
    CHECK(s.load(got) == StoreRead::ok && got.name.view() == "Base" && s.save(named("Me")) &&
          s.save_secret(key) && s.save_blob("x", &one, 1) && base.saves == 3);
    CHECK(s.load_secret(key) && key[0] == 0xBB && s.load_blob("x", b, n) && b[0] == 0xBB);
    base.ok = false;
    CHECK(!s.save(named("Me")) && !s.save_secret(key) && !s.save_blob("x", &one, 1));
    base.ok = true;
    const int saves = base.saves;
    // A new card: waiting until the app switches, then empty and separate.
    s.card_in(CardRead::empty, nullptr, 0, 0);
    CHECK(s.identity_waiting() && s.identity() == Identity::device);
    CHECK(s.load(got) == StoreRead::ok);  // still the device's
    s.switch_identity();
    CHECK(!s.identity_waiting() && s.identity() == Identity::card && !s.dirty() && s.size() == 0);
    CHECK(s.load(got) == StoreRead::empty && !s.load_secret(key));
    n = sizeof b;
    CHECK(!s.load_blob("x", b, n));
    CHECK(s.save(named("Card")) && s.dirty() && base.saves == saves);
    CHECK(s.load(got) == StoreRead::ok && got.name.view() == "Card");
    CHECK(!s.save(Saved{named("")}) || got.name.view() == "Card");
    // An identity without a name cannot be encoded: refused, the old one stays.
    CHECK(!s.save(named("")) && s.load(got) == StoreRead::ok && got.name.view() == "Card");
    CHECK(s.save_blob("contacts", &one, 1) && s.load(got) == StoreRead::corrupt);
    // Starting over empties the card's identity, not the device's (v0.1.249).
    CHECK(s.start_over() && s.dirty() && s.size() == 0 && s.load(got) == StoreRead::empty);
    // A key of another length is no key.
    CHECK(s.save_blob("meshkey", &one, 1) && !s.load_secret(key));
    key.fill(7);
    CHECK(s.save_secret(key));
    key.fill(0);
    CHECK(s.load_secret(key) && key[31] == 7);
    // Arguments.
    n = sizeof b;
    CHECK(!s.load_blob(nullptr, b, n) && !s.load_blob("meshkey", nullptr, n));
    CHECK(!s.load_blob("meshkey", b, n));  // 32 bytes do not fit in 8
    n = key.size();
    CHECK(s.load_blob("meshkey", key.data(), n) && n == 32);  // exactly enough
    CHECK(!s.save_blob(nullptr, &one, 1) && !s.save_blob("x", nullptr, 1));
    // The card comes out: nothing is written anywhere, until the app switches back.
    s.card_out();
    CHECK(s.identity_waiting() && s.load(got) == StoreRead::error && !s.save(named("Lost")) &&
          !s.save_secret(key) && !s.save_blob("x", &one, 1) && !s.load_secret(key));
    CHECK(base.saves == saves && !s.dirty());
    s.switch_identity();
    CHECK(s.identity() == Identity::device && s.load(got) == StoreRead::ok);
    // Unreadable: the device's own identity, and the screen can say why.
    s.card_in(CardRead::unreadable, nullptr, 0, 0);
    CHECK(s.identity() == Identity::card_unreadable && !s.identity_waiting());
    const Bytes good = record("x", {5});
    for (const auto& bad : {Bytes{9, 9, 9}, Bytes(file::payload_max + 1, 1)}) {
        s.card_in(CardRead::ok, bad.data(), bad.size(), 1);
        CHECK(s.identity() == Identity::card_unreadable);
    }
    s.card_in(CardRead::ok, nullptr, 4, 1);
    CHECK(s.identity() == Identity::card_unreadable);
    s.card_out();
    CHECK(s.identity() == Identity::device);
}

void records_in_memory() {
    Base base;
    IdentityStore s(base);
    s.card_in(CardRead::empty, nullptr, 0, 0);
    s.switch_identity();
    // Names of 1 to 15 characters; 0 and 16 are refused.
    const std::uint8_t one = 1;
    CHECK(!s.save_blob("", &one, 1) && !s.save_blob("sixteen-letters!", &one, 1));
    CHECK(s.save_blob("fifteen-letters", &one, 1) && blob(s, "fifteen-letters", {1}));
    // Against a model: sets and replacements of three records, all sizes, any order.
    std::map<std::string, Bytes> model{{"fifteen-letters", {1}}};
    std::uint64_t seed = 0x9e3779b97f4a7c15ull;
    auto next = [&seed] {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return static_cast<std::size_t>(seed >> 8);
    };
    const char* names[] = {"a", "contacts", "corepeers", "fifteen-letters"};
    for (int i = 0; i < 3000; ++i) {
        const auto* name = names[next() % 4];
        Bytes data(next() % 5 ? next() % 40 : next() % 700);
        for (auto& d : data)
            d = static_cast<std::uint8_t>(next());
        Bytes exact = data.empty() ? Bytes{0} : data;
        std::size_t used = 0;
        for (const auto& [k, v] : model)
            if (k != name) used += 3 + k.size() + v.size();
        const bool fits = used + 3 + std::strlen(name) + data.size() <= file::payload_max;
        CHECK(s.save_blob(name, exact.data(), data.size()) == fits);
        if (fits) model[name] = data;
        for (const auto& [k, v] : model)
            CHECK(blob(s, k.c_str(), v));
        std::size_t total = 0;
        for (const auto& [k, v] : model)
            total += 3 + k.size() + v.size();
        CHECK(s.size() == total);
    }
    // The largest card file is taken whole.
    const Bytes largest = record("x", Bytes(file::payload_max - 4, 2));
    s.card_in(CardRead::ok, largest.data(), largest.size(), 1);
    CHECK(s.identity() != Identity::card_unreadable && s.size() == file::payload_max);
    // Filled to the last byte, and not one more.
    IdentityStore full(base);
    full.card_in(CardRead::empty, nullptr, 0, 0);
    full.switch_identity();
    const Bytes most(file::payload_max - 4, 3), more(file::payload_max - 3, 3);
    CHECK(!full.save_blob("x", more.data(), more.size()) && full.size() == 0);
    CHECK(full.save_blob("x", most.data(), most.size()) && full.size() == file::payload_max);
    CHECK(!full.save_blob("y", &one, 1) && full.size() == file::payload_max);
    CHECK(!full.save_blob("x", most.data(), 0x10000));  // a length that would wrap to 0
}

void writing() {
    Base base;
    IdentityStore s(base);
    const Bytes payload = record("x", {5});
    s.card_in(CardRead::ok, payload.data(), payload.size(), 41);
    s.switch_identity();
    CHECK(blob(s, "x", {5}) && !s.dirty());
    Bytes out(file::file_max);
    std::size_t n = 0;
    std::uint32_t serial = 0, generation = 0, g = 0;
    CHECK(!s.take_write(out.data(), out.size(), n, serial, generation));  // nothing changed
    const std::uint8_t five = 5, six = 6;
    CHECK(s.save_blob("x", &five, 1) && !s.dirty());  // the same value: still nothing
    CHECK(s.save_blob("x", &six, 1) && s.dirty());
    CHECK(!s.take_write(out.data(), 10, n, serial, generation) &&
          s.dirty());  // no room: tried again
    CHECK(s.take_write(out.data(), out.size(), n, serial, generation) && generation == 42 &&
          !s.dirty());
    Bytes got;
    CHECK(accepts(Bytes(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n)), &g, &got) &&
          g == 42 && got == record("x", {6}));
    // Failed: the same generation again. Written: the next one.
    s.written(serial, generation, false);
    CHECK(s.dirty() && s.take_write(out.data(), out.size(), n, serial, generation) &&
          generation == 42);
    s.written(serial, generation, true);
    s.written(serial, 7, true);  // an older report never moves it back
    CHECK(!s.dirty() && s.save_blob("x", &five, 1) &&
          s.take_write(out.data(), out.size(), n, serial, generation) && generation == 43);
    // A report about a card that is gone means nothing.
    s.card_out();
    s.card_in(CardRead::ok, payload.data(), payload.size(), 9);
    s.switch_identity();
    s.written(serial, generation, false);
    CHECK(!s.dirty());
    s.written(0, 99, false);
    CHECK(!s.dirty() && s.save_blob("x", &six, 1) &&
          s.take_write(out.data(), out.size(), n, serial, generation) && generation == 10);
    // Another card goes in while a change is unsaved: it is not written there.
    CHECK(s.save_blob("x", &five, 1) && s.dirty());
    s.card_in(CardRead::ok, payload.data(), payload.size(), 1);
    s.switch_identity();
    CHECK(!s.dirty() && blob(s, "x", {5}));
    CHECK(s.save_blob("x", &six, 1) && s.dirty());
    s.card_in(CardRead::unreadable, nullptr, 0, 0);
    s.card_in(CardRead::ok, payload.data(), payload.size(), 1);
    s.switch_identity();
    CHECK(!s.dirty());
    // Nothing to write before the app switched to the card.
    IdentityStore early(base);
    early.card_in(CardRead::empty, nullptr, 0, 0);
    CHECK(!early.take_write(out.data(), out.size(), n, serial, generation));
}
// Found by tools/fuzz.py (v0.1.252): a record that stands twice on a card. What
// was saved went behind the second one, which was then still the one read.
void a_record_twice() {
    struct Nowhere final : Store {
        StoreRead load(Saved&) noexcept override { return StoreRead::empty; }
        bool save(const Saved&) noexcept override { return false; }
    } own;
    Bytes card = record("meshkey", Bytes(32, 1));
    for (const auto& more :
         {record("other", {5}), record("meshkey", Bytes(32, 2)), record("meshkey", Bytes(32, 3))})
        card.insert(card.end(), more.begin(), more.end());
    IdentityStore ids(own);
    ids.card_in(CardRead::ok, card.data(), card.size(), 1);
    ids.switch_identity();
    std::array<std::uint8_t, 32> key{};
    CHECK(ids.load_secret(key) && key[0] == 1);
    key.fill(9);
    CHECK(ids.save_secret(key));
    key.fill(0);
    CHECK(ids.load_secret(key) && key[0] == 9);
    CHECK(ids.size() == record("meshkey", Bytes(32, 9)).size() + record("other", {5}).size());
}
}  // namespace

int main() {
    a_record_twice();
    record_format();
    files();
    routing();
    records_in_memory();
    writing();
    return meshable_test::summary("identity_store");
}
