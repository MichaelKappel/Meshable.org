#pragma once
// Wi-Fi, as the app sees it (v0.1.258): on only while maps are passed on or
// fetched, off at all other times. The device's side is idf_wifi.hpp.
//
// Everything here is called by the main loop and returns at once; state() tells
// what came of it. The two Lanes are for the card's task.
#include "lanes.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::map {

class Net {
public:
    enum class State : std::uint8_t {
        off,
        busy,     // starting, joining, looking or stopping
        hosting,  // others can join us
        joined,
        failed
    };
    enum class Fault : std::uint8_t {
        none,
        no_memory,
        not_there,  // no network of that name
        wrong_key,
        no_address,  // joined, but it gives us nothing to talk with
        weak,        // too far away for it to work
        lost
    };
    struct Found {
        std::array<char, 33> name{};
        int strength{};  // dBm
        bool locked{};
    };
    static constexpr std::size_t found_max = 12, name_max = 32, key_max = 63, key_min = 8;

    // A network of our own. The key: 8 to 63 signs.
    virtual bool host(const char* name, const char* key) noexcept = 0;
    // `far`: a router's network rather than another device's, so full strength.
    virtual bool join(const char* name, const char* key, bool far) noexcept = 0;
    // Which networks are near; then found(), the strongest first.
    virtual bool look() noexcept = 0;
    virtual void off() noexcept = 0;

    virtual State state() const noexcept = 0;
    virtual Fault fault() const noexcept = 0;
    virtual unsigned guests() const noexcept = 0;
    // How well the joined network is heard, in dBm; 0: not known.
    virtual int signal() const noexcept { return 0; }
    virtual std::size_t found(Found* out, std::size_t room) const noexcept = 0;

    // To and from a device nearby, whoever of the two has the network.
    virtual Lanes& nearby() noexcept = 0;
    // To a website, encrypted, over a network that leads there. `host`: a name
    // that stays where it is.
    virtual Lanes& site(const char* host) noexcept = 0;

protected:
    ~Net() = default;
};

}  // namespace meshable::map
