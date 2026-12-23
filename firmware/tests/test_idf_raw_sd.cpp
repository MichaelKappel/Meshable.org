#include "../native-idf/main/idf_raw_sd.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_sd;
using namespace meshable::pager_storage;
using namespace meshable::pager_bus;
struct Owner : MediaAccess, RawReadAuthority {
    bool valid_now{true}, offline{true}, revoke_on_valid{};
    std::uint64_t now{1};
    bool acquire(std::uint64_t) noexcept override { return false; }
    bool release(std::uint64_t) noexcept override { return false; }
    bool valid(std::uint64_t lease) noexcept override {
        if (revoke_on_valid) offline = false;
        return valid_now && lease == 7;
    }
    bool missing_verified(const char*) noexcept override { return false; }
    bool offline_exclusive(std::uint64_t lease) noexcept override { return offline && lease == 7; }
    std::uint64_t monotonic_us() noexcept override { return now; }
};
static Owner* active;
int main() {
    Sector512 out{};
    IdfRawReader detached;
    CHECK(!detached.read_sector(1, out));
    Owner owner;
    active = &owner;
    SpiGate gate;
    sdmmc_card_t card;
    IdfRawReader reader(card, owner, gate, owner, 7, 10);
    owner.offline = false;
    CHECK(!reader.read_sector(3, out) && !card.reads);
    owner.offline = true;
    owner.valid_now = false;
    CHECK(!reader.read_sector(3, out) && !card.reads);
    owner.valid_now = true;
    CHECK(!reader.read_sector(100, out) && !card.reads);
    card.csd.capacity = -1;
    CHECK(!reader.read_sector(3, out) && !card.reads);
    card.csd.capacity = 100;
    card.csd.sector_size = 4096;
    CHECK(!reader.read_sector(3, out) && !card.reads);
    card.csd.sector_size = 512;
    gate.radio_pending(true);
    CHECK(!reader.read_sector(3, out) && !card.reads);
    gate.radio_pending(false);
    CHECK(!reader.read_sector(3, out) && !card.reads);  // authority alone is insufficient
    CHECK(gate.reserve_sd(7));
    CHECK(reader.read_sector(3, out) && card.reads == 1 && out[511] == 3 && gate.sd_idle(7) &&
          !gate.may_suspend());
    card.during_read = []() { active->valid_now = false; };
    CHECK(!reader.read_sector(4, out) && out[0] == 3 && reader.faulted() && gate.faulted());
    owner.valid_now = true;
    card.during_read = nullptr;
    CHECK(!reader.read_sector(4, out) && card.reads == 2);
    SpiGate late;
    CHECK(late.reserve_sd(7));
    IdfRawReader slow(card, owner, late, owner, 7, 10);
    card.during_read = []() { active->now += 11; };
    CHECK(!slow.read_sector(5, out) && out[0] == 3 && late.faulted() && !late.busy());
    SpiGate failed;
    CHECK(failed.reserve_sd(7));
    IdfRawReader err(card, owner, failed, owner, 7, 10);
    card.during_read = nullptr;
    card.result = ESP_ERR_TIMEOUT;
    CHECK(!err.read_sector(6, out) && failed.faulted() && failed.busy() && out[0] == 3);
    card.result = ESP_OK;
    {
        Owner o;
        SpiGate g;
        CHECK(g.reserve_sd(7));
        IdfRawReader r(card, o, g, o, 7, 10);
        o.revoke_on_valid = true;
        const auto n = card.reads;
        CHECK(!r.read_sector(1, out) && r.faulted() && g.faulted() && card.reads == n &&
              out[0] == 3);
    }
    {
        Owner o;
        SpiGate g;
        CHECK(g.reserve_sd(7));
        IdfRawReader r(card, o, g, o, 7, 10);
        o.now = UINT64_MAX;
        const auto n = card.reads;
        CHECK(!r.read_sector(1, out) && r.faulted() && g.faulted() && card.reads == n &&
              out[0] == 3);
    }
    {
        Owner o;
        SpiGate g;
        CHECK(g.reserve_sd(7));
        IdfRawReader r(card, o, g, o, 7, 10);
        o.valid_now = false;
        const auto n = card.reads;
        CHECK(!r.read_sector(1, out) && r.faulted() && g.faulted() && card.reads == n);
    }
    {
        Owner o;
        SpiGate g;
        CHECK(g.reserve_sd(7));
        IdfRawReader r(card, o, g, o, 7, 10);
        active = &o;
        card.during_read = []() { active->now = UINT64_MAX; };
        CHECK(!r.read_sector(1, out) && r.faulted() && g.faulted() && !g.busy() && out[0] == 3);
        card.during_read = nullptr;
    }
    return meshable_test::summary("idf_raw_sd");
}
