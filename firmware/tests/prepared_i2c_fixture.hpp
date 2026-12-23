#pragma once
#include "../native-idf/main/idf_prepared_i2c.hpp"
#include <array>
// Synthetic owner; SDK call counters let a test represent a lost-and-restored
// preparation during a transfer without any actual board I/O.
struct FakePreparedI2c final : meshable::pager_bus::PreparedI2cOwner {
    std::array<i2c_master_dev_handle_t, 4> handles{};
    std::uint64_t epoch{1};
    unsigned losses{}, change_at{};
    bool unknown{}, latched{};
    i2c_master_dev_handle_t changed_handle{};
    unsigned calls() const noexcept {
        unsigned n = 0;
        for (auto h : handles)
            if (h) n += h->calls;
        return n;
    }
    std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t h) noexcept override {
        if (!h || unknown || latched) return {};
        for (auto allowed : handles)
            if (h == allowed) {
                if ((!changed_handle || h == changed_handle) && change_at && calls() >= change_at)
                    return epoch + 1;
                return epoch;
            }
        return {};
    }
    void latch_recovery() noexcept override {
        if (!latched) {
            ++losses;
            latched = true;
        }
    }
};
