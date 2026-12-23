#pragma once
#include <FS.h>
#include "media_access.hpp"
#include "sd_settings.hpp"
#include "sd_workspace.hpp"
#include <type_traits>
namespace meshable::pager_storage {
// One mounted session per instance. On media change discard the slots AND
// journals, construct fresh instances and explicitly reload. No mount/format.
template <class Port, class Blob>
class ArduinoJournalSlots final : public Port {
public:
    ArduinoJournalSlots(fs::FS& fs, MediaAccess& owner, std::uint64_t lease) noexcept
        : fs_(fs), owner_(owner), lease_(lease) {}
    ArduinoJournalSlots(const ArduinoJournalSlots&) = delete;
    void detach() noexcept {
        if (held_) end();
        lease_ = 0;
    }
    bool begin() noexcept override {
        if (held_ || !lease_ || !owner_.acquire(lease_)) return false;
        held_ = true;
        fault_ = false;
        return true;
    }
    bool end() noexcept override {
        if (!held_) return false;
        const bool current = owner_.valid(lease_);
        const bool released = owner_.release(lease_);
        held_ = false;
        if (!current || !released || fault_) {
            lease_ = 0;
            return false;
        }
        return true;
    }
    SlotState read(unsigned slot, Blob& out) noexcept override {
        if (slot > 1) return SlotState::unavailable;
        if (!usable()) return SlotState::unavailable;
        auto file = fs_.open(path(slot), FILE_READ);
        auto result = SlotState::unavailable;
        if (!file) {
            if (owner_.missing_verified(path(slot))) result = SlotState::missing;
        } else {
            if (file.isDirectory() || file.size() != out.size())
                result = SlotState::invalid;
            else if (file.read(candidate_.data(), candidate_.size()) == candidate_.size())
                result = SlotState::ok;
            file.close();
        }
        if (!usable()) return SlotState::unavailable;
        if (result == SlotState::ok) out = candidate_;
        return result;
    }
    bool replace(unsigned slot, const Blob& record) noexcept override {
        if (slot > 1) return false;
        if (!usable()) return false;
        auto file = fs_.open(path(slot), FILE_WRITE);
        bool ok = false;
        if (file) {
            if (!file.isDirectory()) {
                ok = file.write(record.data(), record.size()) == record.size();
                file.flush();
            }
            file.close();
        }
        if (!usable()) return false;
        return ok;
    }

private:
    bool usable() noexcept {
        if (!held_ || fault_) return false;
        if (!owner_.valid(lease_)) {
            fault_ = true;
            return false;
        }
        return true;
    }
    static const char* path(unsigned slot) noexcept {
        if constexpr (std::is_same_v<Blob, Record>)
            return slot ? "/meshable-prefs-b.bin" : "/meshable-prefs-a.bin";
        else
            return slot ? "/meshable-workspace-b.bin" : "/meshable-workspace-a.bin";
    }
    fs::FS& fs_;
    MediaAccess& owner_;
    std::uint64_t lease_;
    Blob candidate_{};
    bool held_{}, fault_{};
};
using ArduinoSdSlots = ArduinoJournalSlots<SlotIo, Record>;
using ArduinoWorkspaceSlots = ArduinoJournalSlots<WorkspaceSlots, WorkspaceRecord>;
}  // namespace meshable::pager_storage
