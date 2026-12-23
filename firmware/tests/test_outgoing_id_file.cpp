#include "pki_replay_file.hpp"
#include "direct_fixture_session.hpp"
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sys/resource.h>
#include "check.hpp"
using namespace meshable::simulator;
using namespace meshable::simulator::pki;
using namespace dualmesh;
namespace fs = std::filesystem;
using Access = meshable::pager_storage::SessionAccess;
constexpr auto mt = Network::meshtastic;
std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void write(const fs::path& p, const std::string& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(b.data(), static_cast<std::streamsize>(b.size()));
    CHECK(f.good());
}
// Recompute the public digest to prove that ordering is separately validated.
void append_raw(std::string& b, std::uint32_t id) {
    for (unsigned i = 0; i < 4; ++i)
        b.push_back(static_cast<char>(id >> (8 * i)));
    std::array<unsigned char, 32> h{};
    unsigned n{};
    CHECK(EVP_Digest(b.data(), b.size(), h.data(), &n, EVP_sha256(), nullptr) == 1 && n == 32);
    b.append(reinterpret_cast<const char*>(h.data()), h.size());
}
class FailedCommit final : public OutgoingIdStore {
public:
    StoreState load(ReplayState&) noexcept override { return StoreState::ready; }
    bool initialize() noexcept override { return false; }
    bool append(const ReplayState&, std::uint32_t) noexcept override {
        ++attempts;
        return false;
    }
    unsigned attempts{};
};
int main() {
    const auto accept_sink = [](const FixtureScheduler::Attempt&) noexcept {
        return FixtureScheduler::SinkResult::accepted;
    };
    char tmp[] = "/tmp/meshable-outid-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", other = base / "other", fault = base / "fault",
                              full = base / "full", bad = base / "bad", max = base / "max";
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    for (const auto& p : {root, fault, full, bad, max})
        CHECK(fs::create_directory(p));
    const auto leaf = MountedDirectory::sequence_leaf, rxleaf = MountedDirectory::replay_leaf;
    static_assert(!std::is_convertible_v<ReplayFile*, OutgoingIdStore*>);
    static_assert(!std::is_convertible_v<OutgoingIdFile*, ReplayStore*>);
    {
        FailedCommit store;
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &store);
        CHECK(!d.schedule(0, "X", mt, 1, 0, 0) && !d.schedule(1, "", mt, 1, 0, 0) &&
              store.attempts == 0);
        CHECK(!d.schedule(1, "X", mt, 1, 0, 0) && store.attempts == 1 && !gate.pending() &&
              !d.next_id());
        CHECK(!d.schedule(2, "X", mt, 1, 0, 0) && store.attempts == 1 && !d.initialize_ids());
    }
    std::string initial, one, two;
    {
        MountedDirectory owner(root);
        Access access(owner, owner.identity());
        ReplayFile rx(owner, access);
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        ReplayState in{};
        CHECK(!d.next_id() && !d.schedule(1, "X", mt, 1, 0, 0) && !fs::exists(root / leaf));
        CHECK(rx.initialize() && rx.append(in, 10));
        const auto incoming = bytes(root / rxleaf);
        CHECK(d.initialize_ids() && !d.initialize_ids() && d.next_id() == 1);
        initial = bytes(root / leaf);
        CHECK(initial == "MPKITX01");
        CHECK(!d.schedule(1, "", mt, 1, 0, 0) && bytes(root / leaf) == initial);
        CHECK(d.schedule(10, "X", mt, 1, 0, 100) && d.highest_id() == 10 && d.next_id() == 11 &&
              d.reserved_ids() == 1);
        one = bytes(root / leaf);
        CHECK(d.cancel() && bytes(root / leaf) == one && !d.schedule(10, "X", mt, 1, 0, 0) &&
              !d.schedule(9, "X", mt, 1, 0, 0));
        CHECK(d.schedule(d.next_id(), "Y", mt, 1, 0, 0));
        two = bytes(root / leaf);
        CHECK(two.size() == 80 && two.substr(0, one.size()) == one &&
              bytes(root / rxleaf) == incoming);
        FixtureScheduler::Attempt out{};
        CHECK(d.service(mt, 1, 0, true, out, accept_sink));
        CHECK(d.request() == 11 && d.cancel());
        // Spend before gate capture even if the configured network is subsequently unavailable.
        gate.uncertain();
        CHECK(!d.schedule(12, "Z", mt, 1, 1, 0) && d.highest_id() == 12 &&
              bytes(root / leaf).size() == 116);
    }
    {
        MountedDirectory owner(root);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.highest_id() == 12 && d.next_id() == 13 && d.reserved_ids() == 3 &&
              d.state() == DirectFixtureSession::State::idle && !gate.pending());
        CHECK(!d.schedule(12, "X", mt, 1, 0, 0) && !d.initialize_ids());
        ReplayState stale{};
        CHECK(!file.append(stale, 13));
        // An unexpected valid new prefix cannot silently replace the accepted baseline.
        auto changed = bytes(root / leaf);
        append_raw(changed, 14);
        write(root / leaf, changed);
        CHECK(!d.schedule(13, "X", mt, 1, 0, 0) && !gate.pending() && !d.next_id() &&
              bytes(root / leaf) == changed);
        CHECK(!d.schedule(15, "X", mt, 1, 0, 0));
    }
    {
        MountedDirectory owner(root);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.highest_id() == 14);
        fs::rename(root, other);
        CHECK(fs::create_directory(root));
        CHECK(!d.schedule(15, "X", mt, 1, 0, 0) && !d.next_id() && !gate.pending() &&
              fs::is_empty(root));
        fs::remove(root);
        fs::rename(other, root);
        CHECK(!d.schedule(15, "X", mt, 1, 0, 0));
    }
    // All byte positions of an intact two-entry ledger, and valid-but-unordered domains.
    {
        MountedDirectory owner(bad);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        ReplayFile rx(owner, access);
        for (std::size_t i = 0; i < two.size(); ++i) {
            auto damaged = two;
            damaged[i] ^= 1;
            write(bad / leaf, damaged);
            ReplayState s{};
            CHECK(file.load(s) == StoreState::blocked && s.count == 0);
        }
        for (auto ids : {std::array<std::uint32_t, 2>{10, 9}, std::array<std::uint32_t, 2>{10, 10},
                         std::array<std::uint32_t, 2>{0, 1}}) {
            auto b = initial;
            for (auto id : ids)
                append_raw(b, id);
            write(bad / leaf, b);
            ReplayState s{};
            CHECK(file.load(s) == StoreState::blocked);
        }
        // Valid prefixes are deliberately NOT an anti-rollback guarantee.
        for (std::size_t n = 0; n < two.size(); ++n) {
            write(bad / leaf, two.substr(0, n));
            ReplayState state{};
            const bool prefix = n == 8 || n == 44;
            CHECK(file.load(state) == (prefix ? StoreState::ready : StoreState::blocked));
            if (prefix) CHECK(state.count == (n - 8) / 36);
        }
        write(bad / leaf, bytes(root / rxleaf));
        ReplayState s{};
        CHECK(file.load(s) == StoreState::blocked);
        write(bad / rxleaf, two);
        CHECK(rx.load(s) == StoreState::blocked);
        write(bad / leaf, two);
        CHECK(file.load(s) == StoreState::ready && s.count == 2 && !file.append(s, 11) &&
              !file.append(s, 10));
    }
    {
        MountedDirectory owner(fault);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.initialize_ids() && d.schedule(1, "X", mt, 1, 0, 0) && d.cancel());
        const auto old_bytes = bytes(fault / leaf);
        struct rlimit old {
        }, limit{};
        CHECK(::getrlimit(RLIMIT_FSIZE, &old) == 0);
        limit = old;
        limit.rlim_cur = 60;
        auto handler = std::signal(SIGXFSZ, SIG_IGN);
        CHECK(::setrlimit(RLIMIT_FSIZE, &limit) == 0);
        const bool scheduled = d.schedule(2, "Y", mt, 1, 0, 0);
        CHECK(::setrlimit(RLIMIT_FSIZE, &old) == 0);
        std::signal(SIGXFSZ, handler);
        const auto torn = bytes(fault / leaf);
        CHECK(!scheduled && !gate.pending() && !d.next_id() && !owner.ready() &&
              torn.size() == 60 && torn.substr(0, old_bytes.size()) == old_bytes);
    }
    {
        MountedDirectory owner(fault);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(!d.next_id() && !d.initialize_ids());
    }
    {
        MountedDirectory owner(full);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.initialize_ids());
        for (std::uint32_t i = 1; i <= 64; ++i)
            CHECK(d.next_id() == i && d.schedule(i, "X", mt, 1, 0, 0) && d.cancel());
        CHECK(!d.next_id() && d.reserved_ids() == 64 && !d.schedule(65, "X", mt, 1, 0, 0) &&
              fs::file_size(full / leaf) == 2312);
    }
    {
        MountedDirectory owner(full);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(!d.next_id() && d.highest_id() == 64 && !d.initialize_ids());
    }
    {
        MountedDirectory owner(max);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        CHECK(gate.configure(direct_profile(), 0));
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.initialize_ids());
        CHECK(d.schedule(UINT32_MAX, "X", mt, 1, 0, 0) && d.cancel() && !d.next_id() &&
              !d.schedule(1, "X", mt, 1, 0, 0));
    }
    {
        MountedDirectory owner(max);
        Access access(owner, owner.identity());
        OutgoingIdFile file(owner, access);
        FixtureScheduler gate(direct_rule());
        Receiver receiver;
        DirectFixtureSession d(gate, receiver, &file);
        CHECK(d.highest_id() == UINT32_MAX && !d.next_id() && d.reserved_ids() == 1);
    }
    std::cout << "Outgoing public fixture IDs: separate domains, 80 byte mutations, strict order, "
                 "pre-schedule reservation, restart, 64-entry exhaustion, stale baseline, short "
                 "write and replacement passed\n";
    return meshable_test::summary("outgoing_id_file");
}
