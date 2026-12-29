#pragma once
// What the nodes of both mesh networks do alike (v0.1.262): start the radio,
// keep what waits to be sent, and put one thing at a time on the air. It obeys
// the region's hourly limit and waits while someone else sends.
//
// `Packet` is what waits: a `frame` of `size` bytes that may go at `not_before`,
// and whether it is a `relay`, passed on for others.
#include "meshable/base/queue.hpp"
#include "airtime.hpp"
#include "lora_radio.hpp"
#include "meshtastic.hpp"
#include <algorithm>
#include <optional>

namespace meshable::mesh {

template <class Packet, std::size_t Places, std::size_t Relays>
class Sender {
protected:
    static constexpr std::size_t queue_capacity = Places, relay_capacity = Relays;

    explicit Sender(LoRaRadio& radio) noexcept : radio_(radio) {}
    ~Sender() = default;

    // Starts the radio with no more power than it has. When it cannot, it sleeps.
    // `number` is this device's own, so that two of them do not wait alike.
    bool tune(std::optional<meshtastic::LoRaParams> p, std::uint32_t number,
              std::uint64_t now) noexcept {
        if (!p) return false;
        p->power_dbm = std::min(p->power_dbm, radio_.max_power_dbm(p->wide));
        if (!radio_.configure(*p)) {
            radio_.sleep();
            return false;
        }
        params_ = *p;
        now_ = now;
        number_ = number;
        return true;
    }
    void silence() noexcept {
        queue_.clear();
        transmitting_ = running_ = false;
        radio_.sleep();
    }
    // Hands on what the radio has for us. False: it is broken.
    template <class Hear, class Transmitted>
    bool ask_radio(Hear&& hear, Transmitted&& transmitted) noexcept {
        using Event = LoRaRadio::Event;
        LoRaRadio::Frame f{};
        for (unsigned i = 0; i < 4; ++i) {
            switch (radio_.poll(f)) {
                case Event::none:
                    return true;
                case Event::received:
                    hear(f);
                    break;
                case Event::tx_done:
                    transmitted(true);
                    break;
                case Event::tx_failed:
                    transmitted(false);
                    break;
                case Event::fault:
                    return false;
            }
        }
        return true;
    }

    // Random up to but not including `below` (0: just stirs). For waiting apart
    // and unlike numbers only: unique, not secret.
    std::uint32_t jitter(std::uint32_t below) noexcept {
        rng_ ^= static_cast<std::uint32_t>(now_) ^ number_;
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return below ? rng_ % below : 0;
    }

    // ---- what waits ------------------------------------------------------------
    // The packet on the air is known by its place in the queue, so whoever moves
    // the others moves `sending_` along (v0.1.244: they did not, and the next
    // packet in line was taken for the one just sent and lost).
    bool on_air(std::size_t i) const noexcept { return transmitting_ && sending_ == i; }
    void drop(std::size_t i) noexcept {
        queue_.remove(i);
        if (transmitting_ && sending_ > i) --sending_;
    }
    // When a new packet of our own goes: after up to `most` ms, so that several
    // devices do not start alike, but never before an own one that waits
    // already. Two messages in a row arrive in their order (v0.1.262).
    std::uint64_t own_turn(std::uint32_t most) noexcept {
        auto at = now_ + jitter(most);
        for (const auto& q : queue_)
            if (!q.relay && !q.sent) at = std::max(at, q.not_before);
        return at;
    }
    Packet& new_first() noexcept {
        if (transmitting_) ++sending_;
        return queue_.add_first();
    }
    void drop_relays() noexcept {
        for (std::size_t i = queue_.size(); i > 0; --i)
            if (queue_[i - 1].relay && !on_air(i - 1)) drop(i - 1);
    }
    // The newest relay that has not started, to make room. False: there is none.
    bool drop_relay() noexcept {
        for (std::size_t i = queue_.size(); i > 0; --i)
            if (queue_[i - 1].relay && !on_air(i - 1)) {
                drop(i - 1);
                return true;
            }
        return false;
    }
    bool room_for_relay() const noexcept {
        std::size_t relays = 0;
        for (const auto& q : queue_)
            relays += q.relay;
        return relays < relay_capacity && !queue_.full();
    }

    // ---- on the air ------------------------------------------------------------
    enum class Sent : std::uint8_t { now, later, no_airtime };
    Sent send(std::size_t i) noexcept {
        auto& q = queue_[i];
        const auto cost = meshtastic::airtime_us(params_, q.size);
        // Relaying for others may use half of the hour's allowance.
        const std::uint32_t duty = params_.duty_permille;
        if (duty < 1000 && !airtime_.allows(now_, cost, q.relay ? duty / 2 : duty))
            return Sent::no_airtime;
        if (radio_.channel_busy()) {
            q.not_before = now_ + 100 + jitter(900);
            return Sent::later;
        }
        if (!radio_.transmit(q.frame.data(), q.size)) {
            q.not_before = now_ + 500 + jitter(500);
            return Sent::later;
        }
        airtime_.add(now_, cost);
        transmitting_ = true;
        sending_ = i;
        return Sent::now;
    }
    // The packet that was on the air just now, or null.
    Packet* off_air() noexcept {
        if (!transmitting_) return nullptr;
        transmitting_ = false;
        return sending_ < queue_.size() ? &queue_[sending_] : nullptr;
    }

    LoRaRadio& radio_;
    meshtastic::LoRaParams params_{};
    bool running_{}, transmitting_{}, relay_held_{};
    std::size_t sending_{};
    base::Queue<Packet, Places> queue_{};
    AirtimeHour airtime_{};
    std::uint64_t now_{};

private:
    std::uint32_t rng_{0x9e3779b9u}, number_{};
};

}  // namespace meshable::mesh
