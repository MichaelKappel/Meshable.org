#pragma once
#include "../../boards/lilygo/tlora-pager-lr1121/storage/arduino_sd.hpp"
class FakeMediaAccess final : public meshable::pager_storage::MediaAccess {
public:
    explicit FakeMediaAccess(fs::FS& fs) : fs_(fs) {}
    std::uint64_t current{};
    bool busy{}, lose_on_release{}, uncertain{};
    unsigned acquisitions{}, releases{}, checks{}, lose_on_check{};
    bool acquire(std::uint64_t lease) noexcept override {
        if (!lease || lease != current || busy) return false;
        busy = true;
        ++acquisitions;
        return true;
    }
    bool release(std::uint64_t lease) noexcept override {
        ++releases;
        busy = false;
        if (lose_on_release) ++current;
        return current == lease;
    }
    bool valid(std::uint64_t lease) noexcept override {
        if (++checks == lose_on_check) ++current;
        return busy && current == lease;
    }
    bool missing_verified(const char* path) noexcept override {
        return busy && !uncertain && !fs_.failed && !fs_.exists(path);
    }

private:
    fs::FS& fs_;
};
