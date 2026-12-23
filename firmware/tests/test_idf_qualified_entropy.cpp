#include "idf_qualified_entropy.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_crypto;
class Owner final : public IdfEntropyAuthority {
public:
    bool enabled{true}, held{}, release_ok{true};
    std::uint64_t epoch{1};
    unsigned acquires{}, releases{}, faults{};
    bool acquire(std::uint64_t& e) noexcept override {
        ++acquires;
        if (!enabled || held) return false;
        held = true;
        e = epoch;
        return true;
    }
    bool qualified(std::uint64_t e) const noexcept override {
        return held && enabled && e == epoch;
    }
    bool release_checked(std::uint64_t e) noexcept override {
        ++releases;
        if (!qualified(e) || !release_ok) return false;
        held = false;
        return true;
    }
    void latch_uncertain() noexcept override {
        ++faults;
        enabled = false;
    }
};
static Owner* change{};
static void drift() {
    ++change->epoch;
}
int main() {
    std::array<std::uint8_t, 44> out{};
    out.fill(0xA5);
    const auto sentinel = out;
    {
        IdfQualifiedEntropy source;
        RecordEntropy entropy(source);
        CHECK(!entropy.fill(out.data(), out.size()) && out == sentinel &&
              sdk_random_stub::calls == 0);
    }
    {
        Owner owner;
        owner.enabled = false;
        IdfQualifiedEntropy source(owner);
        RecordEntropy entropy(source);
        CHECK(!entropy.fill(out.data(), out.size()) && out == sentinel &&
              sdk_random_stub::calls == 0 && !source.retired());
    }
    {
        Owner owner;
        owner.epoch = 0;
        IdfQualifiedEntropy source(owner);
        RecordEntropy entropy(source);
        CHECK(!entropy.fill(out.data(), out.size()) && out == sentinel &&
              sdk_random_stub::calls == 0 && source.retired() && owner.faults == 1);
    }
    {
        Owner owner;
        IdfQualifiedEntropy source(owner);
        RecordEntropy entropy(source);
        CHECK(entropy.fill(out.data(), out.size()) && out[0] == 1 && owner.releases == 1 &&
              !owner.held);
        sdk_random_stub::byte = 2;
        CHECK(entropy.fill(out.data(), out.size()) && out[0] == 2 && owner.releases == 2);
        const auto before = out;
        CHECK(!entropy.fill(out.data(), out.size()) && out == before && entropy.retired() &&
              owner.releases == 3);
    }
    {
        Owner owner;
        IdfQualifiedEntropy source(owner);
        RecordEntropy entropy(source);
        out = sentinel;
        change = &owner;
        sdk_random_stub::during_read = drift;
        const auto calls = sdk_random_stub::calls;
        CHECK(!entropy.fill(out.data(), out.size()) && out == sentinel && source.retired() &&
              entropy.retired() && owner.faults == 1 && owner.releases == 0 &&
              sdk_random_stub::calls == calls + 1);
        CHECK(!entropy.fill(out.data(), out.size()) && sdk_random_stub::calls == calls + 1);
        sdk_random_stub::during_read = nullptr;
    }
    {
        Owner owner;
        owner.release_ok = false;
        IdfQualifiedEntropy source(owner);
        RecordEntropy entropy(source);
        out = sentinel;
        CHECK(!entropy.fill(out.data(), out.size()) && out == sentinel && source.retired() &&
              entropy.retired() && owner.faults == 1 && owner.releases == 1);
    }
    {
        Owner owner;
        {
            IdfQualifiedEntropy source(owner);
            CHECK(source.acquire_qualified());
        }
        CHECK(owner.faults == 1 && owner.releases == 0);
    }
    return meshable_test::summary("idf_qualified_entropy");
}
