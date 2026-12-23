// Shared exact-pair fault matrix, independent of the controller and host VFS.
#include "storage/sd_workspace.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable;
using namespace pager_app;
using namespace pager_storage;
template <class Port, class Blob>
class Slots final : public Port {
public:
    bool begin() noexcept override {
        ++claims;
        if (busy) return false;
        CHECK(!held);
        held = true;
        return true;
    }
    bool end() noexcept override {
        CHECK(held);
        held = false;
        ++releases;
        return !release_fail;
    }
    SlotState read(unsigned i, Blob& b) noexcept override {
        CHECK(held && i < 2);
        ++reads;
        if (states[i] == SlotState::ok) b = records[i];
        return states[i];
    }
    bool replace(unsigned i, const Blob& b) noexcept override {
        CHECK(held && i < 2);
        ++writes;
        if (fail) return false;
        records[i] = b;
        states[i] = SlotState::ok;
        return true;
    }
    void commit_uncertain() noexcept override { ++uncertain; }
    std::array<Blob, 2> records{};
    std::array<SlotState, 2> states{SlotState::missing, SlotState::missing};
    unsigned reads{}, writes{}, claims{}, releases{}, uncertain{};
    bool held{}, busy{}, release_fail{}, fail{};
};
struct Prefs {
    using Blob = Record;
    using Disk = SdSettings;
    using Port = SlotIo;
    using Value = SettingsBlob;
    static Value value(unsigned variant) {
        PreferencesState p{};
        p.volume = static_cast<std::uint8_t>(variant * 20);
        return encode_settings(p);
    }
    static Blob record(unsigned variant, unsigned gen) { return encode(value(variant), gen); }
    static void unsupported(Blob& b) {
        b[3] = 3;
        put_word(b, 20, record_crc(b));
    }
    static StorageRead load(Disk& d, Value& v) { return d.read(v); }
    static bool save(Disk& d, const Value& v) { return d.write_verified(v); }
};
struct Work {
    using Blob = WorkspaceRecord;
    using Disk = SdWorkspace;
    using Port = WorkspaceSlots;
    using Value = Workspace;
    static Value value(unsigned variant) {
        Workspace w;
        CHECK(w.put_contact(dualmesh::Network::meshcore, "peer",
                            variant == 1   ? "one"
                            : variant == 2 ? "two"
                                           : "three"));
        return w;
    }
    static Blob record(unsigned variant, unsigned gen) {
        Blob b{};
        CHECK(encode_workspace(value(variant), gen, b));
        return b;
    }
    static void unsupported(Blob& b) {
        b[3] = 3;
        workspace_put_word(b, workspace_size - 4, workspace_crc(b));
    }
    static StorageRead load(Disk& d, Value& v) { return d.load(v); }
    static bool save(Disk& d, const Value& v) { return d.save(v); }
};
// Matrix uses independent category precedence: unreadable > unsupported >
// known-invalid > exact equality. Seven states, two slots, four initial pairs.
template <class T>
void exercise() {
    using S = Slots<typename T::Port, typename T::Blob>;
    using D = typename T::Disk;
    for (unsigned initial = 0; initial < 4; ++initial)
        for (unsigned a = 0; a < 7; ++a)
            for (unsigned b = 0; b < 7; ++b) {
                S io;
                D journal(io);
                auto ram = T::value(3);
                for (unsigned i = 0; i < 2; ++i)
                    if (initial & (1u << i)) {
                        io.states[i] = SlotState::ok;
                        io.records[i] = T::record(1, i + 1);
                    }
                CHECK(journal.revalidate() == BaselineCheck::no_baseline && io.claims == 0);
                CHECK(T::load(journal, ram) == (initial ? StorageRead::ok : StorageRead::missing));
                const auto original = io.records;
                const auto states = io.states;
                journal.invalidate_observation();
                for (unsigned i = 0; i < 2; ++i) {
                    switch (i ? b : a) {
                        case 0:
                            break;  // exact original
                        case 1:
                            io.states[i] = SlotState::missing;
                            break;
                        case 2:
                            io.states[i] = SlotState::ok;
                            io.records[i] = T::record(2, 10 + i);
                            break;
                        case 3:
                            io.states[i] = SlotState::ok;
                            io.records[i] = T::record(2, 10 + i);
                            io.records[i].back() ^= 1;
                            break;
                        case 4:
                            io.states[i] = SlotState::ok;
                            io.records[i] = T::record(2, 10 + i);
                            T::unsupported(io.records[i]);
                            break;
                        case 5:
                            io.states[i] = SlotState::unavailable;
                            break;
                        case 6:
                            io.states[i] = static_cast<SlotState>(99);
                            break;
                    }
                }
                const auto same = [&](unsigned i) {
                    return io.states[i] == states[i] &&
                           (states[i] == SlotState::missing || io.records[i] == original[i]);
                };
                const auto expected = a >= 5 || b >= 5     ? BaselineCheck::unavailable
                                      : a == 4 || b == 4   ? BaselineCheck::unsupported
                                      : a == 3 || b == 3   ? BaselineCheck::invalid
                                      : same(0) && same(1) ? BaselineCheck::matched
                                                           : BaselineCheck::changed;
                const auto before = io.records;
                const auto before_states = io.states;
                CHECK(journal.revalidate() == expected && io.writes == 0 && io.records == before &&
                      io.states == before_states && !io.held && io.claims == io.releases);
                if (expected != BaselineCheck::matched)
                    CHECK(!T::save(journal, T::value(3)) && io.writes == 0 && io.records == before);
                // Restore exact old bytes deliberately in the fixture; read-only recheck
                // must not publish or save anything. Production anti-rollback not claimed.
                io.records = original;
                io.states = states;
                CHECK(journal.revalidate() == BaselineCheck::matched && io.writes == 0);
                CHECK(T::save(journal, T::value(3)) && io.writes == 1);
            }
    // Same generation with different valid bytes is still a changed baseline;
    // two different valid records at one generation are an invalid conflict.
    {
        S io;
        D journal(io);
        auto ram = T::value(3);
        io.records[0] = T::record(1, 7);
        io.states[0] = SlotState::ok;
        CHECK(T::load(journal, ram) == StorageRead::ok);
        const auto original = io.records[0];
        io.records[0] = T::record(2, 7);
        CHECK(journal.revalidate() == BaselineCheck::changed && !T::save(journal, T::value(3)) &&
              io.writes == 0);
        io.records[0] = original;
        io.records[1] = T::record(2, 7);
        io.states[1] = SlotState::ok;
        CHECK(journal.revalidate() == BaselineCheck::invalid && !T::save(journal, T::value(3)) &&
              io.writes == 0);
        io.states[1] = SlotState::missing;
        CHECK(journal.revalidate() == BaselineCheck::matched);
    }
    S io;
    D journal(io);
    auto ram = T::value(1);
    CHECK(T::load(journal, ram) == StorageRead::missing);
    io.busy = true;
    CHECK(journal.revalidate() == BaselineCheck::unavailable && !T::save(journal, ram));
    io.busy = false;
    CHECK(journal.revalidate() == BaselineCheck::matched);
    io.release_fail = true;
    CHECK(journal.revalidate() == BaselineCheck::unavailable);
    io.release_fail = false;
    CHECK(journal.revalidate() == BaselineCheck::no_baseline && !T::save(journal, ram));
    CHECK(T::load(journal, ram) == StorageRead::missing);
    io.fail = true;
    CHECK(!T::save(journal, ram) && io.uncertain == 1);
    io.fail = false;
    CHECK(journal.revalidate() == BaselineCheck::no_baseline && !T::save(journal, ram));
    CHECK(T::load(journal, ram) == StorageRead::missing && T::save(journal, ram));
    journal.forget_baseline();
    CHECK(journal.revalidate() == BaselineCheck::no_baseline && !T::save(journal, T::value(2)));
}
int main() {
    exercise<Prefs>();
    exercise<Work>();
    Slots<SlotIo, Record> slots;
    SdSettings journal(slots);
    auto old = Prefs::value(1), newer = Prefs::value(2), out = old;
    CHECK(journal.read(out) == StorageRead::missing && journal.write(old));
    slots.records[1] = Prefs::record(2, 2);
    slots.states[1] = SlotState::ok;
    CHECK(journal.read_candidate(out) == StorageRead::ok && out == newer);
    // A second read or write cannot bypass the tentative read's publication.
    CHECK(journal.read(out) == StorageRead::unavailable && !journal.write(newer));
    journal.finish_candidate(false);
    CHECK(journal.revalidate() == BaselineCheck::changed && !journal.write(old));
    slots.states[1] = SlotState::missing;
    CHECK(journal.revalidate() == BaselineCheck::matched && journal.write(newer));
    CHECK(journal.read_candidate(out) == StorageRead::ok && out == newer);
    journal.finish_candidate(true);
    CHECK(journal.revalidate() == BaselineCheck::matched);
    // A discarded valid candidate may not create an initial anchor either.
    SdSettings fresh(slots);
    CHECK(fresh.read_candidate(out) == StorageRead::ok);
    fresh.finish_candidate(false);
    CHECK(fresh.revalidate() == BaselineCheck::no_baseline);
    std::cout << "392 exact-pair scenarios, checked release/uncertainty, tentative read adoption "
                 "and read-only revalidation passed\n";
    return meshable_test::summary("storage_revalidation");
}
