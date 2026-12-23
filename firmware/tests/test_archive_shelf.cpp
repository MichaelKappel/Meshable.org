#include "workspace_reference.hpp"
#include "archive_shelf.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/resource.h>
#include <csignal>
#include "check.hpp"
using namespace meshable::simulator;
using namespace meshable::simulator::archive;
using namespace meshable::pager_app;
using namespace dualmesh;
namespace fs = std::filesystem;
static WorkspaceRecord load(const fs::path& path) {
    WorkspaceRecord b{};
    std::ifstream f(path, std::ios::binary);
    CHECK(f.read(reinterpret_cast<char*>(b.data()), b.size()) && f.peek() == EOF);
    return b;
}
static void write(const fs::path& path, const WorkspaceRecord& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    CHECK(f.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}
static Workspace example(unsigned segment) {
    Workspace w;
    w.set_recording(true);
    CHECK(w.put_contact(Network::meshtastic, "secret-contact", "not exported"));
    CHECK(w.save_draft(Network::meshcore, "secret-destination", "not exported"));
    for (unsigned i = 0; i < history_capacity; ++i) {
        const auto n = i % 2 ? Network::meshcore : Network::meshtastic;
        CHECK(w.append_history(
            i == 1   ? HistoryKind::public_group
            : i == 2 ? HistoryKind::public_pki
            : i == 3 ? HistoryKind::queued
                     : HistoryKind::received,
            n,
            i == 1   ? group_fixture_label
            : i == 2 ? pki_fixture_label
                     : "Peer",
            "segment " + std::to_string(segment) + " message " + std::to_string(i)));
    }
    return w;
}
int main() {
    char tmp[] = "/tmp/meshable-archive-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path root(tmp);
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{root};
    const auto state = root / "state", fault = root / "fault", other = root / "other",
               unsafe = root / "unsafe";
    CHECK(fs::create_directory(state) && fs::create_directory(fault) &&
          fs::create_directory(unsafe));
    Workspace w = example(0);
    WorkspaceRecord record{};
    CHECK(encode(w, 0, record));
    Workspace decoded{};
    CHECK(decode(record, 0, decoded));
    CHECK(!decoded.recording() && !decoded.contact_size() && !decoded.draft() &&
          decoded.history_size() == history_capacity);
    CHECK(!decode(record, 1, decoded));
    CHECK(!meshable::pager_storage::decode_workspace(record, decoded));
    CHECK(!encode(w, capacity, record));
    for (std::size_t i = 0; i < record.size(); ++i) {
        auto mutated = record;
        mutated[i] ^= 1;
        CHECK(!decode(mutated, 0, decoded));
        CHECK(decoded.history_size() == history_capacity);
    }
    // Independent predecessor-format construction: history-only MSW, then
    // magic/CRC change. All archive bytes and version selection must match.
    Workspace history_only;
    for (unsigned i = 0; i < w.history_size(); ++i) {
        const auto& e = *w.history(i);
        CHECK(history_only.append_history(e.kind, e.network, e.peer.view(), e.body.view()));
    }
    WorkspaceRecord legacy{};
    CHECK(meshable::pager_storage::encode_workspace(history_only, 1, legacy));
    legacy[2] = 'A';
    meshable::pager_storage::workspace_put_word(legacy, legacy.size() - 4,
                                                meshable::pager_storage::workspace_crc(legacy));
    CHECK(legacy == record);
    // Repair CRC after each byte mutation to challenge canonical admission,
    // not merely the checksum. Compare to predecessor decode/re-encode rules.
    for (std::size_t i = 0; i < record.size() - 4; ++i) {
        auto bad = record;
        bad[i] ^= 1;
        meshable::pager_storage::workspace_put_word(bad, bad.size() - 4,
                                                    meshable::pager_storage::workspace_crc(bad));
        auto converted = bad;
        converted[2] = 'W';
        meshable::pager_storage::workspace_put_word(
            converted, converted.size() - 4, meshable::pager_storage::workspace_crc(converted));
        Workspace prior;
        WorkspaceRecord canonical{};
        const bool expected = bad[2] == 'A' && !bad[4] && bad[5] && !bad[6] && !bad[7] &&
                              meshable::pager_storage::workspace_word(bad, 8) == 1 &&
                              meshable::pager_storage::decode_predecessor(converted, prior) &&
                              encode(prior, 0, canonical) && canonical == bad;
        CHECK(valid(bad, 0) == expected);
        CHECK(decode(record, 0, decoded));
        const auto revision = decoded.revision();
        CHECK(decode(bad, 0, decoded) == expected);
        if (!expected) {
            CHECK(decoded.matches_revision(revision));
            CHECK(encode(decoded, 0, canonical) && canonical == record);
        }
    }
    {
        MountedDirectory owner(state);
        meshable::pager_storage::SessionAccess access(owner, owner.identity());
        Shelf shelf(owner, access);
        Page page{};
        CHECK(shelf.find({}, "", 0, page) == Status::missing && page.entries == 0);
        CHECK(shelf.seal(Workspace{}) == Status::empty);
        // A read-only host owner (or failed scratch allocation) still reads,
        // but must not acquire a write lease or create any archive leaf.
        Shelf no_scratch(owner, access, false);
        CHECK(!no_scratch.can_seal() && no_scratch.seal(w) == Status::unavailable &&
              fs::is_empty(state));
        CHECK(no_scratch.find({}, "", 0, page) == Status::missing && page.entries == 0);
        const auto revision = w.revision();
        CHECK(shelf.seal(w) == Status::ok && w.revision() == revision &&
              w.history_size() == history_capacity);
        CHECK(load(state / MountedDirectory::archive_leaves[0]) == record);
        CHECK(shelf.seal(w) == Status::duplicate);
        CHECK(shelf.find({}, "SEGMENT 0", 1, page) == Status::ok && page.matches == 16 &&
              page.count == 8 && page.rows[0].entry == 8);
        CHECK(shelf.find(Network::meshtastic, "peer", 0, page) == Status::ok && page.matches == 7);
        CHECK(shelf.find(Network::meshcore, "", 0, page) == Status::ok && page.matches == 8 &&
              page.rows[0].message.kind == HistoryKind::public_group);
        CHECK(shelf.find({}, "", 16, page) == Status::bad_query && page.matches == 8);
        CHECK(shelf.find({}, std::string(33, 'x'), 0, page) == Status::bad_query);
        CHECK(shelf.find(static_cast<Network>(255), "", 0, page) == Status::bad_query);
        CHECK(access.acquire(owner.identity().generation));
        CHECK(shelf.find({}, "", 0, page) == Status::unavailable);
        CHECK(access.release(owner.identity().generation));
        for (unsigned i = 1; i < capacity; ++i)
            CHECK(shelf.seal(example(i)) == Status::ok);
        CHECK(shelf.seal(example(capacity)) == Status::full);
        CHECK(shelf.seal(w) == Status::duplicate);
        CHECK(load(state / MountedDirectory::archive_leaves[0]) == record);
        for (unsigned p = 0; p < 16; ++p) {
            CHECK(shelf.find({}, "", p, page) == Status::ok && page.entries == 128 &&
                  page.matches == 128 && page.count == 8);
            for (unsigned i = 0; i < page.count; ++i) {
                CHECK(page.rows[i].segment == (p * 8 + i) / 16 &&
                      page.rows[i].entry == (p * 8 + i) % 16);
            }
        }
        CHECK(shelf.find({}, "absent", 0, page) == Status::ok && page.matches == 0 &&
              page.count == 0);
        ArchiveBrowser frozen;
        CHECK(shelf.snapshot(frozen) == Status::ok && frozen.entries() == 128);
        // Exhaustive page parity against independent frozen index for all
        // network scopes and case-insensitive, sparse and empty matches.
        const std::array<std::optional<Network>, 3> networks{
            {{}, Network::meshcore, Network::meshtastic}};
        for (const auto n : networks)
            for (const std::string_view q : {"", "PEER", "segment 3", "message 1", "absent"}) {
                CHECK(frozen.filter(n, q));
                for (unsigned p = 0; p < 16; ++p) {
                    CHECK(shelf.find(n, q, p, page) == Status::ok &&
                          page.matches == frozen.matches() && page.segments == 8 &&
                          page.entries == 128 && page.number == p);
                    const auto count =
                        page.matches > p * 8 ? std::min(8u, page.matches - p * 8) : 0u;
                    CHECK(page.count == count);
                    for (unsigned i = 0; i < count; ++i) {
                        const auto& expected = *frozen.match(p * 8 + i);
                        const auto& actual = page.rows[i];
                        CHECK(actual.segment == expected.segment &&
                              actual.entry == expected.entry &&
                              actual.message.kind == expected.message.kind &&
                              actual.message.network == expected.message.network &&
                              actual.message.peer.view() == expected.message.peer.view() &&
                              actual.message.body.view() == expected.message.body.view());
                    }
                }
            }
        CHECK(frozen.filter({}, ""));
        // The view is explicitly a frozen capture, not a live disk index. No
        // rescan needed to navigate/refilter even if a subsequent capture fails.
        const auto last = state / MountedDirectory::archive_leaves[7];
        auto saved = load(last);
        fs::resize_file(last, 1);
        Page sentinel{};
        sentinel.matches = 1234;
        sentinel.count = 1;
        sentinel.rows[0].entry = 99;
        CHECK(shelf.find({}, "", 0, sentinel) == Status::invalid && sentinel.matches == 1234 &&
              sentinel.count == 1 && sentinel.rows[0].entry == 99);
        CHECK(shelf.snapshot(frozen) == Status::invalid && frozen.ready() &&
              frozen.entries() == 128 && frozen.filter({}, "SEGMENT 7") && frozen.matches() == 16);
        frozen.close();
        CHECK(shelf.snapshot(frozen) == Status::invalid && !frozen.ready());
        CHECK(shelf.capture_closed(frozen) == ArchiveRead::invalid && !frozen.ready() &&
              !frozen.entries());
        // A canonical workspace may hold nonprintable message data, but the
        // archive display admission must reject it in both browsing paths.
        Workspace nonprint;
        CHECK(nonprint.append_history(HistoryKind::received, Network::meshcore, "peer",
                                      "line\nbreak"));
        WorkspaceRecord nonprint_record{};
        CHECK(encode(nonprint, 7, nonprint_record));
        write(last, nonprint_record);
        CHECK(shelf.find({}, "", 0, sentinel) == Status::invalid && sentinel.matches == 1234 &&
              sentinel.rows[0].entry == 99);
        CHECK(shelf.capture_closed(frozen) == ArchiveRead::invalid && !frozen.ready());
        write(last, saved);
        CHECK(shelf.capture_closed(frozen) == ArchiveRead::verified && frozen.entries() == 128);
        CHECK(shelf.capture_closed(frozen) == ArchiveRead::unavailable && frozen.entries() == 128);
        frozen.close();
        CHECK(shelf.snapshot(frozen) == Status::ok && frozen.matches() == 128 &&
              frozen.position() == 1);
    }
    {
        MountedDirectory owner(state);
        meshable::pager_storage::SessionAccess access(owner, owner.identity());
        Shelf shelf(owner, access);
        Page page{};
        CHECK(shelf.find({}, "", 0, page) == Status::ok && page.segments == 8);
        const auto last = state / MountedDirectory::archive_leaves[7];
        auto saved = load(last);
        auto corrupt = saved;
        corrupt[3] = 9;
        meshable::pager_storage::workspace_put_word(
            corrupt, corrupt.size() - 4, meshable::pager_storage::workspace_crc(corrupt));
        write(last, corrupt);
        CHECK(shelf.find({}, "", 0, page) == Status::invalid && page.segments == 8);
        CHECK(shelf.seal(example(9)) == Status::invalid);
        write(last, saved);
        fs::resize_file(last, 1);
        CHECK(shelf.find({}, "", 0, page) == Status::invalid);
        write(last, saved);
        const auto first = state / MountedDirectory::archive_leaves[0];
        fs::remove(first);
        CHECK(shelf.find({}, "", 0, page) == Status::invalid);
        write(first, record);
        fs::rename(state, other);
        CHECK(fs::create_directory(state));
        CHECK(shelf.find({}, "", 0, page) == Status::unavailable && fs::is_empty(state));
        CHECK(shelf.seal(w) == Status::unavailable);
    }
    {
        MountedDirectory owner(fault);
        meshable::pager_storage::SessionAccess access(owner, owner.identity());
        Shelf shelf(owner, access);
        CHECK(shelf.seal(w) == Status::ok);
        struct rlimit old {
        }, limit{};
        CHECK(::getrlimit(RLIMIT_FSIZE, &old) == 0);
        limit = old;
        limit.rlim_cur = 64;
        auto handler = std::signal(SIGXFSZ, SIG_IGN);
        CHECK(::setrlimit(RLIMIT_FSIZE, &limit) == 0);
        const auto result = shelf.seal(example(1));
        CHECK(::setrlimit(RLIMIT_FSIZE, &old) == 0);
        std::signal(SIGXFSZ, handler);
        CHECK(result == Status::uncertain && !owner.ready());
        CHECK(load(fault / MountedDirectory::archive_leaves[0]) == record);
        CHECK(fs::file_size(fault / MountedDirectory::archive_leaves[1]) == 64);
        Page page{};
        CHECK(shelf.find({}, "", 0, page) == Status::unavailable);
    }
    {
        MountedDirectory owner(fault);
        meshable::pager_storage::SessionAccess access(owner, owner.identity());
        Shelf shelf(owner, access);
        Page page{};
        CHECK(shelf.find({}, "", 0, page) == Status::invalid);
        CHECK(shelf.seal(w) == Status::invalid);
    }
    {
        fs::create_symlink(fault / MountedDirectory::archive_leaves[0],
                           unsafe / MountedDirectory::archive_leaves[0]);
        MountedDirectory owner(unsafe);
        meshable::pager_storage::SessionAccess access(owner, owner.identity());
        Shelf shelf(owner, access);
        Page page{};
        CHECK(shelf.find({}, "", 0, page) == Status::unavailable);
    }
    std::cout << "Archive shelf: 5087 record-byte mutations, 128 paged entries, typed origins, "
                 "history-only export, immutable quota, torn write and restart passed\n";
    return meshable_test::summary("archive_shelf");
}
