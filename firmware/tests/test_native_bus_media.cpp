#include "bus/spi_gate.hpp"
#include "storage/card_layout.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_bus;
using namespace meshable::pager_storage;
class Media final : public MediaAccess, public SectorReader {
public:
    std::array<Sector512, 24> data{};
    Sector512 mbr{};
    std::uint64_t base{100};
    bool fail_read{};
    bool present{true};
    unsigned reads{}, remove_at{};
    bool acquire(std::uint64_t) noexcept override { return false; }
    bool release(std::uint64_t) noexcept override { return false; }
    bool valid(std::uint64_t lease) noexcept override { return present && lease == 1; }
    bool missing_verified(const char*) noexcept override { return false; }
    bool read_sector(std::uint64_t lba, Sector512& s) noexcept override {
        if (fail_read) return false;
        if (lba == 0 && base != 0)
            s = mbr;
        else {
            if (lba < base || lba >= base + 24) return false;
            s = data[lba - base];
        }
        if (++reads == remove_at) present = false;
        return true;
    }
};
void put(Sector512& s, unsigned off, std::uint64_t n, unsigned size) {
    for (unsigned i = 0; i < size; ++i)
        s[off + i] = static_cast<std::uint8_t>(n >> (8 * i));
}
void fixture(Media& m) {
    m.data = {};
    m.mbr = {};
    m.reads = 0;
    m.present = true;
    m.remove_at = 0;
    m.fail_read = false;
    auto& s = m.data[0];
    s[0] = 0xeb;
    s[1] = 0x76;
    s[2] = 0x90;
    const char name[] = "EXFAT   ";
    for (unsigned i = 0; i < 8; ++i)
        s[i + 3] = name[i];
    put(s, 64, m.base, 8);
    put(s, 72, 4096, 8);
    put(s, 80, 24, 4);
    put(s, 84, 16, 4);
    put(s, 88, 40, 4);
    put(s, 92, 1000, 4);
    put(s, 96, 2, 4);
    s[105] = 1;
    s[108] = 9;
    s[109] = 2;
    s[110] = 1;
    put(s, 510, 0xaa55, 2);
    for (unsigned i = 1; i <= 8; ++i)
        put(m.data[i], 508, 0xaa550000, 4);
    // Independent checksum implementation, no calls into production helper.
    std::uint32_t checksum = 0;
    for (unsigned i = 0; i < 5632; ++i) {
        if (i == 106 || i == 107 || i == 112) continue;
        checksum = (checksum & 1 ? 0x80000000u : 0) + (checksum / 2) + m.data[i / 512][i % 512];
    }
    for (unsigned i = 0; i < 512; i += 4)
        put(m.data[11], i, checksum, 4);
    for (unsigned i = 0; i < 12; ++i)
        m.data[12 + i] = m.data[i];
}
void fat_fixture(Media& m) {
    m.data = {};
    m.mbr = {};
    m.reads = 0;
    m.present = true;
    m.remove_at = 0;
    m.fail_read = false;
    auto& b = m.data[0];
    b[0] = 0xeb;
    b[2] = 0x90;
    put(b, 11, 512, 2);
    b[13] = 1;
    put(b, 14, 32, 2);
    b[16] = 2;
    b[21] = 0xf8;
    put(b, 28, m.base, 4);
    put(b, 32, 66581, 4);
    put(b, 36, 512, 4);
    put(b, 44, 2, 4);
    put(b, 48, 1, 2);
    put(b, 50, 6, 2);
    put(b, 510, 0xaa55, 2);
    // 66581 - 32 - 1024 = 65525 clusters: FAT32 threshold exactly.
    // 512 FAT sectors are too small for 65527 entries; enlarge both FATs.
    put(b, 36, 513, 4);
    put(b, 32, 66583, 4);
    m.data[6] = b;
    put(m.data[1], 0, 0x41615252, 4);
    put(m.data[1], 484, 0x61417272, 4);
    put(m.data[1], 488, 0xffffffff, 4);
    put(m.data[1], 492, 0xffffffff, 4);
    put(m.data[1], 508, 0xaa550000, 4);
    put(m.mbr, 510, 0xaa55, 2);
    m.mbr[450] = 0x0c;
    put(m.mbr, 454, m.base, 4);
    put(m.mbr, 458, 66583, 4);
}
int main() {
    SpiGate gate;
    CHECK(gate.may_suspend());
    gate.radio_pending(true);
    CHECK(!gate.may_suspend());
    CHECK(!gate.begin(SpiClient::display, 32, 512, 1, 100).id);
    auto grant = gate.begin(SpiClient::radio, 16, 512, 2, 100);
    CHECK(grant.id && gate.busy());
    CHECK(!gate.begin(SpiClient::sd, 512, 512, 3, 100).id);
    CHECK(gate.complete(grant, true, 4));
    gate.radio_pending(false);
    CHECK(gate.may_suspend());
    CHECK(!gate.begin(SpiClient::display, 513, 512, 5, 100).id);
    grant = gate.begin(SpiClient::display, 512, 512, 6, 10);
    CHECK(grant.id && gate.observe(16));
    CHECK(!gate.observe(17) && gate.busy() && gate.faulted());
    CHECK(!gate.complete(grant, true, 18) && !gate.busy());
    CHECK(!gate.begin(SpiClient::radio, 16, 512, 19, 100).id && !gate.may_suspend());
    SpiGate stale;
    grant = stale.begin(SpiClient::sd, 512, 512, 1, 100);
    CHECK(!stale.complete({grant.id + 1, SpiClient::sd}, true, 2) && stale.busy());
    SpiGate failed;
    grant = failed.begin(SpiClient::nfc, 4, 512, 4, 100);
    CHECK(!failed.complete(grant, false, 5) && failed.busy());
    SpiGate clock;
    CHECK(!clock.begin(SpiClient::radio, 0, 512, 5, 10).id);
    CHECK(!clock.observe(4) && clock.faulted());
    // UINT64_MAX denotes unknown time, not a deadline or successful release.
    {
        SpiGate g;
        CHECK(!g.begin(SpiClient::sd, 1, 1, UINT64_MAX, 1).id && g.faulted() && !g.may_suspend());
    }
    {
        SpiGate g;
        CHECK(!g.begin(SpiClient::display, 1, 1, UINT64_MAX - 5, 5).id && !g.busy());
        const auto t = g.begin(SpiClient::display, 1, 1, UINT64_MAX - 5, 4);
        CHECK(t.id);
        CHECK(!g.complete(t, true, UINT64_MAX) && g.faulted() && !g.busy());
    }
    {
        SpiGate g;
        auto t = g.begin(SpiClient::radio, 1, 1, 1, 10);
        CHECK(t.id);
        CHECK(!g.observe(UINT64_MAX) && g.busy() && !g.complete(t, true, 2) && !g.busy() &&
              g.faulted());
    }
    Media media;
    const VolumeExtent extent{100, 4096, 5000};
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unknown);
    fixture(media);
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::boot_regions_valid &&
          media.reads == 24);
    fixture(media);
    media.data[12][106] = 2;
    media.data[12][112] = 99;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::boot_regions_valid);
    fixture(media);
    media.data[11][0] ^= 1;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unknown);
    fixture(media);
    media.data[23][511] ^= 1;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unknown);
    fixture(media);
    media.data[12][100] ^= 1;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unknown);
    fixture(media);
    media.data[0][109] = 255;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unknown);
    fixture(media);
    CHECK(inspect_exfat(media, media, 1, {100, 4096, 4000}) == ExfatResult::unknown &&
          media.reads == 0);
    fixture(media);
    media.remove_at = 15;
    CHECK(inspect_exfat(media, media, 1, extent) == ExfatResult::unavailable);
    fixture(media);
    CHECK(inspect_exfat(media, media, 2, extent) == ExfatResult::unavailable && media.reads == 0);
    fixture(media);
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unknown);
    auto single = [&]() {
        fixture(media);
        put(media.mbr, 510, 0xaa55, 2);
        media.mbr[450] = 7;
        put(media.mbr, 454, 100, 4);
        put(media.mbr, 458, 4096, 4);
    };
    single();
    auto layout = inspect_card_layout(media, media, 1, 5000);
    CHECK(layout.result == LayoutResult::exfat_candidate && layout.extent.start == 100 &&
          media.reads == 25);
    single();
    media.mbr[450] = 0xee;
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::other_layout &&
          media.reads == 1);
    single();
    media.mbr[466] = 0x0c;
    put(media.mbr, 470, 4300, 4);
    put(media.mbr, 474, 100, 4);
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::other_layout);
    single();
    put(media.mbr, 458, 5000, 4);
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unknown);
    single();
    media.data[11][0] ^= 1;
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unknown);
    single();
    media.remove_at = 1;
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unavailable);
    single();
    media.remove_at = 10;
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unavailable);
    single();
    media.fail_read = true;
    CHECK(inspect_card_layout(media, media, 1, 5000).result == LayoutResult::unavailable);
    media.base = 0;
    fixture(media);
    layout = inspect_card_layout(media, media, 1, 4096);
    CHECK(layout.result == LayoutResult::exfat_candidate && layout.extent.start == 0);
    media.base = 100;
    fat_fixture(media);
    auto fat = [&]() { return inspect_card_layout(media, media, 1, 70000); };
    layout = fat();
    CHECK(layout.result == LayoutResult::fat32_candidate && layout.extent.start == 100 &&
          media.reads == 4);
    fat_fixture(media);
    media.mbr[450] = 0x0b;
    CHECK(fat().result == LayoutResult::fat32_candidate);
    fat_fixture(media);
    put(media.data[0], 32, 66582, 4);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown);  // FAT16 threshold
    fat_fixture(media);
    put(media.data[0], 36, 511, 4);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown);  // FAT too small
    fat_fixture(media);
    put(media.data[0], 50, 32, 2);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown && media.reads == 2);
    fat_fixture(media);
    media.data[6][44] ^= 1;
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    media.data[1][484] ^= 1;
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    put(media.data[1], 488, 65526, 4);
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    put(media.data[1], 492, 1, 4);
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    put(media.data[0], 44, 65527, 4);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    put(media.data[0], 28, 0, 4);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown);
    fat_fixture(media);
    put(media.data[0], 32, 70000, 4);
    media.data[6] = media.data[0];
    CHECK(fat().result == LayoutResult::unknown);
    for (unsigned i = 1; i <= 4; ++i) {
        fat_fixture(media);
        media.remove_at = i;
        CHECK(fat().result == LayoutResult::unavailable);
    }
    fat_fixture(media);
    media.fail_read = true;
    CHECK(fat().result == LayoutResult::unavailable);
    media.base = 0;
    fat_fixture(media);
    layout = fat();
    CHECK(layout.result == LayoutResult::fat32_candidate && layout.extent.start == 0 &&
          media.reads == 3);
    fat_fixture(media);
    media.data[0][13] = 3;
    CHECK(fat().result == LayoutResult::unknown && media.reads == 1);
    return meshable_test::summary("native_bus_media");
}
