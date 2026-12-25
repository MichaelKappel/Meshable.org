// Synthetic storage only: no actual SD, private records, or radio access.
#include "storage/sd_workspace.hpp"
#include <cstdlib>
#include <iostream>
#include <cstdint>
using namespace meshable::pager_app;
using namespace meshable::pager_storage;
using dualmesh::Network;
namespace {
void require_at(bool ok, int line) {
    if (!ok) {
        std::cerr << "Storage invariant failed at line " << line << '\n';
        std::abort();
    }
}
#define require(ok) require_at((ok), __LINE__)
void repair(SettingsBlob& b) {
    auto crc = settings_crc(b);
    for (unsigned i = 0; i < 4; ++i)
        b[12 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
}
void repair(WorkspaceRecord& b) {
    workspace_put_word(b, b.size() - 4, workspace_crc(b));
}
void exercise(const std::uint8_t* data, std::size_t size) {
    if (!size) return;
    if ((data[0] & 1) == 0) {
        auto b = encode_settings(PreferencesState{});
        for (std::size_t i = 1; i + 1 < size; i += 2)
            b[data[i] % b.size()] = data[i + 1];
        if (data[0] & 2) repair(b);
        PreferencesState p{25, 20, false, true, true}, before = p;
        const bool ok = decode_settings(b, p);
        if (ok) {
            require(p.valid());
            require(encode_settings(p) == b);
        } else
            require(p == before);
        auto r = encode(b, 1);
        for (std::size_t i = 1; i + 1 < size; i += 2)
            r[data[i] % r.size()] = data[i + 1];
        if (data[0] & 4) put_word(r, 20, record_crc(r));
        SettingsBlob out = encode_settings(before), saved = out;
        if (decode(r, out)) {
            require(encode(out, word(r, 16)) == r);
        } else
            require(out == saved);
        return;
    }
    Workspace seed, scratch;
    seed.set_recording(true);
    const unsigned count = (data[0] & 4) ? 16 : 1;
    for (unsigned i = 0; i < count; ++i)
        require(seed.add_history(HistoryKind::received, Network::meshcore, "peer", "message"));
    require(seed.put_contact(Network::meshcore, "peer", "label"));
    require(seed.save_draft(Network::meshtastic, "peer", "draft"));
    WorkspaceRecord r{}, canonical{};
    require(encode_workspace(seed, 1, r));
    for (std::size_t i = 1; i + 2 < size; i += 3) {
        const auto offset = (static_cast<unsigned>(data[i]) * 256 + data[i + 1]) % r.size();
        r[offset] = data[i + 2];
    }
    if (data[0] & 2) repair(r);
    if (decode_workspace(r, scratch)) {
        require(scratch.history_size() <= history_capacity &&
                scratch.contact_size() <= contact_capacity);
        require(encode_workspace(scratch, workspace_word(r, 8), canonical));
        require(r == canonical);
    }
}
}  // namespace
#ifdef MESHABLE_LIBFUZZER
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    exercise(data, size);
    return 0;
}
#else
int main() {
    std::uint32_t seed = 0x4d534f53;
    auto random = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    std::array<std::uint8_t, 25> data{};
    for (unsigned i = 0; i < 4000; ++i) {
        for (auto& x : data)
            x = static_cast<std::uint8_t>(random());
        exercise(data.data(), 1 + random() % data.size());
    }
    for (unsigned field = 4; field <= 6; ++field)
        for (unsigned value = 0; value < 256; ++value) {
            auto b = encode_settings(PreferencesState{});
            b[field] = static_cast<std::uint8_t>(value);
            repair(b);
            PreferencesState out{};
            const bool expected = field == 4   ? (value >= 25 && value <= 100 && value % 25 == 0)
                                  : field == 5 ? (value <= 100 && value % 20 == 0)
                                               : value < 16;  // v0.1.246: four flags
            require(decode_settings(b, out) == expected);
        }
    for (unsigned p = 0; p < workspace_size - 4; ++p) {
        const std::uint8_t mutation[] = {3, static_cast<std::uint8_t>(p / 256),
                                         static_cast<std::uint8_t>(p % 256), 255};
        exercise(mutation, sizeof mutation);
    }
    std::cout << "Storage mutations: 4000 fixed-seed inputs, 768 exhaustive settings fields, "
              << workspace_size - 4 << " workspace byte mutations\n";
}
#endif
