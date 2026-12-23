#pragma once
#include "storage/sd_settings.hpp"
#include "storage/sd_workspace.hpp"
#include <filesystem>
#include <fstream>
#include <type_traits>
namespace meshable::simulator {
// Explicit private directory, never creates directories or follows slot symlinks.
// Host-only surrogate for removable storage; not a physical FAT durability test.
template <class Port, class Record>
class DirectoryJournalSlots final : public Port {
public:
    explicit DirectoryJournalSlots(std::filesystem::path root) : root_(std::move(root)) {}
    pager_storage::SlotState read(unsigned slot, Record& out) noexcept override {
        using pager_storage::SlotState;
        try {
            if (slot > 1 || !std::filesystem::is_directory(root_)) return SlotState::unavailable;
            const auto p = path(slot);
            const auto st = std::filesystem::symlink_status(p);
            if (st.type() == std::filesystem::file_type::not_found) return SlotState::missing;
            if (!std::filesystem::is_regular_file(st)) return SlotState::invalid;
            if (std::filesystem::file_size(p) != out.size()) return SlotState::invalid;
            Record candidate{};
            std::ifstream in(p, std::ios::binary);
            if (!in.read(reinterpret_cast<char*>(candidate.data()), candidate.size()))
                return SlotState::unavailable;
            out = candidate;
            return SlotState::ok;
        } catch (...) {
            return SlotState::unavailable;
        }
    }
    bool replace(unsigned slot, const Record& r) noexcept override {
        try {
            if (slot > 1 || !std::filesystem::is_directory(root_)) return false;
            const auto p = path(slot);
            const auto st = std::filesystem::symlink_status(p);
            if (st.type() != std::filesystem::file_type::not_found &&
                !std::filesystem::is_regular_file(st))
                return false;
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(r.data()), r.size());
            out.close();
            return out.good();
        } catch (...) {
            return false;
        }
    }

private:
    std::filesystem::path path(unsigned slot) const {
        if constexpr (std::is_same_v<Record, pager_storage::Record>)
            return root_ / (slot ? "meshable-prefs-b.bin" : "meshable-prefs-a.bin");
        else
            return root_ / (slot ? "meshable-workspace-b.bin" : "meshable-workspace-a.bin");
    }
    std::filesystem::path root_;
};
using DirectorySlots = DirectoryJournalSlots<pager_storage::SlotIo, pager_storage::Record>;
using DirectoryWorkspaceSlots =
    DirectoryJournalSlots<pager_storage::WorkspaceSlots, pager_storage::WorkspaceRecord>;
}  // namespace meshable::simulator
