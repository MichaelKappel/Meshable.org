#include "../native-idf/main/idf_offline_sd_board.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_sd;
using namespace meshable::pager_bus;
struct Platform final : OfflineSdPlatform {
    OfflineSdEvidence evidence{7, true, true, true, true, true, true};
    std::uint64_t now{1};
    bool claim_ok{true}, finish_ok{true}, held{};
    unsigned claims{}, finishes{}, faults{};
    bool claim(std::uint64_t g) noexcept override {
        ++claims;
        if (!claim_ok || held || g != evidence.generation) return false;
        held = true;
        return true;
    }
    OfflineSdEvidence observe() noexcept override { return evidence; }
    std::uint64_t monotonic_us() noexcept override { return now; }
    bool finish(std::uint64_t g) noexcept override {
        ++finishes;
        if (!finish_ok || g != evidence.generation) return false;
        held = false;
        return true;
    }
    void latch_recovery() noexcept override { ++faults; }
};
static Platform* active;
int main() {
    using namespace sdk_sd_stub;
    using namespace sdk_bus_stub;
    using S = IdfOfflineSdBoard::State;
    using Stage = IdfOfflineSdBoard::Stage;
    IdfOfflineSdBoard detached;
    CHECK(!detached.reserve(7) && !starts);
    Platform p;
    SpiGate gate;
    IdfOfflineSdBoard b(p);
    IdfSdSession s(b, gate);
    p.claim_ok = false;
    CHECK(!s.acquire(7) && gate.may_suspend() && !starts && !p.held);
    p.claim_ok = true;
    CHECK(s.acquire(7) && b.state() == S::ready && p.held && starts == 1 && host_starts == 1 &&
          attaches == 1);
    CHECK(cfg.mosi_io_num == 34 && cfg.miso_io_num == 33 && cfg.sclk_io_num == 35 &&
          cfg.quadwp_io_num == -1 && cfg.data7_io_num == -1 && cfg.max_transfer_sz == 1024);
    CHECK(!gate.begin(SpiClient::radio, 1, 1, 1, 10).id &&
          !gate.begin(SpiClient::sd, 1, 1, 1, 10, 8).id);
    CHECK(s.inspect(7).result == meshable::pager_storage::LayoutResult::unknown);
    CHECK(s.release(7) && b.state() == S::closed && host_stops == 1 && frees == 1 && removes == 1 &&
          p.finishes == 1 && !p.held && gate.may_suspend());
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        x.evidence.rails_verified = false;
        CHECK(!session.acquire(7) && owner.state() == S::fault && owner.stage() == Stage::claimed &&
              x.held && x.faults == 1 && starts == 1 && g.faulted());
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        start_result = ESP_ERR_INVALID_STATE;
        CHECK(!session.acquire(7) && owner.stage() == Stage::spi_start && x.held && x.faults == 1 &&
              host_starts == 1 && frees == 1);
        start_result = ESP_OK;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        active = &x;
        during_start = []() { active->evidence.generation = 8; };
        CHECK(!session.acquire(7) && x.faults == 1 && host_starts == 1 && frees == 1);
        during_start = nullptr;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        host_start_result = ESP_ERR_TIMEOUT;
        CHECK(!session.acquire(7) && owner.stage() == Stage::host_start && x.held &&
              x.faults == 1 && frees == 1);
        host_start_result = ESP_OK;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        g.radio_pending(true);
        CHECK(!session.valid(7) && x.faults == 1 && g.faulted() && !session.release(7) && x.held);
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        host_stop_result = ESP_ERR_TIMEOUT;
        CHECK(!session.release(7) && owner.stage() == Stage::host_stop && x.held && x.faults == 1 &&
              frees == 1 && !x.finishes);
        host_stop_result = ESP_OK;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        free_result = ESP_ERR_TIMEOUT;
        CHECK(!session.release(7) && owner.stage() == Stage::spi_free && x.held && x.faults == 1 &&
              !x.finishes);
        free_result = ESP_OK;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        x.finish_ok = false;
        CHECK(!session.release(7) && owner.stage() == Stage::platform_finish && x.held &&
              x.faults == 1 && g.faulted() && x.finishes == 1);
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        x.evidence.cs_safe = false;
        CHECK(!session.release(7) && x.held && x.faults == 1 && !x.finishes);
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        x.now = UINT64_MAX;
        const auto before = starts;
        CHECK(!session.acquire(7) && owner.stage() == Stage::claimed && x.faults == 1 &&
              g.faulted() && starts == before);
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        active = &x;
        const auto before = host_starts;
        during_start = []() { active->now = 0; };
        CHECK(!session.acquire(7) && owner.stage() == Stage::spi_start && x.faults == 1 &&
              host_starts == before);
        during_start = nullptr;
    }
    {
        Platform x;
        SpiGate g;
        IdfOfflineSdBoard owner(x);
        IdfSdSession session(owner, g);
        CHECK(session.acquire(7));
        x.now = UINT64_MAX;
        const auto before = removes;
        CHECK(!session.release(7) && g.faulted() && x.faults == 1 && removes == before &&
              !x.finishes);
    }
    return meshable_test::summary("idf_offline_sd_board");
}
