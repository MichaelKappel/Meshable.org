#pragma once
// A Meshtastic node on one LoRa radio: joins one channel, sends text to a
// node or to everyone on the channel, receives text and node info, answers
// direct messages with acknowledgements and announces its own node info.
//
// Role: with relay on (the app's default since v0.1.248, as in stock) it is a
// "client": it passes on what it hears the Meshtastic way (managed
// flooding): hop limit minus one, its own relay byte, payload untouched,
// including packets it cannot decrypt (other channels, other people's
// private messages), as Meshtastic's default rebroadcast mode does. With
// relay off it is a "client mute" and sends only its own messages. Relays
// never displace the owner's messages and use at most half of the hourly
// airtime.
//
// When to pass on, from stock 2.8.4 (566e23b, 2026-12-24: NextHopRouter,
// FloodingRouter, PacketHistory, RepeatScalingModule), complete since
// v0.1.248:
//  - Once per packet, with hops left, not to or from this node, and not when
//    it names another relay as the next hop.
//  - After a random wait that is shorter on a weaker signal. Hearing others
//    pass it on meanwhile makes ours unnecessary: the first time for most
//    packets, the second time for texts and private messages, which matter
//    most, unless the channel is busy.
//  - Again when the sender itself repeats it (they heard nobody pass it on),
//    or when a relay that had named a next hop gives up on it and asks
//    everyone.
//  - A copy with more hops left replaces the one waiting.
//  - Not any more once the receiver's answer to it is heard.
//  - Named as the next hop, it does not count on others. It learns no routes
//    itself, so it passes such a packet on to everyone.
//
// Own messages are passed on by others the same way. Until one is heard
// doing so, or the receiver answers, a text is sent up to three times (stock
// NUM_RELIABLE_RETX). Answers get as many hops as the question used, plus
// two (stock getHopLimitForResponse).
//
// Private messages (v0.1.222): with a key pair (NodeConfig::pki) the node
// announces its X25519 public key in node info, learns other nodes' keys from
// theirs (the first key heard for a node is kept until restart; a different
// one is ignored, as Meshtastic does), and sends direct messages encrypted
// for the receiver alone (AES-256-CCM, see meshtastic.hpp). Without the
// receiver's key it asks for their node info and waits up to key_wait_ms
// before sending the old channel-encrypted way. A PKI message from a node
// whose key it lacks is answered with PKI_UNKNOWN_PUBKEY and a request for
// their node info. Acknowledgements and node info stay on the channel key.
// Current stock Meshtastic refuses direct messages to and from nodes without
// a key, so this is what makes direct messages work with them.
//
// v0.1.223, from research batch MRR-1c44de4c checked against meshtastic/
// firmware develop 0144c00a (2026-12-21): relays wait like stock clients
// (slot time from SF and bandwidth, CWmin 3, CWmax 8, after a router-clearance
// offset of 2 x CWmax slots), clear next_hop and use the stock relay byte
// (0x00 becomes 0xFF). With keys, a direct text never falls back to the
// channel key and a channel-encrypted text to us is refused ("Rejecting
// legacy DM", CVE-2025-53627), exactly as stock 2.7.15+ does. Learned keys
// can be exported and restored so they survive a restart. In licensed
// (amateur) regions the node sends nothing encrypted: no channel key, no
// keys, no relaying (stock Channels::ensureLicensedOperation).
//
// Trace route (v0.1.250): asked for the way, the node answers with it; when it
// passes a trace on it writes itself down; and it can ask itself (trace()).
//
// Transmission obeys the region's hourly duty-cycle limit and waits while
// the channel is busy. One owner task calls service(), send_text() and
// poll(); nothing blocks. The first message to a new node costs one X25519
// computation (a few tens of milliseconds on an ESP32-S3); the result is
// kept.
#include "airtime.hpp"
#include "history.hpp"
#include "meshtastic.hpp"
#include "route.hpp"
#include "worker.hpp"
#include "../contacts/wire.hpp"
#include "../reset.hpp"
#include <algorithm>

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
    // Whether the chip can do these settings at all, without asking it
    // (v0.1.250): the pickers refuse what would only end in LORA ERROR.
    virtual bool can(const meshtastic::LoRaParams&) const noexcept { return true; }

protected:
    ~LoRaRadio() = default;
};

struct NodeConfig {
    contacts::MeshtasticSettings settings{};
    meshtastic::Channel channel{};
    std::uint32_t node{};
    meshtastic::User user{};
    bool relay{};  // rebroadcast what others send
    // Private messages: this node's X25519 private key (clamped, as
    // x25519::private_key makes it). The public key is derived from it.
    bool pki{};
    x25519::Key private_key{};
    // Its public key, when the caller already made it on a worker (v0.1.235:
    // making it takes about 0.2 s on the device). All zero: made here.
    x25519::Key public_key{};
    // Amateur-licensed region: plain text only (encryption is not allowed),
    // no relaying. Overrides pki, relay and the channel key.
    bool licensed{};
};

// The relay/next-hop byte for a node: its low byte, 0x00 mapped to 0xFF
// (0 means "no relay" / "no preference"; stock getLastByteOfNodeNum).
inline std::uint8_t last_byte(std::uint32_t node) noexcept {
    const auto b = static_cast<std::uint8_t>(node & 0xff);
    return b ? b : 0xff;
}

// Node numbers 0-3 and 0xffffffff are reserved by Meshtastic.
inline bool valid_node(std::uint32_t n) noexcept {
    return n >= 4 && n != meshtastic::broadcast;
}

class Node {
public:
    // delivered: a direct message arrived, or a channel message is on the air.
    // passed_on: another device passed our message on (once per message).
    // traced: tracing() has the answer, or none came.
    enum class EventKind : std::uint8_t { text, user, delivered, failed, heard, passed_on, traced };
    // no_key: the receiver did not have our key twice in a row.
    enum class Failure : std::uint8_t { none, no_ack, busy, rejected, radio, no_key };
    struct Event {
        EventKind kind{};
        std::uint32_t from{}, to{}, token{}, id{};
        Failure failure{};
        contacts::Text<200> text{};
        meshtastic::User user{};
        std::int16_t rssi_dbm{};
        std::int8_t snr_db{};
        bool pki{};  // text: arrived encrypted for this node alone
        // delivered: the acknowledgement proved it came from the receiver
        // (ACK proof made with the pair key, firmware 2.8.1+).
        bool proven{};
    };
    struct Stats {
        std::uint32_t sent{}, received{}, ignored{}, acks{}, relayed{}, relays_cancelled{},
            relays_skipped{}, repeats{}, passed_on{};
        std::uint32_t pki_sent{}, pki_received{}, key_requests{}, key_mismatches{}, key_naks{},
            legacy_refused{}, pki_kept{};
        std::uint32_t traces_answered{}, traces_joined{};
        std::uint32_t acks_proven{}, ack_proofs_bad{}, acks_repeated{};
        std::int16_t last_rssi{};
        std::int8_t last_snr{};
    };

    static constexpr std::uint64_t ack_timeout_ms = 20000, info_interval_ms = 3ull * 3600 * 1000,
                                   first_info_ms = 15000;
    // A message heard once more is confirmed again after this long: at once when
    // its sender repeats it (stock waits at least 4.5 s, less our time on the
    // air), later when it comes through others, who all pass on the first one.
    static constexpr std::uint64_t receipt_gap_ms = 2000, relayed_receipt_gap_ms = 8000;
    // How long a direct message waits for the receiver's key, how often one
    // node is asked for it, and how often one node gets our node info.
    static constexpr std::uint64_t key_wait_ms = 15000, key_request_gap_ms = 5 * 60 * 1000,
                                   info_reply_gap_ms = 60 * 1000;
    static constexpr std::size_t queue_capacity = 8, events_capacity = 12, relay_capacity = 4,
                                 peers_capacity = 16;
    // Between two traces, as stock (they cost every device on the way airtime).
    static constexpr std::uint64_t trace_gap_ms = 30000;
    // Times one text goes on the air while nobody passes it on or answers.
    static constexpr std::uint8_t text_tries = 3;
    // Above this the channel is busy: one device passing a packet on is
    // enough (stock BUSY_CHANNEL_UTIL_PERCENT, BUSY_AIR_UTIL_TX_PERCENT).
    static constexpr unsigned busy_channel_percent = 10, busy_sending_percent = 4;
    // Stock contention window bounds (RadioInterface.h CWmin/CWmax).
    static constexpr int cw_min = 3, cw_max = 8;
    // One learned key, for saving across restarts.
    struct PinnedKey {
        std::uint32_t node{};
        x25519::Key key{};
    };

    // The last way asked for.
    struct Trace {
        enum class State : std::uint8_t { none, waiting, known, reached, silent };
        State state{};  // reached: they confirmed it but sent no list
        std::uint32_t node{}, id{};
        std::uint64_t at{};
        meshtastic::Route route{};
    };

    explicit Node(LoRaRadio& radio) noexcept : radio_(radio) {}
    // The worker for pair keys (about 0.2 s each on the device); the inline
    // one by default (v0.1.235).
    void attach_worker(Worker& worker) noexcept { worker_ = &worker; }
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
        const bool same_key = cfg_.pki == cfg.pki && cfg_.private_key == cfg.private_key;
        cfg_ = cfg;
        if (cfg_.licensed) {  // nothing encrypted on amateur bands, no relaying
            cfg_.pki = false;
            cfg_.relay = false;
            cfg_.channel.key = {};
            cfg_.channel.key_size = 0;
            cfg_.channel.aead = false;
        }
        cfg_.user.has_public_key = cfg_.pki;
        if (cfg_.pki) {
            if (!same_key || public_key_ == x25519::Key{})
                public_key_ = x25519::is_zero(cfg.public_key) ? x25519::public_key(cfg.private_key)
                                                              : cfg.public_key;
            cfg_.user.public_key = public_key_;
        } else {
            public_key_ = {};
        }
        for (auto& peer : peers_)
            peer.here = false;  // it may be another channel
        if (!same_key) {
            for (auto& peer : peers_)
                peer.shared_state = Shared::unknown;  // keys derived from the old one
            ++pki_epoch_;                             // a job still out comes back stale
        }
        params_ = *p;
        slot_ms_ = slot_time_ms(params_);
        running_ = true;
        now_ = now;
        next_info_ = now + first_info_ms + jitter(10000);
        return true;
    }
    void stop() noexcept {
        if (!running_) return;
        for (std::size_t i = 0; i < queued_; ++i)
            if (queue_[i].token) emit_failed(queue_[i].token, queue_[i].id, Failure::radio);
        queued_ = places_size_ = 0;
        transmitting_ = false;
        radio_.sleep();
        running_ = false;
    }
    bool running() const noexcept { return running_; }
    // True while a key job is out on the worker.
    bool working() const noexcept { return pki_job_.busy(); }
    // v0.1.236: another identity takes over (an SD card swapped). Stops and
    // forgets everything learned for this one: peers and their keys, queued
    // and remembered packets. Airtime spent, statistics and the random state
    // belong to the device and stay. Refused while a job is out.
    bool forget_identity() noexcept {
        if (working()) return false;
        stop();
        cfg_ = {};
        public_key_ = {};
        pki_job_.reset();
        ++pki_epoch_;
        kept_ = {};
        told_ = {};
        reading_kept_ = false;
        queue_ = {};
        queued_ = 0;
        sending_ = 0;
        history_.clear();
        receipts_ = {};
        echoes_ = {};
        trace_ = {};
        peers_ = {};
        ++key_epoch_;
        events_ = {};
        events_size_ = 0;
        next_info_ = 0;
        return true;
    }
    bool can(const contacts::MeshtasticSettings& settings) const noexcept {
        const auto p = meshtastic::params(settings, meshtastic::Channel{});
        return p && radio_.can(*p);
    }
    // Turns relaying on or off without restarting the radio. Off drops any
    // relay still waiting.
    void set_relay(bool on) noexcept {
        if (cfg_.licensed) on = false;
        cfg_.relay = on;
        cfg_.user.role = on ? meshtastic::role_client : meshtastic::role_client_mute;
        if (!on) drop_relays();
    }
    bool relaying() const noexcept { return cfg_.relay; }
    // Stops passing on for a while (battery low); the node stays a client.
    void hold_relay(bool hold) noexcept {
        relay_held_ = hold;
        if (hold) drop_relays();
    }
    bool pki() const noexcept { return cfg_.pki; }
    const x25519::Key& public_key() const noexcept { return public_key_; }
    // True once this node's public key is known: direct messages to it are
    // then private.
    bool knows_key(std::uint32_t node) const noexcept {
        const auto* p = find(node);
        return p && p->has_key;
    }
    // Learned keys (first key per node), to save across restarts, and a
    // counter that changes whenever one is learned.
    std::size_t pinned_keys(std::array<PinnedKey, peers_capacity>& out) const noexcept {
        std::size_t n = 0;
        for (const auto& p : peers_)
            if (p.node && p.has_key) out[n++] = PinnedKey{p.node, p.key};
        return n;
    }
    std::uint32_t key_epoch() const noexcept { return key_epoch_; }
    // Restores a saved key: pinned exactly as if heard in node info.
    void restore_key(std::uint32_t node, const x25519::Key& key) noexcept {
        if (valid_node(node)) learn_key(node, key);
    }
    // Stock slot time in ms: CAD of 2 symbols (SX126x) plus 7.6 ms of
    // propagation, turnaround and MAC time; 2.4 GHz adds the SX128x/LR11xx
    // post-scan window (RadioInterface::computeSlotTimeMsec).
    static std::uint32_t slot_time_ms(const meshtastic::LoRaParams& p) noexcept {
        if (!p.bandwidth_hz) return 1;
        const double symbol_ms =
            static_cast<double>(1u << p.spreading_factor) / (p.bandwidth_hz / 1000.0);
        const double cad =
            p.wide ? 4.0 + (2.0 * p.spreading_factor + 3.0) / 32.0 : 2.5;  // max(2.25, 2 + 0.5)
        return static_cast<std::uint32_t>(cad * symbol_ms + 7.6);
    }
    // Stock CWsize: Arduino map(snr, -20, 10, CWmin, CWmax), integer, unclamped.
    static int cw_size(int snr) noexcept { return (snr + 20) * (cw_max - cw_min) / 30 + cw_min; }
    std::uint32_t slot_ms() const noexcept { return slot_ms_; }
    const meshtastic::LoRaParams& params() const noexcept { return params_; }
    const NodeConfig& config() const noexcept { return cfg_; }
    const Stats& stats() const noexcept { return stats_; }

    // Queues text for one node (direct, acknowledged) or for everyone on the
    // channel (to = broadcast). `id` is the Meshtastic packet id; retries of
    // the same message must reuse it so receivers drop duplicates.
    // A line that tells a meeting point goes as a waypoint, so that the phone
    // apps put it on their maps; `until` is when they may forget it (0: never).
    bool send_text(std::uint32_t to, const char* text, std::uint32_t id, std::uint32_t token,
                   std::uint32_t until = 0) noexcept {
        if (!running_ || !text || !*text || !id || !token) return false;
        if (to != meshtastic::broadcast && !valid_node(to)) return false;
        meshtastic::Data d{};
        std::uint8_t point[meshtastic::waypoint_max];
        places::Meeting m{};
        if (places::read_meeting(text, m)) {
            d.portnum = meshtastic::port_waypoint;
            d.payload = point;
            d.payload_size = meshtastic::encode_waypoint(m, cfg_.node, until, point, sizeof point);
        } else {
            d.portnum = meshtastic::port_text;
            d.payload = reinterpret_cast<const std::uint8_t*>(text);
            d.payload_size = std::strlen(text);
        }
        const bool direct = to != meshtastic::broadcast;
        return enqueue(to, d, id, token, true, false, direct && cfg_.pki);
    }

    // Asks which way packets to `node` take and come back; `traced` follows.
    // False when not running, for ourselves, or too soon after the last one.
    bool trace(std::uint32_t node) noexcept {
        if (!running_ || !valid_node(node) || node == cfg_.node || trace_wait_ms()) return false;
        meshtastic::Data d{};
        d.portnum = meshtastic::port_traceroute;
        d.want_response = true;
        const auto id = fresh_id();
        if (!enqueue(node, d, id, trace_token, true, false)) return false;
        trace_ = Trace{Trace::State::waiting, node, id, now_};
        return true;
    }
    const Trace& tracing() const noexcept { return trace_; }
    // Until the next trace may start.
    std::uint64_t trace_wait_ms() const noexcept {
        if (trace_.state == Trace::State::none || now_ >= trace_.at + trace_gap_ms) return 0;
        return trace_.at + trace_gap_ms - now_;
    }

    // Where this device is, for one person, sealed with their key and never
    // sent otherwise, or for everyone on the channel (v0.1.255). Without a
    // token nobody waits for the answer.
    bool send_position(std::uint32_t to, const meshtastic::Position& p,
                       std::uint32_t token) noexcept {
        const bool direct = to != meshtastic::broadcast;
        if (!running_ || !p.at.valid() || !p.bits) return false;
        if (direct && (!valid_node(to) || to == cfg_.node || !cfg_.pki)) return false;
        std::uint8_t out[meshtastic::position_max];
        meshtastic::Data d{};
        d.portnum = meshtastic::port_position;
        d.payload = out;
        d.payload_size = meshtastic::encode_position(p, out, sizeof out);
        return d.payload_size &&
               enqueue(to, d, fresh_id(), token, token != 0 && direct, false, direct);
    }
    // Asks a person's device where it is. Stock devices answer by themselves
    // as their owner has set it; ours asks its owner.
    bool ask_position(std::uint32_t to) noexcept {
        if (!running_ || !valid_node(to) || to == cfg_.node) return false;
        meshtastic::Data d{};
        d.portnum = meshtastic::port_position;
        d.want_response = true;
        return enqueue(to, d, fresh_id(), 0, false, false, cfg_.pki);
    }
    // Somebody's place as it came in, or their question for ours, in order.
    struct PlaceHeard {
        std::uint32_t from{};
        meshtastic::Position position{};
        bool asked{};  // they want to know where we are
    };
    std::optional<PlaceHeard> take_place() noexcept {
        if (!places_size_) return {};
        const auto first = places_[0];
        for (std::size_t i = 1; i < places_size_; ++i)
            places_[i - 1] = places_[i];
        --places_size_;
        return first;
    }

    void service(std::uint64_t now) noexcept {
        now_ = now;
        if (!running_) return;
        collect_pki();
        LoRaRadio::Frame f{};
        for (unsigned i = 0; i < 4; ++i) {
            const auto e = radio_.poll(f);
            if (e == LoRaRadio::Event::none) break;
            if (e == LoRaRadio::Event::received)
                hear(f);
            else if (e == LoRaRadio::Event::tx_done)
                transmitted(true);
            else if (e == LoRaRadio::Event::tx_failed)
                transmitted(false);
            else if (e == LoRaRadio::Event::fault) {
                stop();
                return;
            }
        }
        // Texts on their way: repeat those nobody passed on, give up on those
        // nobody answered.
        for (std::size_t i = 0; i < queued_;) {
            auto& q = queue_[i];
            if (q.sent && !q.heard && q.tries < text_tries && now_ >= q.repeat_at) {
                q.sent = false;
                q.not_before = now_ + jitter(600);
            } else if (q.sent && now_ >= q.ack_deadline) {
                emit_failed(q.token, q.id, Failure::no_ack);
                drop(i);
                continue;
            }
            ++i;
        }
        if (now_ >= next_info_) {
            announce(meshtastic::broadcast, false);
            next_info_ = now_ + info_interval_ms;
        }
        if (!transmitting_) transmit_next();
    }

    // Sends this node's info to everyone at the next service (v0.1.233,
    // "Announce me now").
    void announce_now() noexcept {
        if (running_) next_info_ = now_;
    }

    // The time a device with GPS sent with its position (v0.1.253), once.
    struct TimeHeard {
        std::uint32_t from{}, utc{};
    };
    std::optional<TimeHeard> take_time() noexcept {
        const auto t = time_;
        time_ = {};
        return t.utc ? std::optional<TimeHeard>{t} : std::nullopt;
    }
    bool poll(Event& out) noexcept {
        if (!events_size_) return false;
        out = events_[0];
        for (std::size_t i = 1; i < events_size_; ++i)
            events_[i - 1] = events_[i];
        --events_size_;
        return true;
    }

    // Test visibility: airtime used in the current hour, microseconds.
    std::uint64_t airtime_used_us() const noexcept { return airtime_.used(now_); }

private:
    // One queued transmission. Own packets keep their Data and are encrypted
    // when they go out (channel key, or the receiver's key once known);
    // relays keep the frame exactly as heard.
    struct Outgoing {
        std::array<std::uint8_t, meshtastic::max_frame> frame{};
        std::size_t size{};
        meshtastic::Header header{};
        std::uint32_t portnum{}, request_id{};
        bool want_response{};
        std::array<std::uint8_t, meshtastic::max_payload> payload{};
        std::size_t payload_size{};
        std::uint32_t token{}, id{}, to{}, from{};
        bool want_ack{}, sent{}, relay{}, pki{}, retried{};
        // Own text: times on the air, and whether someone passed it on.
        std::uint8_t tries{};
        bool heard{};
        // Relay: copies from others heard and how many make ours unnecessary
        // (0: named as the next hop, always goes).
        std::uint8_t copies{}, enough{};
        std::uint64_t not_before{}, ack_deadline{}, key_deadline{}, repeat_at{};
        meshtastic::Data data() const noexcept {
            meshtastic::Data d{};
            d.portnum = portnum;
            d.payload = payload.data();
            d.payload_size = payload_size;
            d.request_id = request_id;
            d.want_response = want_response;
            return d;
        }
    };
    // Airtime per minute for the last hour (60 buckets).
    enum class Shared : std::uint8_t { unknown, ready, bad, busy };
    // A pair key made on the worker (v0.1.235).
    struct PkiJob final : Job {
        x25519::Key ours{}, theirs{};
        std::optional<meshtastic::PkiKey> out{};
        std::uint32_t node{}, epoch{};
        void run() noexcept override { out = meshtastic::pki_key(ours, theirs); }
    };
    // A private packet that came before its pair key was ready.
    struct Kept {
        bool used{};
        LoRaRadio::Frame frame{};
        std::uint64_t at{};
    };
    static constexpr std::size_t kept_capacity = 2;
    static constexpr std::uint64_t kept_ms = 10000;
    // What we answered to packets for us, to answer again when they are repeated.
    struct Receipt {
        std::uint32_t from{}, id{};
        std::uint64_t at{};
        std::uint32_t reason{};
        bool pki{};
        std::uint8_t hops{};
    };
    struct Peer {
        std::uint32_t node{};
        bool has_key{};
        x25519::Key key{};
        Shared shared_state{};
        meshtastic::PkiKey shared{};
        std::uint64_t last_request{}, last_info{};
        bool requested{}, informed{};
        bool here{};  // the last we heard of them was on the channel we are on
        std::uint32_t used{};
    };

    std::uint32_t jitter(std::uint32_t max_ms) noexcept {
        // xorshift seeded from the node number and time; contention spreading
        // and nonce variety only (uniqueness, not secrecy).
        rng_ ^= static_cast<std::uint32_t>(now_) ^ cfg_.node;
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return max_ms ? rng_ % max_ms : 0;
    }

    // ---- peers and keys ----------------------------------------------------------
    const Peer* find(std::uint32_t node) const noexcept {
        for (const auto& p : peers_)
            if (p.node == node && node) return &p;
        return nullptr;
    }
    Peer* find(std::uint32_t node) noexcept {
        return const_cast<Peer*>(static_cast<const Node*>(this)->find(node));
    }
    // The entry for this node, taking the least recently used one if new.
    Peer& peer(std::uint32_t node) noexcept {
        Peer* p = find(node);
        if (!p) {
            // Free slot first, then the oldest entry without a key, and only
            // then the oldest keyed one (keys are what must survive).
            p = nullptr;
            for (auto& q : peers_)
                if (!q.node) {
                    p = &q;
                    break;
                }
            if (!p)
                for (auto& q : peers_)
                    if (!q.has_key && (!p || q.used < p->used)) p = &q;
            if (!p) {
                p = &peers_[0];
                for (auto& q : peers_)
                    if (q.used < p->used) p = &q;
            }
            *p = Peer{};
            p->node = node;
        }
        p->used = ++use_clock_;
        return *p;
    }
    void learn_key(std::uint32_t node, const x25519::Key& key) noexcept {
        if (!cfg_.pki || key == public_key_ || x25519::is_zero(key))
            return;  // our own key is never theirs
        auto& p = peer(node);
        if (p.has_key) {
            if (p.key != key) ++stats_.key_mismatches;  // first key heard is kept
            return;
        }
        p.has_key = true;
        p.key = key;
        p.shared_state = Shared::unknown;
        ++key_epoch_;
    }
    // The pair key with this node if made. Otherwise it is asked of the
    // worker and null comes back until it is done (senders already wait for
    // keys; receivers keep the packet).
    const meshtastic::PkiKey* shared_key(std::uint32_t node) noexcept {
        Peer* p = find(node);
        if (!cfg_.pki || !p || !p->has_key) return nullptr;
        if (p->shared_state == Shared::unknown && pki_job_.idle()) {
            pki_job_.ours = cfg_.private_key;
            pki_job_.theirs = p->key;
            pki_job_.node = node;
            pki_job_.epoch = pki_epoch_;
            if (worker_->submit(pki_job_)) {
                p->shared_state = Shared::busy;
                collect_pki();  // the inline worker is already done
            }
        }
        p->used = ++use_clock_;
        return p->shared_state == Shared::ready ? &p->shared : nullptr;
    }
    bool key_pending(std::uint32_t node) noexcept {
        Peer* p = find(node);
        return cfg_.pki && p && p->has_key &&
               (p->shared_state == Shared::unknown || p->shared_state == Shared::busy);
    }
    void collect_pki() noexcept {
        if (pki_job_.done()) {
            if (pki_job_.epoch == pki_epoch_)
                if (Peer* p = find(pki_job_.node); p && p->has_key && p->key == pki_job_.theirs) {
                    p->shared_state = pki_job_.out ? Shared::ready : Shared::bad;
                    if (pki_job_.out) p->shared = *pki_job_.out;
                }
            pki_job_.reset();
        }
        // Kept packets are read once their key is settled, or after ten seconds.
        for (auto& k : kept_) {
            if (!k.used) continue;
            const auto h = meshtastic::get_header(k.frame.data.data());
            if (key_pending(h.from) && now_ < k.at + kept_ms) {
                (void)shared_key(h.from);  // asks again if the worker was full
                continue;
            }
            k.used = false;
            reading_kept_ = true;
            hear(k.frame);
            reading_kept_ = false;
        }
    }
    // Asks a node for its node info (and sends ours), at most once per gap.
    void request_key(std::uint32_t node) noexcept {
        if (!cfg_.pki || !valid_node(node)) return;
        auto& p = peer(node);
        if (p.requested && now_ - p.last_request < key_request_gap_ms) return;
        p.requested = true;
        p.last_request = now_;
        ++stats_.key_requests;
        announce(node, true);
    }

    // ---- queue ----------------------------------------------------------------
    bool enqueue(std::uint32_t to, const meshtastic::Data& d, std::uint32_t id, std::uint32_t token,
                 bool want_ack, bool priority, bool pki = false,
                 std::uint8_t hops = meshtastic::default_hop_limit) noexcept {
        if (queued_ == queue_capacity && !make_room()) return false;
        for (std::size_t i = 0; i < queued_; ++i)
            if (token && queue_[i].token == token) return false;
        if (d.payload_size > meshtastic::max_payload || (d.payload_size && !d.payload))
            return false;
        const auto size = meshtastic::data_size(d);
        if (size > meshtastic::max_payload) return false;
        // Built in place: an Outgoing is about 560 bytes, too much for the
        // stack of the task that also runs X25519.
        std::size_t at = queued_;
        if (priority) {
            for (std::size_t i = queued_; i > 0; --i)
                queue_[i] = queue_[i - 1];
            at = 0;
            if (transmitting_) ++sending_;
        }
        ++queued_;
        Outgoing& o = queue_[at];
        reset(o);
        o.header.to = to;
        o.header.from = cfg_.node;
        o.header.id = id;
        o.header.flags = meshtastic::flags(hops, want_ack);
        o.header.relay = last_byte(cfg_.node);
        o.portnum = d.portnum;
        o.request_id = d.request_id;
        o.want_response = d.want_response;
        if (d.payload_size) std::memcpy(o.payload.data(), d.payload, d.payload_size);
        o.payload_size = d.payload_size;
        // Too long to also carry the tag and extra nonce: channel key only.
        o.pki = pki && size <= meshtastic::pki_max_data;
        o.token = token;
        o.id = id;
        o.to = to;
        o.want_ack = want_ack;
        o.not_before = now_ + jitter(600);
        if (o.pki && !shared_key(to)) {
            o.key_deadline = now_ + key_wait_ms;
            if (!knows_key(to)) request_key(to);  // may queue our node info behind this message
        }
        return true;
    }
    // Encrypts an own packet: the receiver's key when known, else the
    // channel key. Relays are already complete.
    bool build(Outgoing& q) noexcept {
        if (q.relay) return true;
        const auto d = q.data();
        if (q.pki)
            if (const auto* k = shared_key(q.to)) {
                q.size = meshtastic::build_pki(q.header, d, *k, jitter(0xffffffffu) | 1u,
                                               q.frame.data(), q.frame.size());
                if (q.size) ++stats_.pki_sent;
                return q.size != 0;
            }
        q.size = meshtastic::build(q.header, d, cfg_.channel, cfg_.settings.preset, q.frame.data(),
                                   q.frame.size());
        return q.size != 0;
    }

    // Frees a place for an own packet: a relay that has not started, else a
    // channel message that was on the air and only waits to be repeated.
    bool make_room() noexcept {
        for (std::size_t i = queued_; i > 0; --i) {
            const auto j = i - 1;
            if (queue_[j].relay && !on_air(j)) {
                drop(j);
                ++stats_.relays_skipped;
                return true;
            }
        }
        for (std::size_t i = 0; i < queued_; ++i)
            if (queue_[i].tries && queue_[i].to == meshtastic::broadcast && !on_air(i)) {
                drop(i);
                return true;
            }
        return false;
    }
    bool on_air(std::size_t i) const noexcept { return transmitting_ && sending_ == i; }
    void drop_relays() noexcept {
        for (std::size_t i = 0; i < queued_;) {
            if (queue_[i].relay && !on_air(i))
                drop(i);
            else
                ++i;
        }
    }

    // ---- passing on what others send ---------------------------------------------
    std::size_t relays_queued() const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < queued_; ++i)
            n += queue_[i].relay ? 1 : 0;
        return n;
    }
    // Our relay of this packet still in the queue, or queued_.
    std::size_t waiting_relay(std::uint32_t from, std::uint32_t id) const noexcept {
        std::size_t i = 0;
        while (i < queued_ && !(queue_[i].relay && queue_[i].from == from && queue_[i].id == id))
            ++i;
        return i;
    }
    // More than one device passing a packet on helps a text on a quiet
    // channel and hurts everyone on a busy one.
    bool channel_crowded() const noexcept {
        return channel_use_.used(now_) > busy_channel_percent * 600000ull ||
               airtime_.used(now_) > busy_sending_percent * 36000000ull;
    }
    // How many copies from others make ours unnecessary: two for a text or a
    // private message, else one. Without the key only the address tells.
    static std::uint8_t copies_enough(const meshtastic::Header& h,
                                      const meshtastic::Data* read) noexcept {
        if (read) return read->portnum == meshtastic::port_text ? 2 : 1;
        return h.to != meshtastic::broadcast ? 2 : 1;
    }
    // The heard frame again, with one hop less and this node as relay.
    void relay(const LoRaRadio::Frame& f, const meshtastic::Header& h, Heard& known) noexcept {
        if (!cfg_.relay || relay_held_ || h.hop_limit() == 0 || h.to == cfg_.node || !h.id) return;
        // Next-hop routing (Meshtastic 2.6): a packet meant for one relay is
        // left to it; 0 means "no preference" and floods.
        const auto mine = last_byte(cfg_.node);
        if (h.next_hop && h.next_hop != mine) return;
        if (relays_queued() >= relay_capacity || queued_ == queue_capacity) {
            ++stats_.relays_skipped;
            return;
        }
        Outgoing& o = queue_[queued_++];
        reset(o);
        std::memcpy(o.frame.data(), f.data.data(), f.size);
        o.size = f.size;
        if (known.trace) join_trace(f, h, o);
        o.frame[12] =
            static_cast<std::uint8_t>((f.data[12] & ~0x07u) | ((h.hop_limit() - 1) & 0x07u));
        o.frame[14] = 0;  // no next-hop preference: we learn no routes (stock NextHopRouter)
        o.frame[15] = mine;
        o.id = h.id;
        o.to = h.to;
        o.from = h.from;
        o.relay = true;
        o.enough = h.next_hop ? 0 : known.enough;
        known.add(mine);
        // As a stock client: after the routers' window (2 x CWmax slots),
        // a random number of slots below 2^CWsize; a weaker signal (probably
        // farther away) gives a smaller window, so it repeats sooner.
        int cw = cw_size(f.snr_db);
        if (cw < 0) cw = 0;
        if (cw > 16) cw = 16;
        o.not_before = now_ + 2u * cw_max * slot_ms_ + std::uint64_t{jitter(1u << cw)} * slot_ms_;
    }
    // One more copy of a packet we have met.
    void hear_again(const LoRaRadio::Frame& f, const meshtastic::Header& h, Heard& known) noexcept {
        const auto mine = last_byte(cfg_.node);
        const auto i = waiting_relay(h.from, h.id);
        const bool waiting = i < queued_ && !on_air(i);
        const bool more_hops = h.hop_limit() > known.best;
        // The relay that had named another one as next hop asks everyone now,
        // and neither that one nor we have passed it on.
        const bool asks_all = known.next_hop && known.next_hop != mine && !h.next_hop &&
                              known.has(h.relay) && !known.has(mine) && !known.has(known.next_hop);
        if (more_hops) known.best = h.hop_limit();
        known.add(h.relay);
        if (h.to == cfg_.node) {
            if (known.unread && cfg_.pki && shared_key(h.from))
                read(f, h, known);  // their key has come since
            else if (known.trace)
                answer_trace_again(f, h);
            else if (h.want_ack())
                acknowledge_again(h);
            return;
        }
        if (waiting && more_hops) {  // it gets farther than the one we hold
            drop(i);
            relay(f, h, known);
        } else if (asks_all || h.direct()) {
            if (i == queued_) relay(f, h, known);
        } else if (waiting && queue_[i].enough) {
            if (++queue_[i].copies < queue_[i].enough && !channel_crowded()) return;
            drop(i);
            ++stats_.relays_cancelled;
        }
    }
    // ---- trace route ---------------------------------------------------------------
    // Writes us down in a trace we pass on. All other packets travel as they
    // were heard. Encrypted again under the sender's packet number, as stock
    // does, so someone without the channel key who records two hops can compare
    // them: it tells no more than the addresses every packet shows. Unchanged
    // when it cannot be read or would grow too long; the next one marks a gap.
    void join_trace(const LoRaRadio::Frame& f, const meshtastic::Header& h, Outgoing& o) noexcept {
        meshtastic::Parsed p;
        if (!meshtastic::parse(f.data.data(), f.size, cfg_.channel, cfg_.settings.preset, p))
            return;
        auto r = meshtastic::decode_route(p.data.payload, p.data.payload_size);
        if (!r) return;
        (p.data.request_id ? r->back : r->there).step(h.hops_used(), f.snr_db, cfg_.node);
        std::uint8_t list[meshtastic::route_bytes_max];
        p.data.payload = list;
        p.data.payload_size = meshtastic::encode_route(*r, list, sizeof list);
        const auto n = meshtastic::build(h, p.data, cfg_.channel, cfg_.settings.preset,
                                         o.frame.data(), o.frame.size());
        if (n) {
            o.size = n;
            ++stats_.traces_joined;
        } else {
            std::memcpy(o.frame.data(), f.data.data(), f.size);
        }
    }
    // Someone asks for the way to us: the list as it arrived, with how well we
    // heard the last one, goes back.
    void answer_trace(const LoRaRadio::Frame& f, const meshtastic::Header& h,
                      const meshtastic::Data& asked) noexcept {
        auto r = meshtastic::decode_route(asked.payload, asked.payload_size);
        if (!r) return;
        r->there.step(h.hops_used(), f.snr_db, 0);
        std::uint8_t list[meshtastic::route_bytes_max];
        meshtastic::Data d{};
        d.portnum = meshtastic::port_traceroute;
        d.payload = list;
        d.payload_size = meshtastic::encode_route(*r, list, sizeof list);
        d.request_id = h.id;
        if (enqueue(h.from, d, fresh_id(), 0, false, true, false, answer_hops(h)))
            ++stats_.traces_answered;
    }
    // The question again: our answer was lost.
    void answer_trace_again(const LoRaRadio::Frame& f, const meshtastic::Header& h) noexcept {
        if (!receipt_due(h)) return;
        meshtastic::Parsed p;
        if (meshtastic::parse(f.data.data(), f.size, cfg_.channel, cfg_.settings.preset, p) &&
            p.data.want_response)
            answer_trace(f, h, p.data);
    }
    // The answer to our own question.
    void traced(const LoRaRadio::Frame& f, const meshtastic::Header& h,
                const meshtastic::Data& d) noexcept {
        if (trace_.state != Trace::State::waiting || d.request_id != trace_.id ||
            h.from != trace_.node)
            return;
        auto r = meshtastic::decode_route(d.payload, d.payload_size);
        if (!r) return;
        r->back.step(h.hops_used(), f.snr_db, 0);
        trace_.route = *r;
        for (std::size_t i = 0; i < queued_; ++i)
            if (queue_[i].token == trace_token) {
                if (on_air(i))
                    queue_[i].token = 0;
                else
                    drop(i);
                break;
            }
        settle_trace(Trace::State::known);
    }
    void settle_trace(typename Trace::State s) noexcept {
        if (trace_.state != Trace::State::waiting) return;
        trace_.state = s;
        push(Event{EventKind::traced, trace_.node, cfg_.node});
    }

    // The receiver's answer to a packet: passing the packet on is pointless.
    void answered(const meshtastic::Header& h, std::uint32_t request_id) noexcept {
        const auto i = waiting_relay(h.to, request_id);
        if (i == queued_ || queue_[i].to != h.from || on_air(i)) return;
        if (auto* known = history_.find(h.to, request_id)) known->remove(last_byte(cfg_.node));
        drop(i);
        ++stats_.relays_cancelled;
    }
    // Our own packet came back: someone is passing it on. No need to repeat it.
    void passed_on(const meshtastic::Header& h) noexcept {
        for (auto& e : echoes_)
            if (e.token && e.id == h.id) {
                ++stats_.passed_on;
                push(Event{EventKind::passed_on, cfg_.node, h.to, e.token, h.id});
                e.token = 0;
            }
        for (std::size_t i = 0; i < queued_; ++i) {
            auto& q = queue_[i];
            if (q.relay || !q.tries || q.id != h.id || on_air(i)) continue;
            if (q.to == meshtastic::broadcast) {
                drop(i);
            } else {
                q.heard = q.sent = true;  // now the answer has a longer way back
                if (q.ack_deadline < now_ + ack_timeout_ms) q.ack_deadline = now_ + ack_timeout_ms;
            }
            return;
        }
    }
    // How long to listen for someone passing a packet on before it is sent
    // again (stock getRetransmissionMsec on a quiet channel).
    std::uint64_t repeat_wait_ms(std::size_t size) const noexcept {
        const std::uint32_t slots = (1u << cw_min) + 2u * cw_max + (1u << ((cw_max + cw_min) / 2));
        return 2 * meshtastic::airtime_us(params_, size) / 1000u + std::uint64_t{slots} * slot_ms_ +
               4500;
    }
    // Hops for an answer: as many as the question used, plus two in case the
    // way back is longer (stock getHopLimitForResponse).
    static std::uint8_t answer_hops(const meshtastic::Header& h) noexcept {
        const int used = h.hops_used();
        if (used > meshtastic::default_hop_limit) return static_cast<std::uint8_t>(used);
        if (used >= 0 && used + 2 < meshtastic::default_hop_limit)
            return static_cast<std::uint8_t>(used + 2);
        return meshtastic::default_hop_limit;
    }

    // The packet on the air is known by its place in the queue, so both this
    // and a priority insert move `sending_` along (v0.1.244: they did not, and
    // the next packet in line was taken for the one just sent and lost).
    void drop(std::size_t i) noexcept {
        for (std::size_t j = i + 1; j < queued_; ++j)
            queue_[j - 1] = queue_[j];
        --queued_;
        if (transmitting_ && sending_ > i) --sending_;
    }

    void transmit_next() noexcept {
        for (std::size_t i = 0; i < queued_; ++i) {
            auto& q = queue_[i];
            if (q.sent || now_ < q.not_before) continue;
            // A private message waits for the receiver's key. Stock refuses
            // channel-encrypted text DMs (2.7.15+), so without a key it fails.
            if (q.pki && !q.tries && !shared_key(q.to)) {
                if (now_ < q.key_deadline) continue;
                if (q.token) emit_failed(q.token, q.id, Failure::no_key);
                drop(i);
                return;
            }
            if (!q.tries && !build(q)) {  // a repeat is the same frame
                if (q.token) emit_failed(q.token, q.id, Failure::rejected);
                drop(i);
                return;
            }
            const auto cost = meshtastic::airtime_us(params_, q.size);
            // Relaying for others may use half of the hour's allowance.
            const std::uint32_t duty = params_.duty_permille;
            if (duty < 1000 && !airtime_.allows(now_, cost, q.relay ? duty / 2 : duty)) {
                if (q.tries) {  // it was on the air once: no more repeats, wait for the answer
                    q.sent = true;
                    q.tries = text_tries;
                    return;
                }
                if (q.token) emit_failed(q.token, q.id, Failure::busy);
                if (q.relay) ++stats_.relays_skipped;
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
            airtime_.add(now_, cost);
            channel_use_.add(now_, cost);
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
        if (q.relay) {
            ++stats_.relayed;
            drop(sending_);
            return;
        }
        ++stats_.sent;
        const bool everyone = q.to == meshtastic::broadcast;
        if (q.want_ack && (everyone || q.token)) {
            const auto wait = repeat_wait_ms(q.size);
            if (q.tries++) {
                ++stats_.repeats;
            } else {
                q.ack_deadline = now_ + std::max<std::uint64_t>(ack_timeout_ms, 3 * wait);
                echoes_[next_echo_] = Echo{q.id, q.token};
                next_echo_ = (next_echo_ + 1) % echoes_.size();
                // Nobody confirms a channel message: it is out, that is all.
                if (everyone && q.token) {
                    push(Event{EventKind::delivered, cfg_.node, q.to, q.token, q.id});
                    q.token = 0;
                }
            }
            q.sent = true;
            q.repeat_at = now_ + wait;
            if (!everyone || q.tries < text_tries) return;
        }
        drop(sending_);
    }

    void hear(const LoRaRadio::Frame& f) noexcept {
        if (f.size <= meshtastic::header_size || f.size > meshtastic::max_frame) {
            ++stats_.ignored;
            return;
        }
        const auto h = meshtastic::get_header(f.data.data());
        if (!reading_kept_) {
            // While someone else sends, no answer can come in: wait longer.
            const auto air = meshtastic::airtime_us(params_, f.size);
            channel_use_.add(now_, air);
            for (std::size_t i = 0; i < queued_; ++i) {
                queue_[i].repeat_at += air / 1000u;
                queue_[i].ack_deadline += air / 1000u;
            }
        }
        if (h.from == cfg_.node) {
            passed_on(h);
            return;
        }
        if (!valid_node(h.from)) return;
        // A private packet for us whose pair key the worker is still making:
        // keep it (before the duplicate check) and read it when the key is ready.
        if (!reading_kept_ && cfg_.pki && h.to == cfg_.node &&
            meshtastic::maybe_pki(f.data.data(), f.size) && !shared_key(h.from) &&
            key_pending(h.from)) {
            Kept* slot = &kept_[0];
            for (auto& k : kept_) {
                if (!k.used) {
                    slot = &k;
                    break;
                }
                if (k.at < slot->at) slot = &k;
            }
            *slot = Kept{true, f, now_};
            ++stats_.pki_kept;
            return;
        }
        if (auto* known = history_.find(h.from, h.id))
            hear_again(f, h, *known);
        else
            read(f, h, history_.add(h));
    }
    void read(const LoRaRadio::Frame& f, const meshtastic::Header& h, Heard& known) noexcept {
        // A private message for us first (channel hash 0), then the channel.
        const bool refused = known.unread;  // when it came first
        meshtastic::Parsed p;
        bool ok = false, pki_unknown = false;
        if (cfg_.pki && h.to == cfg_.node && meshtastic::maybe_pki(f.data.data(), f.size)) {
            if (const auto* k = shared_key(h.from))
                ok = meshtastic::parse_pki(f.data.data(), f.size, *k, p);
            else
                pki_unknown = !knows_key(h.from);
        }
        if (!ok)
            ok = meshtastic::parse(f.data.data(), f.size, cfg_.channel, cfg_.settings.preset, p);
        if (!ok) {
            if (pki_unknown) {
                // They wrote to us privately but we lack their key: say so,
                // and ask for it (Meshtastic's sender then resends its info).
                ++stats_.key_naks;
                answer(h, meshtastic::routing_pki_unknown_pubkey, false, answer_hops(h));
                request_key(h.from);
            }
            known.unread = h.to == cfg_.node;
            if (h.channel) heard_here(h.from, false);  // on another one now, or on that too
            ++stats_.ignored;
            known.enough = copies_enough(h, nullptr);
            relay(f, h, known);
            return;
        }
        known.unread = false;
        ++stats_.received;
        if (p.pki)
            ++stats_.pki_received;
        else
            heard_here(h.from, true);
        stats_.last_rssi = f.rssi_dbm;
        stats_.last_snr = f.snr_db;
        const auto& d = p.data;
        const bool to_me = h.to == cfg_.node;
        if (d.request_id && !to_me) answered(h, d.request_id);
        known.enough = copies_enough(h, &d);
        known.trace = d.portnum == meshtastic::port_traceroute && !p.pki;
        relay(f, h, known);
        if (h.to != meshtastic::broadcast && !to_me) return;  // someone else's direct message
        push(Event{
            EventKind::heard, h.from, h.to, 0, h.id, Failure::none, {}, {}, f.rssi_dbm, f.snr_db});
        if (cfg_.pki && to_me && !p.pki && d.portnum == meshtastic::port_text) {
            ++stats_.legacy_refused;  // stock "Rejecting legacy DM" (CVE-2025-53627): no event, no
                                      // ACK
            return;
        }
        // A question answered with our node info needs no receipt as well.
        bool replied = d.portnum == meshtastic::port_nodeinfo && d.want_response && answer_info(h);
        if (known.trace && d.want_response && !d.request_id && (to_me || h.direct())) {
            note_receipt(h, 0, false, 0);
            answer_trace(f, h, d);
            replied = true;
        } else if (known.trace && d.request_id && to_me) {
            traced(f, h, d);
        }
        if (to_me && !replied) confirm(h, d, p.pki);
        places::Meeting m{};
        const bool meeting = d.portnum == meshtastic::port_waypoint &&
                             meshtastic::decode_waypoint(d.payload, d.payload_size, m);
        if (meeting || (d.portnum == meshtastic::port_text && d.payload_size)) {
            Event e{EventKind::text, h.from, h.to, 0, h.id};
            if (meeting)
                places::write_meeting(m, e.text.chars.data(), e.text.chars.size());
            else
                meshtastic::assign_lossy(e.text, d.payload, d.payload_size);
            e.rssi_dbm = f.rssi_dbm;
            e.snr_db = f.snr_db;
            e.pki = p.pki;
            if (!(to_me && p.pki && told_before(h.from, e.text.view(), refused))) push(e);
        } else if (d.portnum == meshtastic::port_nodeinfo) {
            if (const auto u = meshtastic::decode_user(d.payload, d.payload_size)) {
                if (u->has_public_key) learn_key(h.from, u->public_key);
                if (!p.pki) heard_here(h.from, true);  // the first time they are known only now
                Event e{EventKind::user, h.from, h.to, 0, h.id};
                e.user = *u;
                push(e);
            }
        } else if (d.portnum == meshtastic::port_position) {
            meshtastic::Position at{};
            if (meshtastic::decode_position(d.payload, d.payload_size, at)) {
                // The time as stock firmware takes it: from GPS, on the channel.
                if (!p.pki && at.source >= 2 && at.time) time_ = {h.from, at.time};
                const bool asked = to_me && d.want_response && !d.request_id;
                if (at.at.valid() || asked) heard_place({h.from, at, asked});
            }
        } else if (d.portnum == meshtastic::port_routing && to_me && d.request_id) {
            ++stats_.acks;
            const auto reason = meshtastic::decode_routing_error(d.payload, d.payload_size);
            for (std::size_t i = 0; i < queued_; ++i) {
                auto& q = queue_[i];
                // Only the receiver can say what became of a message to them
                // (v0.1.247: anyone's answer with the right number counted).
                if (q.id != d.request_id || !q.want_ack || q.to != h.from) continue;
                if (reason && *reason == 0) {
                    // An ACK proof, when present, must match: a wrong one is
                    // someone with the channel key pretending; keep waiting.
                    Event done{EventKind::delivered, h.from, q.to, q.token, q.id};
                    if (p.pki) {  // sealed with our pair key: proof enough
                        done.proven = true;
                    } else if (q.pki) {
                        std::uint8_t rest[24];
                        std::size_t rest_size = sizeof rest;
                        const auto proof =
                            meshtastic::split_ack_proof(d.payload, d.payload_size, rest, rest_size);
                        if (proof) {
                            const auto* k = shared_key(h.from);
                            if (!k || meshtastic::ack_proof(*k, h.from, h.to, d.request_id, rest,
                                                            rest_size) != *proof) {
                                ++stats_.ack_proofs_bad;
                                break;
                            }
                            done.proven = true;
                            ++stats_.acks_proven;
                        }
                    }
                    push(done);
                } else if (reason && *reason == meshtastic::routing_pki_unknown_pubkey && q.pki &&
                           !q.retried && !(transmitting_ && sending_ == i)) {
                    // They lacked our key: send it, then the message once
                    // more under a new id (theirs marks the old one seen).
                    announce(h.from, false);
                    q.retried = true;
                    q.sent = q.heard = false;
                    q.tries = 0;
                    q.id = q.header.id = fresh_id();
                    q.not_before = now_ + 2000 + jitter(1000);
                    break;
                } else {
                    emit_failed(q.token, q.id,
                                reason && *reason == meshtastic::routing_pki_unknown_pubkey
                                    ? Failure::no_key
                                    : Failure::rejected);
                }
                if (!(transmitting_ && sending_ == i))
                    drop(i);
                else
                    q.token = 0;  // finishing transmission; nothing more to report
                break;
            }
        }
    }

    // Someone whose key we lacked is told so and sends the message again, under
    // another number since stock devices do not read the first one twice. We
    // do, when a copy of it comes round after the key: then the second of the
    // two is the same message (v0.1.251). Any other repeated words are news.
    bool told_before(std::uint32_t from, std::string_view text, bool refused) noexcept {
        std::uint32_t words = 2166136261u;  // FNV-1a
        for (const char c : text)
            words = (words ^ static_cast<std::uint8_t>(c)) * 16777619u;
        for (auto& t : told_)
            if (t.from == from && t.words == words && now_ < t.at + told_ms &&
                (refused || t.refused)) {
                t = Told{};
                return true;
            }
        told_[told_next_] = Told{from, words, now_, refused};
        told_next_ = (told_next_ + 1) % told_.size();
        return false;
    }

    // Confirms a packet for us that asks for it. A text gets a receipt that
    // finds its way back over other devices. A receipt for our own message
    // that wants confirming too (stock sends those) needs only quiet the
    // devices next to us, else they repeat it up to five times.
    void confirm(const meshtastic::Header& h, const meshtastic::Data& d, bool pki) noexcept {
        if (h.want_ack()) {
            if (d.portnum == meshtastic::port_text || !d.request_id)
                answer(h, 0, pki, answer_hops(h));
            else if (h.hops_used() <= 0 || h.next_hop)
                answer(h, 0, pki, 0);
        } else if (h.next_hop == last_byte(cfg_.node) && h.hop_limit()) {
            answer(h, 0, pki, 0);  // the relay that named us waits for a sign
        }
    }
    // On the channel, where the devices on the way learn the route from it, as
    // stock does. But whoever writes privately need not be on our channel, as
    // when one of the two has moved to a private network: they could not read
    // it, and what had arrived was "not delivered" until they sent it again
    // (v0.1.252). Unless we have heard them here it is sealed for them.
    void answer(const meshtastic::Header& h, std::uint32_t reason, bool pki,
                std::uint8_t hops) noexcept {
        note_receipt(h, reason, pki, hops);
        const auto* from = find(h.from);
        acknowledge(h, reason, pki, pki && !(from && from->here), hops);
    }
    void heard_here(std::uint32_t node, bool here) noexcept {
        if (auto* p = find(node)) p->here = here;
    }
    void note_receipt(const meshtastic::Header& h, std::uint32_t reason, bool pki,
                      std::uint8_t hops) noexcept {
        receipts_[next_receipt_] = Receipt{h.from, h.id, now_, reason, pki, hops};
        next_receipt_ = (next_receipt_ + 1) % receipts_.size();
    }
    // They sent a message again that we have: our receipt was lost, or they are
    // no longer on our channel. Stock repeats the receipt too (NextHopRouter);
    // until v0.1.247 we did not, and the message was never confirmed. For a
    // private message the repeat is sealed with the pair key, which they can
    // read on any channel. The first message passed on by relays does not count.
    void acknowledge_again(const meshtastic::Header& h) noexcept {
        if (const auto* r = receipt_due(h)) {
            ++stats_.acks_repeated;
            acknowledge(h, r->reason, r->pki, r->pki, r->hops);
        }
    }
    // What we answered to this packet, if that is long enough ago to do it again.
    const Receipt* receipt_due(const meshtastic::Header& h) noexcept {
        const auto gap = h.direct() ? receipt_gap_ms : relayed_receipt_gap_ms;
        for (auto& r : receipts_)
            if (r.from == h.from && r.id == h.id && now_ - r.at >= gap) {
                r.at = now_;
                return &r;
            }
        return nullptr;
    }
    // A routing reply to `h`: reason 0 acknowledges, anything else refuses. An
    // ACK for a private message carries the proof made with our pair key
    // (firmware 2.8.1+), so nobody else with the channel key can fake it.
    void acknowledge(const meshtastic::Header& h, std::uint32_t reason, bool pki, bool sealed,
                     std::uint8_t hops) noexcept {
        std::uint8_t routing[16];
        auto n = meshtastic::encode_routing_error(reason, routing, sizeof routing);
        const auto* k = pki && !reason ? shared_key(h.from) : nullptr;
        if (k) {
            const auto proof = meshtastic::ack_proof(*k, cfg_.node, h.from, h.id, routing, n);
            n = meshtastic::encode_routing_with_proof(0, proof, routing, sizeof routing);
        }
        meshtastic::Data d{};
        d.portnum = meshtastic::port_routing;
        d.payload = routing;
        d.payload_size = n;
        d.request_id = h.id;
        (void)enqueue(h.from, d, fresh_id(), 0, false, true, sealed && k, hops);
    }

    // A node asked for our node info: reply to it (request_id set, as
    // Meshtastic apps expect), at most once per gap per node.
    bool answer_info(const meshtastic::Header& h) noexcept {
        if (!valid_node(h.from)) return false;
        auto& p = peer(h.from);
        if (p.informed && now_ - p.last_info < info_reply_gap_ms) return false;
        p.informed = true;
        p.last_info = now_;
        announce(h.from, false, h.id, answer_hops(h));
        return true;
    }
    // The newest four, one of each sender.
    void heard_place(const PlaceHeard& p) noexcept {
        std::size_t i = 0;
        while (i < places_size_ && places_[i].from != p.from)
            ++i;
        if (i < places_size_) {
            const bool asked = p.asked || places_[i].asked;
            if (p.position.at.valid()) places_[i] = p;
            places_[i].asked = asked;
            return;
        }
        if (i == places_.size()) (void)take_place();
        places_[places_size_++] = p;
    }
    void announce(std::uint32_t to, bool want_response, std::uint32_t request_id = 0,
                  std::uint8_t hops = meshtastic::default_hop_limit) noexcept {
        std::uint8_t user[120];
        const auto n = meshtastic::encode_user(cfg_.user, user, sizeof user);
        if (!n) return;
        meshtastic::Data d{};
        d.portnum = meshtastic::port_nodeinfo;
        d.payload = user;
        d.payload_size = n;
        d.want_response = want_response;
        d.request_id = request_id;
        (void)enqueue(to, d, fresh_id(), 0, false, false, false, hops);
    }

    std::uint32_t fresh_id() noexcept {
        std::uint32_t id = 0;
        while (!id)
            id = jitter(0xfffffffeu) + 1;
        return id;
    }

    void emit_failed(std::uint32_t token, std::uint32_t id, Failure why) noexcept {
        if (!token) return;
        Event e{EventKind::failed, cfg_.node, 0, token, id};
        e.failure = why;
        push(e);
    }
    void push(const Event& e) noexcept {
        if (e.token == trace_token) {  // a trace is not a message of the app
            if (e.kind == EventKind::delivered) settle_trace(Trace::State::reached);
            if (e.kind == EventKind::failed)
                settle_trace(e.failure == Failure::rejected ? Trace::State::reached
                                                            : Trace::State::silent);
            return;
        }
        if (events_size_ == events_capacity) {
            // Keep delivery results; drop the oldest arrival notice instead.
            for (std::size_t i = 0; i < events_size_; ++i)
                if (events_[i].kind == EventKind::heard) {
                    for (std::size_t j = i + 1; j < events_size_; ++j)
                        events_[j - 1] = events_[j];
                    --events_size_;
                    break;
                }
            if (events_size_ == events_capacity) return;
        }
        events_[events_size_++] = e;
    }

    static constexpr std::uint32_t trace_token = 0xfffffff0u;  // beyond the app's message numbers

    LoRaRadio& radio_;
    NodeConfig cfg_{};
    x25519::Key public_key_{};
    Worker* worker_{&inline_worker()};
    PkiJob pki_job_{};
    std::uint32_t pki_epoch_{};
    std::array<Kept, kept_capacity> kept_{};
    struct Told {
        std::uint32_t from{}, words{};
        std::uint64_t at{};
        bool refused{};  // read late: its second copy is still to come
    };
    static constexpr std::uint64_t told_ms = 90'000;
    std::array<Told, 8> told_{};  // private texts lately
    std::size_t told_next_{};
    bool reading_kept_{};
    meshtastic::LoRaParams params_{};
    bool running_{}, transmitting_{}, relay_held_{};
    std::size_t sending_{};
    std::array<Outgoing, queue_capacity> queue_{};
    std::size_t queued_{};
    AirtimeHour airtime_{};
    ChannelUse channel_use_{};
    History history_{};
    // Own texts on the air, to say when someone passes one on.
    struct Echo {
        std::uint32_t id{}, token{};
    };
    std::array<Echo, 8> echoes_{};
    std::size_t next_echo_{};
    std::array<Receipt, 8> receipts_{};
    std::size_t next_receipt_{};
    Trace trace_{};
    std::array<Peer, peers_capacity> peers_{};
    std::uint32_t use_clock_{}, key_epoch_{}, slot_ms_{1};
    TimeHeard time_{};
    std::array<PlaceHeard, 4> places_{};
    std::size_t places_size_{};
    std::array<Event, events_capacity> events_{};
    std::size_t events_size_{};
    std::uint64_t now_{}, next_info_{};
    std::uint32_t rng_{0x9e3779b9u};
    Stats stats_{};
};

}  // namespace meshable::mesh
