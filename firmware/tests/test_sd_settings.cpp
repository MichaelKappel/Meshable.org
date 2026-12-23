#include "arduino_stub/MediaAccessStub.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/storage/arduino_sd.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_app;
using namespace meshable::pager_storage;
class Slots final : public SlotIo {
public:
    Record data[2]{};
    SlotState states[2]{SlotState::missing, SlotState::missing};
    unsigned writes{}, uncertainties{};
    bool torn{}, fail{}, lose_peer{}, change_peer{}, unknown_peer{};
    void commit_uncertain() noexcept override { ++uncertainties; }
    SlotState read(unsigned i, Record& r) noexcept override {
        if (states[i] == SlotState::ok) r = data[i];
        return states[i];
    }
    bool replace(unsigned i, const Record& r) noexcept override {
        ++writes;
        if (fail) return false;
        data[i] = r;
        states[i] = SlotState::ok;
        if (lose_peer) states[1 - i] = SlotState::missing;
        if (unknown_peer) states[1 - i] = static_cast<SlotState>(99);
        if (change_peer) {
            data[1 - i] = encode(encode_settings(PreferencesState{25, 80, false, true, true}),
                                 word(data[1 - i], 16));
        }
        if (torn) {
            data[i][0] ^= 1;
            return false;
        }
        return true;
    }
};
int main() {
    PreferencesState initial{}, changed{25, 80, false, true, true}, out{};
    const auto a = encode_settings(initial), b = encode_settings(changed);
    CHECK(decode_settings(b, out) && out == changed);
    for (unsigned bit = 0; bit < 128; ++bit) {
        auto bad = b;
        bad[bit / 8] ^= 1u << (bit % 8);
        out = initial;
        CHECK(!decode_settings(bad, out) && out == initial);
    }
    Slots slots;
    SdSettings card(slots);
    DeviceSettings ui;
    CHECK(!ui.load(card) && ui.status() == SettingsStatus::missing);
    CHECK(!ui.service_save(card));
    ui.request_save();
    CHECK(ui.service_save(card) && slots.writes == 1);
    CHECK(ui.replace(changed) && ui.changes_pending());
    ui.request_save();
    CHECK(ui.service_save(card) && slots.writes == 2 && !ui.changes_pending());
    DeviceSettings reboot;
    CHECK(reboot.load(card) && reboot.value() == changed);
    reboot.request_save();
    CHECK(reboot.service_save(card) && slots.writes == 2);

    // Unknown port states are uncertainty, not evidence of an invalid record.
    {
        Slots unknown;
        SdSettings journal(unknown);
        SettingsBlob live{};
        CHECK(journal.read(live) == StorageRead::missing && journal.write(a) && journal.write(b));
        for (unsigned slot = 0; slot < 2; ++slot) {
            for (int raw : {-1, 4, 99, 2147483647}) {
                live = a;
                unknown.states[slot] = static_cast<SlotState>(raw);
                CHECK(journal.read(live) == StorageRead::unavailable && live == a);
                CHECK(!journal.write(b) && unknown.writes == 2 && unknown.uncertainties == 0);
                unknown.states[slot] = SlotState::ok;
                CHECK(!journal.write(b) && unknown.writes == 2);
                CHECK(journal.read(live) == StorageRead::ok && journal.write(b) &&
                      unknown.writes == 2);
            }
        }
        // An unknown peer after dispatch makes the commit uncertain.
        unknown.unknown_peer = true;
        CHECK(!journal.write(a) && unknown.writes == 3 && unknown.uncertainties == 1);
        CHECK(!journal.write(a) && unknown.writes == 3);
    }
    // Interrupted save to older slot preserves previous generation.
    slots.torn = true;
    CHECK(ui.replace(initial));
    ui.request_save();
    CHECK(!ui.service_save(card) && ui.status() == SettingsStatus::failed && ui.changes_pending());
    ui.storage_unavailable();
    CHECK(ui.status() == SettingsStatus::unavailable && ui.changes_pending() &&
          ui.value() == initial);
    slots.torn = false;
    DeviceSettings recovery;
    CHECK(recovery.load(card) && recovery.value() == changed &&
          recovery.status() == SettingsStatus::recovered);
    auto count = slots.writes;
    recovery.request_save();
    CHECK(!recovery.service_save(card) && slots.writes == count);
    slots.states[0] = SlotState::unavailable;
    CHECK(!recovery.load(card) && recovery.value() == changed &&
          recovery.status() == SettingsStatus::unavailable);
    slots.states[0] = SlotState::ok;
    slots.data[0] = encode(a, 2);
    CHECK(!recovery.load(card) && recovery.status() == SettingsStatus::invalid);
    CHECK(!card.write(a));
    slots.data[0] = encode(a, UINT32_MAX);
    CHECK(!card.write(b));
    // Card swap must not report a cached save as success.
    SettingsBlob out_blob{};
    Slots second;
    SdSettings other(second);
    reboot.request_save();
    CHECK(!reboot.service_save(other) && second.writes == 0);
    CHECK(!reboot.load(other) && reboot.status() == SettingsStatus::missing);
    reboot.request_save();
    CHECK(reboot.service_save(other) && second.writes == 1);
    // Same mounted session but externally advanced record: stale preferences cannot overwrite it.
    second.data[1] = encode(a, 2);
    second.states[1] = SlotState::ok;
    CHECK(!other.write(b) && second.writes == 1);
    CHECK(other.read(out_blob) == StorageRead::ok && out_blob == a);
    Slots old;
    SdSettings old_disk(old);
    CHECK(old_disk.read(out_blob) == StorageRead::missing && old_disk.write(a) &&
          old_disk.write(b));
    old.states[0] = SlotState::missing;
    CHECK(!old_disk.write(b) && old.writes == 2 && old.uncertainties == 0);
    old.states[0] = SlotState::ok;
    CHECK(!old_disk.write(b) && old.writes == 2);
    CHECK(old_disk.read(out_blob) == StorageRead::ok);
    old.lose_peer = true;
    CHECK(!old_disk.write(a) && old.writes == 3 && old.uncertainties == 1);
    CHECK(!old_disk.write(a) && old.writes == 3);
    Slots changed_peer;
    SdSettings changed_disk(changed_peer);
    CHECK(changed_disk.read(out_blob) == StorageRead::missing && changed_disk.write(a));
    changed_peer.change_peer = true;
    CHECK(!changed_disk.write(b) && changed_peer.uncertainties == 1);
    fs::FS fs;
    FakeMediaAccess owner(fs);
    ArduinoSdSlots port(fs, owner, 1);
    SdSettings sdk(port);
    SettingsBlob blob{};
    CHECK(sdk.read(blob) == StorageRead::unavailable && fs.opens == 0);
    owner.current = 1;
    CHECK(sdk.read(blob) == StorageRead::missing);
    CHECK(sdk.write(a) && sdk.write(b));
    CHECK(sdk.read(blob) == StorageRead::ok && blob == b);
    owner.busy = true;
    auto opens = fs.opens;
    CHECK(!sdk.write(a) && fs.opens == opens);
    owner.busy = false;
    CHECK(!sdk.write(a) && fs.opens == opens + 2);  // scan only; no replacement
    CHECK(sdk.read(blob) == StorageRead::ok && blob == b);
    fs.failed = true;
    CHECK(sdk.read(blob) == StorageRead::unavailable);
    fs.failed = false;
    owner.lose_on_release = true;
    CHECK(sdk.read(blob) == StorageRead::unavailable && blob == b);
    owner.lose_on_release = false;
    opens = fs.opens;
    CHECK(!sdk.write(a) && fs.opens == opens);
    CHECK(owner.acquisitions == owner.releases);
    port.detach();
    CHECK(!sdk.write(a));
    // A single owner lease covers both scans, write and readback. No unleased slot I/O.
    fs::FS fs2;
    FakeMediaAccess owner2(fs2);
    owner2.current = 7;
    ArduinoSdSlots port2(fs2, owner2, 7);
    SdSettings journal(port2);
    Record direct{};
    CHECK(port2.read(0, direct) == SlotState::unavailable && fs2.opens == 0);
    CHECK(journal.read(blob) == StorageRead::missing && owner2.acquisitions == 1 &&
          owner2.releases == 1);
    opens = fs2.opens;
    CHECK(journal.write(a) && owner2.acquisitions == 2 && owner2.releases == 2 &&
          fs2.opens == opens + 6);
    CHECK(journal.write(b) && owner2.acquisitions == 3 && owner2.releases == 3);
    // Lose identity after two slot reads and before destructive open.
    const auto before = fs2.files;
    owner2.lose_on_check = owner2.checks + 5;
    opens = fs2.opens;
    CHECK(!journal.write(a) && fs2.files == before && fs2.opens == opens + 2);
    CHECK(owner2.acquisitions == owner2.releases && !journal.write(a));
    fs::FS fs3;
    FakeMediaAccess owner3(fs3);
    owner3.current = 9;
    ArduinoSdSlots port3(fs3, owner3, 9);
    SdSettings uncertain(port3);
    CHECK(uncertain.read(blob) == StorageRead::missing);
    owner3.lose_on_release = true;
    CHECK(!uncertain.write(a) && fs3.files.size() == 1);  // outcome uncertain, not rolled back
    CHECK(!uncertain.write(b));
    std::cout << "SD settings journal and preference codec passed\n";
    return meshable_test::summary("sd_settings");
}
