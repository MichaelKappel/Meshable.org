#pragma once
// A Meshtastic node on one LoRa radio: joins one channel, sends text to a
// node or to everyone on the channel, receives text and node info, answers
// direct messages with acknowledgements and announces its own node info.
//
// Role: "client mute". It never repeats other nodes' packets, so it adds no
// load to the mesh beyond its own messages. Transmission obeys the region's
// hourly duty-cycle limit and waits while the channel is busy.
//
// One owner task calls service(), send_text() and poll(); nothing blocks.
#include "meshtastic.hpp"
#include "../contacts/wire.hpp"

namespace meshable::mesh {

// Board radio driver boundary (LR1121 on the Pager; simulated in host tests).
class LoRaRadio {
public:
    struct Frame {
        std::array<std::uint8_t, meshtastic::max_frame> data{};
        std::size_t size{};
        std::int16_t rssi_dbm{};
        std::int8_t snr_db{};
    };
    enum class Event : std::uint8_t { none, tx_done, tx_failed, received, fault };
    // Standby, apply these parameters and receive continuously.
    virtual bool configure(const meshtastic::LoRaParams& p) noexcept = 0;
    // Starts one transmission; the radio returns to receive afterwards.
    virtual bool transmit(const std::uint8_t* data, std::size_t size) noexcept = 0;
    // True while a frame is being received (preamble or header seen).
    virtual bool channel_busy() noexcept = 0;
    virtual Event poll(Frame& out) noexcept = 0;
    virtual void sleep() noexcept = 0;
    // Highest output power this board allows for the band.
    virtual std::int8_t max_power_dbm(bool wide) const noexcept = 0;

protected:
    ~LoRaRadio() = default;
};

struct NodeConfig {
    contacts::MeshtasticSettings settings{};
    meshtastic::Channel channel{};
    std::uint32_t node{};
    meshtastic::User user{};
};

// Node numbers 0-3 and 0xffffffff are reserved by Meshtastic.
inline bool valid_node(std::uint32_t n) noexcept { return n >= 4 && n != meshtastic::broadcast; }

class Node {
public:
    enum class EventKind : std::uint8_t { text, user, delivered, failed, heard };
    enum class Failure : std::uint8_t { none, no_ack, busy, rejected, radio };
    struct Event {
        EventKind kind{};
        std::uint32_t from{}, to{}, token{}, id{};
        Failure failure{};
        contacts::Text<200> text{};
        meshtastic::User user{};
        std::int16_t rssi_dbm{};
        std::int8_t snr_db{};
    };
    struct Stats {
        std::uint32_t sent{}, received{}, ignored{}, acks{};
        std::int16_t last_rssi{};
        std::int8_t last_snr{};
    };

    static constexpr std::uint64_t ack_timeout_ms = 20000, info_interval_ms = 3ull * 3600 * 1000,
                                   first_info_ms = 15000, window_ms = 3600ull * 1000;
    static constexpr std::size_t queue_capacity = 6, events_capacity = 12;

    explicit Node(LoRaRadio& radio) noexcept : radio_(radio) {}
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    // Configures the radio for these settings. False if they are not usable
    // on this radio; the node then stays stopped.
    bool start(const NodeConfig& cfg, std::uint64_t now) noexcept {
        stop();
        if (!valid_node(cfg.node) || !cfg.channel.valid()) return false;
        auto p = meshtastic::params(cfg.settings, cfg.channel);
        if (!p) return false;
        const auto cap = radio_.max_power_dbm(p->wide);
        if (p->power_dbm > cap) p->power_dbm = cap;
        if (!radio_.configure(*p)) {
            radio_.sleep();
            return false;
        }
        cfg_ = cfg;
        params_ = *p;
        running_ = true;
        now_ = now;
        next_info_ = now + first_info_ms + jitter(10000);
        return true;
    }
    void stop() noexcept {
        if (!running_) return;
        for (std::size_t i = 0; i < queued_; ++i)
            if (queue_[i].token) emit_failed(queue_[i].token, queue_[i].id, Failure::radio);
        queued_ = 0;
        transmitting_ = false;
        radio_.sleep();
        running_ = false;
    }
    bool running() const noexcept { return running_; }
    const meshtastic::LoRaParams& params() const noexcept { return params_; }
    const NodeConfig& config() const noexcept { return cfg_; }
    const Stats& stats() const noexcept { return stats_; }

    // Queues text for one node (direct, acknowledged) or for everyone on the
    // channel (to = broadcast). `id` is the Meshtastic packet id; retries of
    // the same message must reuse it so receivers drop duplicates.
    bool send_text(std::uint32_t to, const char* text, std::uint32_t id, std::uint32_t token) noexcept {
        if (!running_ || !text || !*text || !id || !token) return false;
        if (to != meshtastic::broadcast && !valid_node(to)) return false;
        const auto n = std::strlen(text);
        meshtastic::Data d{};
        d.portnum = meshtastic::port_text;
        d.payload = reinterpret_cast<const std::uint8_t*>(text);
        d.payload_size = n;
        return enqueue(to, d, id, token, to != meshtastic::broadcast, false);
    }

    void service(std::uint64_t now) noexcept {
        now_ = now;
        if (!running_) return;
        LoRaRadio::Frame f{};
        for (unsigned i = 0; i < 4; ++i) {
            const auto e = radio_.poll(f);
            if (e == LoRaRadio::Event::none) break;
            if (e == LoRaRadio::Event::received) receive(f);
            else if (e == LoRaRadio::Event::tx_done) transmitted(true);
            else if (e == LoRaRadio::Event::tx_failed) transmitted(false);
            else if (e == LoRaRadio::Event::fault) {
                stop();
                return;
            }
        }
        // Unanswered direct messages.
        for (std::size_t i = 0; i < queued_;) {
            auto& q = queue_[i];
            if (q.sent && q.want_ack && now_ >= q.ack_deadline) {
                emit_failed(q.token, q.id, Failure::no_ack);
                drop(i);
            } else {
                ++i;
            }
        }
        if (now_ >= next_info_) {
            announce(meshtastic::broadcast, false);
            next_info_ = now_ + info_interval_ms;
        }
        if (!transmitting_) transmit_next();
    }

    bool poll(Event& out) noexcept {
        if (!events_size_) return false;
        out = events_[0];
        for (std::size_t i = 1; i < events_size_; ++i) events_[i - 1] = events_[i];
        --events_size_;
        return true;
    }

    // Test visibility: airtime used in the current hour, microseconds.
    std::uint64_t airtime_used_us() const noexcept { return window_used(now_); }

private:
    struct Outgoing {
        std::array<std::uint8_t, meshtastic::max_frame> frame{};
        std::size_t size{};
        std::uint32_t token{}, id{}, to{};
        bool want_ack{}, sent{}, priority{};
        std::uint64_t not_before{}, ack_deadline{};
    };
    // Airtime per minute for the last hour (60 buckets).
    struct Spend {
        std::uint64_t minute{}, us{};
    };

    std::uint32_t jitter(std::uint32_t max_ms) noexcept {
        // xorshift seeded from the node number and time; contention spreading only.
        rng_ ^= static_cast<std::uint32_t>(now_) ^ cfg_.node;
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return max_ms ? rng_ % max_ms : 0;
    }

    bool enqueue(std::uint32_t to, const meshtastic::Data& d, std::uint32_t id, std::uint32_t token, bool want_ack,
                 bool priority) noexcept {
        if (queued_ == queue_capacity) return false;
        for (std::size_t i = 0; i < queued_; ++i)
            if (token && queue_[i].token == token) return false;
        Outgoing o{};
        meshtastic::Header h{};
        h.to = to;
        h.from = cfg_.node;
        h.id = id;
        h.flags = meshtastic::flags(meshtastic::default_hop_limit, want_ack);
        h.relay = static_cast<std::uint8_t>(cfg_.node & 0xff);
        o.size = meshtastic::build(h, d, cfg_.channel, cfg_.settings.preset, o.frame.data(), o.frame.size());
        if (!o.size) return false;
        o.token = token;
        o.id = id;
        o.to = to;
        o.want_ack = want_ack;
        o.priority = priority;
        o.not_before = now_ + jitter(600);
        if (priority) {
            for (std::size_t i = queued_; i > 0; --i) queue_[i] = queue_[i - 1];
            queue_[0] = o;
        } else {
            queue_[queued_] = o;
        }
        ++queued_;
        return true;
    }

    void drop(std::size_t i) noexcept {
        for (std::size_t j = i + 1; j < queued_; ++j) queue_[j - 1] = queue_[j];
        --queued_;
    }

    std::uint64_t window_used(std::uint64_t now) const noexcept {
        const std::uint64_t minute = now / 60000;
        std::uint64_t used = 0;
        for (const auto& s : spend_)
            if (s.us && minute - s.minute < spend_.size()) used += s.us;
        return used;
    }
    void spend(std::uint64_t now, std::uint64_t us) noexcept {
        const std::uint64_t minute = now / 60000;
        auto& s = spend_[minute % spend_.size()];
        if (s.minute != minute || !s.us) s = Spend{minute, 0};
        s.us += us;
    }

    void transmit_next() noexcept {
        for (std::size_t i = 0; i < queued_; ++i) {
            auto& q = queue_[i];
            if (q.sent || now_ < q.not_before) continue;
            const auto cost = meshtastic::airtime_us(params_, q.size);
            const auto allowed = window_ms * 1000u * params_.duty_permille / 1000u;
            if (params_.duty_permille < 1000 && window_used(now_) + cost > allowed) {
                if (q.token) emit_failed(q.token, q.id, Failure::busy);
                drop(i);
                return;
            }
            if (radio_.channel_busy()) {
                q.not_before = now_ + 100 + jitter(900);
                return;
            }
            if (!radio_.transmit(q.frame.data(), q.size)) {
                q.not_before = now_ + 500 + jitter(500);
                return;
            }
            spend(now_, cost);
            transmitting_ = true;
            sending_ = i;
            return;
        }
    }

    void transmitted(bool ok) noexcept {
        if (!transmitting_) return;
        transmitting_ = false;
        if (sending_ >= queued_) return;
        auto& q = queue_[sending_];
        if (!ok) {
            if (q.token) emit_failed(q.token, q.id, Failure::radio);
            drop(sending_);
            return;
        }
        ++stats_.sent;
        if (q.want_ack && q.token) {
            q.sent = true;
            q.ack_deadline = now_ + ack_timeout_ms;
            return;
        }
        if (q.token) push(Event{EventKind::delivered, cfg_.node, q.to, q.token, q.id});
        drop(sending_);
    }

    bool seen(std::uint32_t from, std::uint32_t id) noexcept {
        for (const auto& s : seen_)
            if (s.from == from && s.id == id) return true;
        seen_[seen_next_] = Seen{from, id};
        seen_next_ = (seen_next_ + 1) % seen_.size();
        return false;
    }

    void receive(const LoRaRadio::Frame& f) noexcept {
        meshtastic::Parsed p;
        if (!meshtastic::parse(f.data.data(), f.size, cfg_.channel, cfg_.settings.preset, p)) {
            ++stats_.ignored;
            return;
        }
        const auto& h = p.header;
        if (h.from == cfg_.node || !valid_node(h.from) || seen(h.from, h.id)) return;
        ++stats_.received;
        stats_.last_rssi = f.rssi_dbm;
        stats_.last_snr = f.snr_db;
        const bool to_me = h.to == cfg_.node;
        if (h.to != meshtastic::broadcast && !to_me) return;  // someone else's direct message
        push(Event{EventKind::heard, h.from, h.to, 0, h.id, Failure::none, {}, {}, f.rssi_dbm, f.snr_db});
        const auto& d = p.data;
        if (d.portnum == meshtastic::port_text && d.payload_size) {
            Event e{EventKind::text, h.from, h.to, 0, h.id};
            meshtastic::assign_lossy(e.text, d.payload, d.payload_size);
            e.rssi_dbm = f.rssi_dbm;
            e.snr_db = f.snr_db;
            push(e);
            if (to_me && h.want_ack()) acknowledge(h);
        } else if (d.portnum == meshtastic::port_nodeinfo) {
            if (const auto u = meshtastic::decode_user(d.payload, d.payload_size)) {
                Event e{EventKind::user, h.from, h.to, 0, h.id};
                e.user = *u;
                push(e);
            }
            if (d.want_response) announce(h.from, false);
        } else if (d.portnum == meshtastic::port_routing && to_me && d.request_id) {
            ++stats_.acks;
            const auto reason = meshtastic::decode_routing_error(d.payload, d.payload_size);
            for (std::size_t i = 0; i < queued_; ++i) {
                auto& q = queue_[i];
                if (q.id != d.request_id || !q.want_ack) continue;
                if (reason && *reason == 0) push(Event{EventKind::delivered, h.from, q.to, q.token, q.id});
                else emit_failed(q.token, q.id, Failure::rejected);
                if (!(transmitting_ && sending_ == i)) drop(i);
                else q.token = 0;  // finishing transmission; nothing more to report
                break;
            }
        }
    }

    void acknowledge(const meshtastic::Header& h) noexcept {
        std::uint8_t routing[4];
        const auto n = meshtastic::encode_routing_ack(routing, sizeof routing);
        meshtastic::Data d{};
        d.portnum = meshtastic::port_routing;
        d.payload = routing;
        d.payload_size = n;
        d.request_id = h.id;
        (void)enqueue(h.from, d, fresh_id(), 0, false, true);
    }

    void announce(std::uint32_t to, bool want_response) noexcept {
        std::uint8_t user[80];
        const auto n = meshtastic::encode_user(cfg_.user, user, sizeof user);
        if (!n) return;
        meshtastic::Data d{};
        d.portnum = meshtastic::port_nodeinfo;
        d.payload = user;
        d.payload_size = n;
        d.want_response = want_response;
        (void)enqueue(to, d, fresh_id(), 0, false, false);
    }

    std::uint32_t fresh_id() noexcept {
        std::uint32_t id = 0;
        while (!id) id = jitter(0xfffffffeu) + 1;
        return id;
    }

    void emit_failed(std::uint32_t token, std::uint32_t id, Failure why) noexcept {
        if (!token) return;
        Event e{EventKind::failed, cfg_.node, 0, token, id};
        e.failure = why;
        push(e);
    }
    void push(const Event& e) noexcept {
        if (events_size_ == events_capacity) {
            // Keep delivery results; drop the oldest arrival notice instead.
            for (std::size_t i = 0; i < events_size_; ++i)
                if (events_[i].kind == EventKind::heard) {
                    for (std::size_t j = i + 1; j < events_size_; ++j) events_[j - 1] = events_[j];
                    --events_size_;
                    break;
                }
            if (events_size_ == events_capacity) return;
        }
        events_[events_size_++] = e;
    }

    struct Seen {
        std::uint32_t from{}, id{};
    };

    LoRaRadio& radio_;
    NodeConfig cfg_{};
    meshtastic::LoRaParams params_{};
    bool running_{}, transmitting_{};
    std::size_t sending_{};
    std::array<Outgoing, queue_capacity> queue_{};
    std::size_t queued_{};
    std::array<Spend, 60> spend_{};
    std::array<Seen, 64> seen_{};
    std::size_t seen_next_{};
    std::array<Event, events_capacity> events_{};
    std::size_t events_size_{};
    std::uint64_t now_{}, next_info_{};
    std::uint32_t rng_{0x9e3779b9u};
    Stats stats_{};
};

}  // namespace meshable::mesh
