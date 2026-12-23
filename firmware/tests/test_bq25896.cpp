// BQ25896 charger status decoding and telemetry (v0.1.242). Every pair of
// status (REG0B) and fault (REG0C) bytes is decoded and compared with a
// reference written separately from the TI SLUSC76C register tables; every
// label is checked; the three-step telemetry read is driven through each
// failure. The header never writes the charger: a write here fails the test.
#include "check.hpp"
#include "power/bq25896.hpp"
#include <set>
#include <string>

using namespace meshable::pager_power;

namespace {
// Reference decode, field by field from the datasheet tables.
struct Ref {
    int vbus, chrg, pg, wd, boost, chrg_fault, bat, ntc;
};
Ref reference(std::uint8_t s, std::uint8_t f) {
    return {s >> 5,       (s >> 3) & 3, (s >> 2) & 1, f >> 7,
            (f >> 6) & 1, (f >> 4) & 3, (f >> 3) & 1, f & 7};
}
Input input_of(int vbus) {
    // 000 none, 001 USB host SDP, 010 adapter, 111 OTG; 011-110 other sources.
    return vbus == 0   ? Input::none
           : vbus == 1 ? Input::usb_host
           : vbus == 2 ? Input::adapter
           : vbus == 7 ? Input::otg
                       : Input::other;
}
Thermistor ntc_of(int ntc) {
    // Buck mode: 000 normal, 010 warm, 011 cool, 101 cold, 110 hot.
    switch (ntc) {
        case 0:
            return Thermistor::normal;
        case 2:
            return Thermistor::warm;
        case 3:
            return Thermistor::cool;
        case 5:
            return Thermistor::cold;
        case 6:
            return Thermistor::hot;
        default:
            return Thermistor::other;
    }
}

struct Io final : RegisterIo {
    std::uint8_t identity{0x02}, status{}, fault{};
    int fail_at{-1}, reads{}, writes{};
    std::string order;
    bool read(std::uint8_t reg, std::uint8_t& v) noexcept override {
        if (reads++ == fail_at) return false;
        order += std::to_string(reg) + ",";
        v = reg == identity_register ? identity
            : reg == status_register ? status
            : reg == fault_register  ? fault
                                     : 0xEE;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override {
        ++writes;
        return false;
    }
};
}  // namespace

int main() {
    unsigned mismatches = 0;
    for (unsigned s = 0; s < 256; ++s)
        for (unsigned f = 0; f < 256; ++f) {
            const auto got =
                decode_status(static_cast<std::uint8_t>(s), static_cast<std::uint8_t>(f));
            const auto r = reference(static_cast<std::uint8_t>(s), static_cast<std::uint8_t>(f));
            const auto ntc = ntc_of(r.ntc);
            const bool ok = got.input == input_of(r.vbus) &&
                            static_cast<int>(got.phase) == r.chrg &&
                            got.power_good == (r.pg != 0) && got.watchdog_fault == (r.wd != 0) &&
                            got.boost_fault == (r.boost != 0) &&
                            static_cast<int>(got.charge_fault) == r.chrg_fault &&
                            got.battery_overvoltage == (r.bat != 0) && got.thermistor == ntc;
            // Derived facts.
            const bool ext = r.vbus != 0 && r.vbus != 7;
            const bool charging = r.chrg == 1 || r.chrg == 2;
            const bool faulted = r.boost || r.bat || r.chrg_fault || ntc == Thermistor::cold ||
                                 ntc == Thermistor::hot || ntc == Thermistor::other;
            if (!ok || got.external_power() != ext || got.charging() != charging ||
                got.charge_complete() != (r.chrg == 3) || got.faulted() != faulted)
                ++mismatches;
        }
    CHECK(mismatches == 0);
    // A watchdog fault alone, or a warm or cool battery, is not a charger fault.
    CHECK(!decode_status(0x00, 0x80).faulted() && !decode_status(0, 2).faulted() &&
          !decode_status(0, 3).faulted());

    // Labels: every value has its own short text.
    std::set<std::string> inputs, phases, faults, ntcs;
    for (int i = 0; i <= static_cast<int>(Input::other); ++i)
        inputs.insert(label(static_cast<Input>(i)));
    for (int i = 0; i <= static_cast<int>(Phase::done); ++i)
        phases.insert(label(static_cast<Phase>(i)));
    for (int i = 0; i <= static_cast<int>(ChargeFault::safety_timer); ++i)
        faults.insert(label(static_cast<ChargeFault>(i)));
    for (int i = 0; i <= static_cast<int>(Thermistor::other); ++i)
        ntcs.insert(label(static_cast<Thermistor>(i)));
    CHECK(inputs.size() == 5 && phases.size() == 4 && faults.size() == 4 && ntcs.size() == 6);
    CHECK(std::string(label(Phase::fast_charge)) == "charging" &&
          std::string(label(Input::otg)) == "OTG output");
    for (const auto& set : {inputs, phases, faults, ntcs})
        for (const auto& text : set)
            CHECK(!text.empty() && text.size() <= 20);

    {
        // Telemetry: identity, then status, then fault, one read per step.
        Io io;
        io.status = 0x54;  // adapter (010), fast charge (10), power good
        io.fault = 0x00;
        Telemetry t;
        CHECK(!t.step(io) && !t.result());
        CHECK(!t.step(io));
        CHECK(t.step(io) && t.result() && t.result()->error == TelemetryError::none);
        const auto& st = *t.result()->status;
        CHECK(st.input == Input::adapter && st.charging() && st.power_good && !st.faulted());
        CHECK(io.order == "20,11,12,");
        CHECK(t.step(io) && io.reads == 3);  // finished: no more reads
        t.reset();
        CHECK(!t.result() && !t.step(io) && io.reads == 4);
        CHECK(io.writes == 0);
    }
    for (int at = 0; at < 3; ++at) {
        // A failed read at any step ends the reading with an I/O error.
        Io io;
        io.fail_at = at;
        Telemetry t;
        bool done = false;
        for (int i = 0; i < 3 && !done; ++i)
            done = t.step(io);
        CHECK(done && t.result()->error == TelemetryError::io && !t.result()->status);
    }
    for (const std::uint8_t id : {0x00, 0x06, 0x82, 0x0A, 0x22}) {
        // Another part number, revision or a reset in progress: no status read.
        Io io;
        io.identity = id;
        Telemetry t;
        if (expected_identity(id)) continue;
        CHECK(t.step(io) && t.result()->error == TelemetryError::unexpected_identity);
        CHECK(io.reads == 1);
    }
    {
        Io io;
        io.identity = 0x46;  // documented ID with other ignored bits set
        Telemetry t;
        while (!t.step(io)) {
        }
        CHECK(expected_identity(0x46) && t.result()->error == TelemetryError::none);
    }
    return meshable_test::summary("bq25896");
}
