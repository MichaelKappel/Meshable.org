#pragma once
// What the Pager's older shell needs around it, invented (v0.1.262): a network
// that counts what it is asked and can deliver one message, a power chip that
// does not answer, and an alert that only counts.
#include "app/runtime.hpp"
#include <cstdint>
#include <optional>

namespace shell_doubles {

class Radio : public dualmesh::IProtocol {
public:
    explicit Radio(dualmesh::Network n, const char* words = "invented message")
        : n_(n), words_(words) {}
    dualmesh::Network network() const noexcept override { return n_; }
    std::uint32_t tx_epoch() const noexcept override { return admits ? 1 : 0; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override {
        return admits ? dualmesh::Error::none : dualmesh::Error::invalid;
    }
    bool start() noexcept override {
        ++starts;
        return true;
    }
    bool stop() noexcept override {
        ++stops;
        return !fail_stop;
    }
    dualmesh::Error submit(const dualmesh::Message& m) noexcept override {
        ++submits;
        last = m.id;
        return offline ? dualmesh::Error::offline : dualmesh::Error::none;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage& out) noexcept override {
        ++services;
        if (fault) return dualmesh::ServiceState::fault;
        if (message) {
            out = *message;
            message.reset();
        } else if (rx) {
            rx = false;
            (void)out.sender.assign("peer");
            (void)out.text.assign(words_);
        } else {
            return dualmesh::ServiceState::idle;
        }
        return dualmesh::ServiceState::received;
    }
    void tx_uncertain() noexcept override { ++faults; }

    unsigned starts{}, stops{}, submits{}, services{}, last{}, faults{};
    bool rx{};                                        // the words come from "peer" next
    std::optional<dualmesh::DecodedMessage> message;  // or this
    bool admits{}, offline{}, fail_stop{}, fault{};

private:
    dualmesh::Network n_;
    const char* words_;
};

// Takes messages into its queue and has no radio to send them.
class NoRadio final : public Radio {
public:
    explicit NoRadio(dualmesh::Network n) : Radio(n) { admits = offline = true; }
};

class Power final : public meshable::pager_power::RegisterIo,
                    public meshable::pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};

class Alert final : public meshable::pager_app::MessageAlert {
public:
    bool request(dualmesh::Network) noexcept override {
        ++requests;
        return true;
    }
    void set_muted(bool v) noexcept override { muted = v; }
    void service() noexcept override { ++services; }
    unsigned requests{}, services{};
    bool muted{};
};

}  // namespace shell_doubles
