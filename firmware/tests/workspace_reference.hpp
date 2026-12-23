#pragma once
// Reference decoder retained from the v0.1.119 predecessor for semantic parity.
// Test only; production must not call this materializing validator.
#include "../boards/lilygo/tlora-pager-lr1121/storage/sd_workspace.hpp"
namespace meshable::pager_storage {
inline bool decode_predecessor(const WorkspaceRecord& r, Workspace& scratch) noexcept {
    if (r[0] != 'M' || r[1] != 'S' || r[2] != 'W' || (r[3] != 1 && r[3] != 2) || r[4] > 1 ||
        r[5] > pager_app::history_capacity || r[6] > pager_app::contact_capacity || r[7] > 1 ||
        !workspace_word(r, 8) || !zero_range(r, 12, 4) ||
        workspace_word(r, r.size() - 4) != workspace_crc(r))
        return false;
    scratch.reset();
    scratch.set_recording(r[4] != 0);
    std::size_t p = 16;
    std::string_view peer, body;
    bool has_fixture = false;
    for (std::size_t i = 0; i < pager_app::history_capacity; ++i) {
        if (i >= r[5]) {
            if (!zero_range(r, p, history_wire)) return false;
            p += history_wire;
            continue;
        }
        auto k = static_cast<pager_app::HistoryKind>(r[p++]);
        auto n = static_cast<dualmesh::Network>(r[p++]);
        if (pager_app::fixture_history(k)) has_fixture = true;
        if (!field_read(r, p, 80, peer) || !field_read(r, p, 160, body) ||
            !scratch.append_history(k, n, peer, body))
            return false;
    }
    if (has_fixture != (r[3] == 2)) return false;
    for (std::size_t i = 0; i < pager_app::contact_capacity; ++i) {
        if (i >= r[6]) {
            if (!zero_range(r, p, contact_wire)) return false;
            p += contact_wire;
            continue;
        }
        auto n = static_cast<dualmesh::Network>(r[p++]);
        if (!field_read(r, p, 80, peer) || !field_read(r, p, 32, body) ||
            !scratch.put_contact(n, peer, body) || scratch.contact_size() != i + 1)
            return false;
    }
    if (r[7]) {
        auto n = static_cast<dualmesh::Network>(r[p++]);
        if (!field_read(r, p, 80, peer) || !field_read(r, p, 160, body) ||
            !scratch.save_draft(n, peer, body))
            return false;
    } else if (!zero_range(r, p, draft_wire))
        return false;
    return true;
}
}  // namespace meshable::pager_storage
