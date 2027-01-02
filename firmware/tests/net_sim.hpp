#pragma once
// Wi-Fi as a neighbourhood of simulated devices (v0.1.258): who opens a network
// can be joined by whoever has its name and key and is in range. Starting and
// joining take a while, as they do on the device.
#include "lanes_sim.hpp"
#include "meshable/map/net.hpp"
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sim {

class SimNet;
struct Street {
    std::vector<SimNet*> devices;
    // Networks of routers, one of which may lead to the website.
    struct Router {
        std::string name, key;
        bool online{true};
    };
    std::vector<Router> routers;
    LaneAir* website{};  // whoever answers at the other end
    LaneAir* streets{};  // and at the map service's
};

class SimNet final : public meshable::map::Net {
public:
    explicit SimNet(Street& s) : street_(&s) { s.devices.push_back(this); }
    // Test controls.
    bool in_range{true}, no_memory{}, no_address{};
    unsigned slow{3};  // looks at state() until something is done
    std::string own_name, own_key;
    LaneAir air;  // of its own network
    unsigned hosted{}, joins{}, looks{}, offs{};
    bool wide{};  // joined with full strength

    bool host(const char* name, const char* key) noexcept override {
        ++hosted;
        own_name = name;
        own_key = key;
        return begin(no_memory ? State::failed : State::hosting, Fault::no_memory);
    }
    bool join(const char* name, const char* key, bool far) noexcept override {
        ++joins;
        wide = far;
        other_ = nullptr;
        router_ = false;
        bool there = false;
        for (auto* d : street_->devices)
            if (d != this && d->state_ == State::hosting && d->own_name == name && d->in_range &&
                in_range) {
                there = true;
                if (d->own_key == key) other_ = d;
            }
        for (const auto& r : street_->routers)
            if (r.name == name) {
                there = true;
                router_ = r.key == key;
                online_ = r.online;
            }
        const bool in = (other_ || router_) && !no_address;
        if (in && other_) ++other_->guests_;
        get_.emplace(in && other_ ? other_->air : air);
        return begin(in ? State::joined : State::failed, !there       ? Fault::not_there
                                                         : no_address ? Fault::no_address
                                                                      : Fault::wrong_key);
    }
    bool look() noexcept override {
        ++looks;
        found_.clear();
        for (const auto& r : street_->routers)
            found_.push_back(entry(r.name, -50, !r.key.empty()));
        for (auto* d : street_->devices)
            if (d != this && d->state_ == State::hosting && d->in_range)
                found_.push_back(entry(d->own_name, -70, true));
        return begin(State::off, Fault::none);
    }
    void off() noexcept override {
        ++offs;
        if (other_ && other_->guests_) --other_->guests_;
        other_ = nullptr;
        guests_ = 0;
        if (state_ == State::hosting) air.cut();
        state_ = State::off;
        left_ = 0;
        next_ = State::off;
    }
    // The other side went away.
    void lose() noexcept {
        state_ = State::failed;
        fault_ = Fault::lost;
        if (other_) other_->air.cut();
        other_ = nullptr;
    }
    // Every loop of the device.
    void tick() noexcept {
        if (left_ && --left_ == 0) state_ = next_;
        if (state_ == State::joined && other_ && other_->state_ != State::hosting) lose();
    }
    State state() const noexcept override { return left_ ? State::busy : state_; }
    Fault fault() const noexcept override { return fault_; }
    unsigned guests() const noexcept override { return guests_; }
    int loud{};  // how the joined network is heard
    int signal() const noexcept override { return loud; }
    std::size_t found(Found* out, std::size_t room) const noexcept override {
        const auto n = std::min(room, found_.size());
        std::copy_n(found_.begin(), n, out);
        return n;
    }
    meshable::map::Lanes& nearby() noexcept override {
        if (state_ == State::joined) return *get_;
        give_.emplace(air);
        return *give_;
    }
    meshable::map::Lanes& site(const char* host) noexcept override {
        auto* there = std::string(host) == "meshable.org"            ? street_->website
                      : std::string(host) == "tiles.openfreemap.org" ? street_->streets
                                                                     : nullptr;
        site_.emplace(router_ && online_ && there ? *there : nowhere_);
        return *site_;
    }

private:
    static Found entry(const std::string& name, int strength, bool locked) {
        Found f{};
        (void)std::snprintf(f.name.data(), f.name.size(), "%s", name.c_str());
        f.strength = strength;
        f.locked = locked;
        return f;
    }
    bool begin(State then, Fault why) noexcept {
        next_ = then;
        fault_ = why;
        left_ = slow;
        return true;
    }
    Street* street_;
    State state_{State::off}, next_{State::off};
    Fault fault_{};
    unsigned left_{}, guests_{};
    SimNet* other_{};
    bool router_{}, online_{};
    std::vector<Found> found_;
    std::optional<Getter> get_, site_;
    std::optional<Giver> give_;
    LaneAir nowhere_ = closed();
    static LaneAir closed() {
        LaneAir a;
        a.reachable = false;
        return a;
    }
};

using Bytes = std::vector<std::uint8_t>;
// The website: the same words below a path of its own.
struct Website {
    LaneAir air;
    std::vector<std::pair<std::string, Bytes>> maps;
    unsigned asked{}, refused{};
    std::string list() const {
        std::string t = "MESHABLE-MAPS 1\n";
        for (std::size_t i = 0; i < maps.size(); ++i)
            t += std::to_string(i) + " " + std::to_string(maps[i].second.size()) + " " +
                 maps[i].first + "\n";
        return t;
    }
    void answer(LaneAir::Wire& w, const std::string& head, const Bytes& body) {
        w.to[1].insert(w.to[1].end(), head.begin(), head.end());
        w.to[1].insert(w.to[1].end(), body.begin(), body.end());
        air.close(w, 0);
    }
    void step() {
        for (auto& w : air.wires) {
            const std::string in(w.to[0].begin(), w.to[0].end());
            if (!w.used || w.gone || in.find("\r\n\r\n") == in.npos) continue;
            w.to[0].clear();
            ++asked;
            refused += in.find("\r\nHost: meshable.org\r\n") == in.npos;
            Bytes body;
            std::string head;
            if (in.rfind("GET /maps/world/list HTTP/1.1\r\n", 0) == 0) {
                const auto t = list();
                body.assign(t.begin(), t.end());
                head = "HTTP/1.1 200 OK\r\nServer: any\r\n";
            } else {
                unsigned i = 0;
                unsigned long from = 0;
                const auto range = in.find("Range: bytes=");
                if (std::sscanf(in.c_str(), "GET /maps/world/map/%u/", &i) == 1 &&
                    i < maps.size() && range != in.npos)
                    from = std::strtoul(in.c_str() + range + 13, nullptr, 10);
                else
                    ++refused;
                body.assign(maps[i].second.begin() + static_cast<std::ptrdiff_t>(from),
                            maps[i].second.end());
                head = "HTTP/1.1 206 Partial Content\r\ncontent-range: bytes " +
                       std::to_string(from) + "-\r\n";
            }
            answer(w, head + "content-length: " + std::to_string(body.size()) + "\r\n\r\n", body);
        }
    }
};

}  // namespace sim
