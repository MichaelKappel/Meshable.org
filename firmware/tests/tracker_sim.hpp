#pragma once
// A whole tracker (v0.1.264) beside whole Pagers in the same air: everything of
// it but the chips. Its flash forgets nothing at a restart, wears bits one way
// only, as real flash does, and can be cut off in the middle of a write.
#include "maps_sim.hpp"
#include "meshable/tracker/button.hpp"
#include "meshable/tracker/drive.hpp"
#include "meshable/tracker/records.hpp"
#include "meshable/tracker/tracker.hpp"
#include "walker.hpp"

namespace sim {
namespace tk = meshable::tracker;

struct TestFlash final : tk::Pages {
    std::vector<std::uint8_t> bytes;
    unsigned erased{}, wrong{};
    long cut_after{-1};  // bytes until the power goes
    explicit TestFlash(std::size_t pages) : bytes(pages * page, 0xff) {}
    const std::uint8_t* data() const noexcept override { return bytes.data(); }
    std::size_t count() const noexcept override { return bytes.size() / page; }
    bool erase(std::size_t i) noexcept override {
        if (cut_after == 0) return false;
        ++erased;
        std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(i * page), page,
                    std::uint8_t{0xff});
        return true;
    }
    bool write(std::size_t at, const void* data, std::size_t n) noexcept override {
        if (at % 4 || n % 4) ++wrong;
        for (std::size_t i = 0; i < n; ++i) {
            if (cut_after == 0) return false;
            if (cut_after > 0) --cut_after;
            const auto b = static_cast<const std::uint8_t*>(data)[i];
            if (b & ~bytes[at + i]) ++wrong;  // only ones can become noughts
            bytes[at + i] &= b;
        }
        return true;
    }
};

struct Tag {
    FakeLink link;
    MemoryStore store;
    TestFlash flash{8};
    AirRadio radio;
    meshable::mesh::Node node{radio};
    meshable::mesh::CoreNode core{radio};
    std::unique_ptr<tk::Tracker> it;
    std::uint64_t now = 1000;
    std::vector<tk::Sound> sounds;
    bool sees_sky = true, feels = true;
    Tag(Air& air, Ether& ether, std::uint8_t last) : link(air, last) {
        air.links.push_back(&link);
        radio.ether = &ether;
        ether.radios.push_back(&radio);
        boot();
    }
    void boot() {
        node.stop();
        core.stop();
        link.stop();
        link.events.clear();
        it = std::make_unique<tk::Tracker>(link, store, flash, node, core, Version{0, 1, 265});
    }
    void tick(std::uint64_t ms) {
        now += ms;
        it->service(now);
        if (const auto s = it->take_sound(); s != tk::Sound::none) sounds.push_back(s);
    }
    unsigned heard(tk::Sound s) const {
        return static_cast<unsigned>(std::count(sounds.begin(), sounds.end(), s));
    }
};

}  // namespace sim
