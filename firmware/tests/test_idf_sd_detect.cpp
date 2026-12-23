#include "../native-idf/main/idf_sd_detect.hpp"
#include "prepared_i2c_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using meshable::native_sd::IdfSdDetect;
using A = IdfSdDetect::ActiveLevel;
using P = IdfSdDetect::Presence;
int main() {
    IdfSdDetect detached;
    CHECK(detached.sample() == P::unknown);
    FakeI2cDevice dev;
    dev.registers[7] = 4;
    FakePreparedI2c owner;
    owner.handles[0] = &dev;
    IdfSdDetect unspecified(owner, &dev, A::unknown);
    CHECK(unspecified.sample() == P::unknown && !dev.calls);
    IdfSdDetect invalid_level(owner, &dev, static_cast<A>(99));
    CHECK(invalid_level.sample() == P::unknown && !dev.calls);
    IdfSdDetect low(owner, &dev, A::low);
    CHECK(low.sample() == P::present && dev.calls == 5);
    dev.registers[1] = 4;
    CHECK(low.sample() == P::absent);
    dev.registers[5] = 4;
    CHECK(low.sample() == P::present);  // undo hardware inversion
    IdfSdDetect high(owner, &dev, A::high);
    CHECK(high.sample() == P::absent);
    dev.registers[7] = 0;
    CHECK(low.sample() == P::unknown && low.faulted());
    dev.registers[7] = 4;
    const auto n = dev.calls;
    CHECK(low.sample() == P::unknown && dev.calls == n);
    FakeI2cDevice unstable;
    unstable.registers[7] = 4;
    unstable.change_at = 4;
    unstable.change_reg = 7;
    unstable.change_value = 0;
    FakePreparedI2c other;
    other.handles[0] = &unstable;
    IdfSdDetect changed(other, &unstable, A::low);
    CHECK(changed.sample() == P::unknown && changed.faulted());
    for (unsigned i = 1; i <= 5; ++i) {
        {
            FakeI2cDevice fail;
            fail.registers[7] = 4;
            fail.fail_at = i;
            FakePreparedI2c o;
            o.handles[0] = &fail;
            IdfSdDetect d(o, &fail, A::low);
            CHECK(d.sample() == P::unknown && d.faulted() && fail.calls == i && o.losses == 1);
        }
        {
            FakeI2cDevice fail;
            fail.registers[7] = 4;
            FakePreparedI2c o;
            o.handles[0] = &fail;
            o.change_at = i;
            IdfSdDetect d(o, &fail, A::low);
            CHECK(d.sample() == P::unknown && d.faulted() && fail.calls == i && o.losses == 1);
            o.change_at = 0;
            o.latched = false;
            CHECK(d.sample() == P::unknown && fail.calls == i);
        }
        {
            FakeI2cDevice fail;
            fail.registers[7] = 4;
            FakePreparedI2c o;
            o.handles[0] = &fail;
            IdfSdDetect d(o, &fail, A::low);
            CHECK(d.sample_checked([&]() noexcept { return fail.calls < i; }) == P::unknown &&
                  d.faulted() && fail.calls == i && !o.losses);
        }
    }
    {
        FakeI2cDevice fail;
        FakePreparedI2c o;
        IdfSdDetect d(o, &fail, A::low);
        CHECK(d.sample() == P::unknown && d.faulted() && !fail.calls);
    }
    {
        FakeI2cDevice fail;
        FakePreparedI2c o;
        o.handles[0] = &fail;
        o.epoch = 0;
        IdfSdDetect d(o, &fail, A::low);
        CHECK(d.sample() == P::unknown && d.faulted() && !fail.calls);
    }
    {
        FakeI2cDevice fail;
        fail.registers[7] = 4;
        FakePreparedI2c o;
        o.handles[0] = &fail;
        IdfSdDetect d(o, &fail, A::low);
        CHECK(d.sample() == P::present);
        ++o.epoch;
        CHECK(d.sample() == P::unknown && d.faulted() && fail.calls == 5 && o.losses == 1);
    }
    // Cooperative capture shares the synchronous validation contract but
    // permits at most one SDK read per dispatcher step and no early publication.
    {
        FakeI2cDevice d;
        d.registers[7] = 4;
        FakePreparedI2c o;
        o.handles[0] = &d;
        IdfSdDetect s(o, &d, A::low);
        auto current = []() noexcept { return true; };
        CHECK(s.begin_checked(current) && s.capturing() && !d.calls);
        for (unsigned i = 1; i < 5; ++i) {
            CHECK(!s.step_checked(current) && d.calls == i && s.capturing());
        }
        CHECK(s.step_checked(current) == P::present && d.calls == 5 && !s.capturing());
        CHECK(s.sample() == P::present && d.calls == 10);
    }
    for (unsigned cut = 0; cut < 5; ++cut) {
        FakeI2cDevice d;
        d.registers[7] = 4;
        FakePreparedI2c o;
        o.handles[0] = &d;
        IdfSdDetect s(o, &d, A::low);
        bool authorized = true;
        auto current = [&]() noexcept { return authorized; };
        CHECK(s.begin_checked(current));
        for (unsigned i = 0; i < cut; ++i) {
            CHECK(!s.step_checked(current));
        }
        authorized = false;
        CHECK(s.step_checked(current) == P::unknown && s.faulted() && !s.capturing() &&
              d.calls == cut);
        authorized = true;
        CHECK(!s.begin_checked(current) && s.sample() == P::unknown && d.calls == cut);
    }
    {
        FakeI2cDevice d;
        d.registers[7] = 4;
        FakePreparedI2c o;
        o.handles[0] = &d;
        IdfSdDetect s(o, &d, A::low);
        auto current = []() noexcept { return true; };
        CHECK(s.begin_checked(current) && !s.step_checked(current));
        CHECK(s.sample() == P::unknown && s.faulted() && d.calls == 1);
    }
    return meshable_test::summary("idf_sd_detect");
}
