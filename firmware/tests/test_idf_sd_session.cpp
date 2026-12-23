#include "../native-idf/main/idf_sd_session.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_sd;
using namespace meshable::pager_storage;
using namespace meshable::pager_bus;
struct Board : OfflineSdBoard {
    bool allowed{true}, held{}, release_ok{true};
    unsigned reserves{}, releases{}, faults{}, observations{};
    std::uint64_t generation{7};
    bool reserve(std::uint64_t g) noexcept override {
        ++reserves;
        if (!allowed || held || g != generation) return false;
        held = true;
        return true;
    }
    bool exclusive(std::uint64_t g) noexcept override {
        ++observations;
        return held && allowed && g == generation;
    }
    std::uint64_t monotonic_us() noexcept override { return 1; }
    bool relinquish(std::uint64_t) noexcept override {
        ++releases;
        if (!release_ok) return false;
        held = false;
        return true;
    }
    void recovery_required() noexcept override { ++faults; }
};
static Board* active;
int main() {
    using S = IdfSdSession::State;
    using Stage = IdfSdSession::Stage;
    using namespace sdk_sd_stub;
    IdfSdSession detached;
    CHECK(!detached.acquire(7) && !attaches);
    SpiGate gate;
    Board board;
    IdfSdSession s(board, gate);
    gate.radio_pending(true);
    CHECK(!s.acquire(7) && !board.reserves && !attaches);
    gate.radio_pending(false);
    board.allowed = false;
    CHECK(!s.acquire(7) && !attaches);
    board.allowed = true;
    CHECK(s.acquire(7) && s.state() == S::held && attaches == 1 && inits == 1);
    CHECK(!gate.may_suspend() && !gate.begin(SpiClient::display, 8, 8, 1, 10).id &&
          !gate.begin(SpiClient::sd, 8, 8, 1, 10).id);
    CHECK(config.host_id == 2 && config.gpio_cs == 21 && config.gpio_cd == -1 &&
          config.gpio_wp == -1 && config.gpio_int == -1);
    CHECK(host.slot == 17 && host.max_freq_khz == 10000 && host.command_timeout_ms == 500 &&
          host.unaligned_multi_block_rw_max_chunk_size == 1);
    CHECK(!s.acquire(7) && !s.valid(8) && !s.missing_verified("test"));
    CHECK(s.inspect(7).result == LayoutResult::unknown && board.observations > 3 && cid_reads > 3);
    CHECK(s.release(7) && s.state() == S::closed && removes == 1 && board.releases == 1 &&
          !board.held && !s.acquire(7) && gate.may_suspend());
    Board swapped;
    SpiGate gate_swapped;
    IdfSdSession a(swapped, gate_swapped);
    CHECK(a.acquire(7));
    wire_cid[0] = 9;
    CHECK(a.inspect(7).result == LayoutResult::unavailable && a.state() == S::fault &&
          swapped.faults == 1 && swapped.held);
    CHECK(!a.release(7) && removes == 1 && swapped.releases == 0 && swapped.faults == 1);
    wire_cid[0] = 1;
    Board interrupted;
    SpiGate gate_interrupted;
    active = &interrupted;
    IdfSdSession b(interrupted, gate_interrupted);
    during_init = []() { active->allowed = false; };
    CHECK(!b.acquire(7) && b.state() == S::fault && b.stage() == Stage::card_init &&
          interrupted.held && interrupted.faults == 1 && removes == 1);
    during_init = nullptr;
    Board bad;
    SpiGate gate_bad;
    IdfSdSession c(bad, gate_bad);
    next_card.csd.capacity = -1;
    CHECK(!c.acquire(7) && c.state() == S::fault && bad.faults == 1);
    next_card.csd.capacity = 100;
    Board failed;
    SpiGate gate_failed;
    IdfSdSession d(failed, gate_failed);
    attach_result = ESP_ERR_TIMEOUT;
    CHECK(!d.acquire(7) && d.state() == S::fault && d.stage() == Stage::attach && failed.held);
    attach_result = ESP_OK;
    Board wrong;
    SpiGate gate_wrong;
    IdfSdSession e(wrong, gate_wrong);
    next_card.is_sdio = true;
    CHECK(!e.acquire(7) && wrong.faults == 1);
    next_card.is_sdio = false;
    Board late;
    SpiGate gate_late;
    IdfSdSession f(late, gate_late);
    CHECK(f.acquire(7));
    late.release_ok = false;
    CHECK(!f.release(7) && f.state() == S::fault && f.stage() == Stage::board_release &&
          late.faults == 1);
    Board mismatch;
    SpiGate gate_mismatch;
    IdfSdSession m(mismatch, gate_mismatch);
    wire_cid[0] = 9;
    CHECK(!m.acquire(7) && mismatch.faults == 1);
    wire_cid[0] = 1;
    Board idle;
    SpiGate gate_idle;
    IdfSdSession i(idle, gate_idle);
    cid_r1 = 1;
    CHECK(!i.acquire(7) && idle.faults == 1);
    cid_r1 = 0;
    Board gone;
    SpiGate gate_gone;
    active = &gone;
    IdfSdSession j(gone, gate_gone);
    during_cid = []() { active->generation = 8; };
    CHECK(!j.acquire(7) && gone.faults == 1);
    during_cid = nullptr;
    Board abandoned;
    SpiGate gate_abandoned;
    {
        IdfSdSession k(abandoned, gate_abandoned);
        CHECK(k.acquire(7));
    }
    CHECK(abandoned.faults == 1 && abandoned.held);
    Board io;
    SpiGate gate_io;
    IdfSdSession g(io, gate_io);
    next_card.result = ESP_ERR_TIMEOUT;
    CHECK(g.acquire(7));
    CHECK(g.inspect(7).result == LayoutResult::unavailable && g.state() == S::fault &&
          g.stage() == Stage::inspect && gate_io.faulted() && io.faults == 1);
    next_card.result = ESP_OK;
    next_card.csd.capacity = 70000;
    next_card.fill_sector = [](std::size_t lba, void* dst) {
        auto* data = static_cast<std::uint8_t*>(dst);
        for (unsigned k = 0; k < 512; ++k)
            data[k] = 0;
        auto put = [&](unsigned off, std::uint32_t value, unsigned len) {
            for (unsigned k = 0; k < len; ++k)
                data[off + k] = static_cast<std::uint8_t>(value >> (8 * k));
        };
        if (lba == 0 || lba == 6) {
            data[0] = 0xeb;
            data[2] = 0x90;
            put(11, 512, 2);
            data[13] = 1;
            put(14, 32, 2);
            data[16] = 2;
            put(32, 66583, 4);
            put(36, 513, 4);
            put(44, 2, 4);
            put(48, 1, 2);
            put(50, 6, 2);
            put(510, 0xaa55, 2);
        }
        if (lba == 1) {
            put(0, 0x41615252, 4);
            put(484, 0x61417272, 4);
            put(488, 0xffffffff, 4);
            put(492, 0xffffffff, 4);
            put(508, 0xaa550000, 4);
        }
    };
    Board fat;
    SpiGate gate_fat;
    IdfSdSession v(fat, gate_fat);
    CHECK(v.acquire(7));
    CHECK(v.inspect(7).result == LayoutResult::fat32_candidate && v.state() == S::held &&
          v.stage() == Stage::held);
    CHECK(v.release(7) && v.state() == S::closed && !fat.faults && gate_fat.may_suspend());
    return meshable_test::summary("idf_sd_session");
}
