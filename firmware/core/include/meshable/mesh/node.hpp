#pragma once
// A Meshtastic node on one LoRa radio: joins one channel, sends text to a
// node or to everyone on the channel, receives text and node info, answers
// direct messages with acknowledgements and announces its own node info.
//
// Role: "client mute" by default: it never repeats other nodes' packets, so
// it adds no load to the mesh beyond its own messages. With relay on
// (v0.1.221, "Help relay messages") it rebroadcasts the packets it hears the
// Meshtastic way (managed flooding): hop limit minus one, its own relay byte,
// payload untouched, including packets it cannot decrypt (other channels,
// other people's private messages), as Meshtastic's default rebroadcast mode
// does; it waits a random time that is shorter on a weaker signal, and
// cancels when another node repeats the packet first. Relays never displace
// the owner's messages and use at most half of the hourly airtime.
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
// Transmission obeys the region's hourly duty-cycle limit and waits while
// the channel is busy. One owner task calls service(), send_text() and
// poll(); nothing blocks. The first message to a new node costs one X25519
// computation (a few tens of milliseconds on an ESP32-S3); the result is
// kept.
#include "airtime.hpp"
#include "meshtastic.hpp"
#include "recent.hpp"
#include "worker.hpp"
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
    // False when the radio cannot use 2.4 GHz regions (SX1262).
    virtual bool supports_wide() const noexcept { return true; }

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
    enum class EventKind : std::uint8_t { text, user, delivered, failed, heard };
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
            relays_skipped{};
        std::uint32_t pki_sent{}, pki_received{}, key_requests{}, key_mismatches{}, key_naks{},
            legacy_refused{}, pki_kept{};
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
    static constexpr std::size_t queue_capacity = 6, events_capacity = 12, relay_capacity = 2,
                                 peers_capacity = 16;
    // Stock contention window bounds (RadioInterface.h CWmin/CWmax).
    static constexpr int cw_min = 3, cw_max = 8;
    // One learned key, for saving across restarts.
    struct PinnedKey {
        std::uint32_t node{};
        x25519::Key key{};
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
        queued_ = 0;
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
        reading_kept_ = false;
        queue_ = {};
        queued_ = 0;
        sending_ = 0;
        seen_.clear();
        receipts_ = {};
        peers_ = {};
        ++key_epoch_;
        events_ = {};
        events_size_ = 0;
        next_info_ = 0;
        return true;
    }
    bool supports_wide() const noexcept { return radio_.supports_wide(); }
    // Turns relaying on or off without restarting the radio. Off drops any
    // relay still waiting.
    void set_relay(bool on) noexcept {
        if (cfg_.licensed) on = false;
        cfg_.relay = on;
        cfg_.user.role = on ? meshtastic::role_client : meshtastic::role_client_mute;
        if (on) return;
        for (std::size_t i = 0; i < queued_;) {
            if (queue_[i].relay && !(transmitting_ && sending_ == i))
                drop(i);
            else
                ++i;
        }
    }
    bool relaying() const noexcept { return cfg_.relay; }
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
    bool send_text(std::uint32_t to, const char* text, std::uint32_t id,
                   std::uint32_t token) noexcept {
        if (!running_ || !text || !*text || !id || !token) return false;
        if (to != meshtastic::broadcast && !valid_node(to)) return false;
        const auto n = std::strlen(text);
        meshtastic::Data d{};
        d.portnum = meshtastic::port_text;
        d.payload = reinterpret_cast<const std::uint8_t*>(text);
        d.payload_size = n;
        const bool direct = to != meshtastic::broadcast;
        return enqueue(to, d, id, token, direct, false, direct && cfg_.pki);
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
                receive(f);
            else if (e == LoRaRadio::Event::tx_done)
                transmitted(true);
            else if (e == LoRaRadio::Event::tx_failed)
                transmitted(false);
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

    // Sends this node's info to everyone at the next service (v0.1.233,
    // "Announce me now").
    void announce_now() noexcept {
        if (running_) next_info_ = now_;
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
        bool want_ack{}, sent{}, priority{}, relay{}, pki{}, retried{};
        std::uint64_t not_before{}, ack_deadline{}, key_deadline{};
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
    struct Peer {
        std::uint32_t node{};
        bool has_key{};
        x25519::Key key{};
        Shared shared_state{};
        meshtastic::PkiKey shared{};
        std::uint64_t last_request{}, last_info{};
        bool requested{}, informed{};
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
            receive(k.frame);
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
                 bool want_ack, bool priority, bool pki = false) noexcept {
        if (queued_ == queue_capacity && !evict_relay()) return false;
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
        o = Outgoing{};
        o.header.to = to;
        o.header.from = cfg_.node;
        o.header.id = id;
        o.header.flags = meshtastic::flags(meshtastic::default_hop_limit, want_ack);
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
        o.priority = priority;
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

    // Frees a queue slot held by a relay that has not started; false if none.
    bool evict_relay() noexcept {
        for (std::size_t i = queued_; i > 0; --i) {
            const auto j = i - 1;
            if (queue_[j].relay && !(transmitting_ && sending_ == j)) {
                drop(j);
                ++stats_.relays_skipped;
                return true;
            }
        }
        return false;
    }
    std::size_t relays_queued() const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < queued_; ++i)
            n += queue_[i].relay ? 1 : 0;
        return n;
    }
    // The heard frame again, with one hop less and this node as relay.
    void relay(const LoRaRadio::Frame& f, const meshtastic::Header& h) noexcept {
        if (!cfg_.relay || h.hop_limit() == 0 || h.to == cfg_.node) return;
        // Next-hop routing (Meshtastic 2.6): a packet meant for one relay is
        // left to it; 0 means "no preference" and floods.
        const auto mine = last_byte(cfg_.node);
        if (h.next_hop && h.next_hop != mine) return;
        if (f.size <= meshtastic::header_size || f.size > meshtastic::max_frame) return;
        if (relays_queued() >= relay_capacity || queued_ == queue_capacity) {
            ++stats_.relays_skipped;
            return;
        }
        Outgoing& o = queue_[queued_++];
        o = Outgoing{};
        std::memcpy(o.frame.data(), f.data.data(), f.size);
        o.size = f.size;
        o.frame[12] =
            static_cast<std::uint8_t>((f.data[12] & ~0x07u) | ((h.hop_limit() - 1) & 0x07u));
        o.frame[14] = 0;  // no next-hop preference: we learn no routes (stock NextHopRouter)
        o.frame[15] = mine;
        o.id = h.id;
        o.to = h.to;
        o.from = h.from;
        o.relay = true;
        // As a stock client: after the routers' window (2 x CWmax slots),
        // a random number of slots below 2^CWsize; a weaker signal (probably
        // farther away) gives a smaller window, so it repeats sooner.
        int cw = cw_size(f.snr_db);
        if (cw < 0) cw = 0;
        if (cw > 16) cw = 16;
        o.not_before = now_ + 2u * cw_max * slot_ms_ + std::uint64_t{jitter(1u << cw)} * slot_ms_;
    }
    // Someone else repeated it first: ours is no longer needed.
    void cancel_relay(std::uint32_t from, std::uint32_t id) noexcept {
        for (std::size_t i = 0; i < queued_; ++i) {
            const auto& q = queue_[i];
            if (q.relay && q.from == from && q.id == id && !(transmitting_ && sending_ == i)) {
                drop(i);
                ++stats_.relays_cancelled;
                return;
            }
        }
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
            if (q.pki && !q.relay && !shared_key(q.to)) {
                if (now_ < q.key_deadline) continue;
                if (q.token) emit_failed(q.token, q.id, Failure::no_key);
                drop(i);
                return;
            }
            if (!build(q)) {
                if (q.token) emit_failed(q.token, q.id, Failure::rejected);
                drop(i);
                return;
            }
            const auto cost = meshtastic::airtime_us(params_, q.size);
            // Relaying for others may use half of the hour's allowance.
            const std::uint32_t duty = params_.duty_permille;
            if (duty < 1000 && !airtime_.allows(now_, cost, q.relay ? duty / 2 : duty)) {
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
        if (q.want_ack && q.token) {
            q.sent = true;
            q.ack_deadline = now_ + ack_timeout_ms;
            return;
        }
        if (q.token) push(Event{EventKind::delivered, cfg_.node, q.to, q.token, q.id});
        drop(sending_);
    }

    bool seen(std::uint32_t from, std::uint32_t id) noexcept {
        return seen_.seen_or_remember(Seen{from, id});
    }

    void receive(const LoRaRadio::Frame& f) noexcept {
        if (f.size <= meshtastic::header_size || f.size > meshtastic::max_frame) {
            ++stats_.ignored;
            return;
        }
        const auto h = meshtastic::get_header(f.data.data());
        if (h.from == cfg_.node || !valid_node(h.from)) return;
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
        if (seen(h.from, h.id)) {
            cancel_relay(h.from, h.id);
            if (h.to == cfg_.node && h.want_ack()) acknowledge_again(h);
            return;
        }
        // A private message for us first (channel hash 0), then the channel.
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
                refuse(h, meshtastic::routing_pki_unknown_pubkey);
                request_key(h.from);
            }
            ++stats_.ignored;
            relay(f, h);
            return;
        }
        ++stats_.received;
        if (p.pki) ++stats_.pki_received;
        stats_.last_rssi = f.rssi_dbm;
        stats_.last_snr = f.snr_db;
        relay(f, h);
        const bool to_me = h.to == cfg_.node;
        if (h.to != meshtastic::broadcast && !to_me) return;  // someone else's direct message
        push(Event{
            EventKind::heard, h.from, h.to, 0, h.id, Failure::none, {}, {}, f.rssi_dbm, f.snr_db});
        const auto& d = p.data;
        if (cfg_.pki && to_me && !p.pki && d.portnum == meshtastic::port_text) {
            ++stats_.legacy_refused;  // stock "Rejecting legacy DM" (CVE-2025-53627): no event, no
                                      // ACK
            return;
        }
        if (d.portnum == meshtastic::port_text && d.payload_size) {
            Event e{EventKind::text, h.from, h.to, 0, h.id};
            meshtastic::assign_lossy(e.text, d.payload, d.payload_size);
            e.rssi_dbm = f.rssi_dbm;
            e.snr_db = f.snr_db;
            e.pki = p.pki;
            push(e);
            if (to_me && h.want_ack()) {
                receipts_[next_receipt_] = Receipt{h.from, h.id, now_, p.pki};
                next_receipt_ = (next_receipt_ + 1) % receipts_.size();
                acknowledge(h, p.pki, false);
            }
        } else if (d.portnum == meshtastic::port_nodeinfo) {
            if (const auto u = meshtastic::decode_user(d.payload, d.payload_size)) {
                if (u->has_public_key) learn_key(h.from, u->public_key);
                Event e{EventKind::user, h.from, h.to, 0, h.id};
                e.user = *u;
                push(e);
            }
            if (d.want_response) answer_info(h);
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
                    q.sent = false;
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

    // They sent a message again that we have: our receipt was lost, or was on a
    // channel they are not on. Stock repeats the receipt too (NextHopRouter);
    // until v0.1.247 we did not, and the message was never confirmed. For a
    // private message the repeat is sealed with the pair key, which they can
    // read on any channel. The first message passed on by relays does not count.
    void acknowledge_again(const meshtastic::Header& h) noexcept {
        const auto gap = h.direct() ? receipt_gap_ms : relayed_receipt_gap_ms;
        for (auto& r : receipts_)
            if (r.from == h.from && r.id == h.id && now_ - r.at >= gap) {
                r.at = now_;
                ++stats_.acks_repeated;
                acknowledge(h, r.pki, r.pki);
                return;
            }
    }
    // An ACK for a private message carries the proof made with our pair key
    // (firmware 2.8.1+), so nobody else with the channel key can fake it.
    void acknowledge(const meshtastic::Header& h, bool pki, bool sealed) noexcept {
        const auto* k = pki ? shared_key(h.from) : nullptr;
        if (!k) {
            refuse(h, 0);
            return;
        }
        std::uint8_t plain[4];
        const auto pn = meshtastic::encode_routing_error(0, plain, sizeof plain);
        const auto proof = meshtastic::ack_proof(*k, cfg_.node, h.from, h.id, plain, pn);
        std::uint8_t routing[16];
        const auto n = meshtastic::encode_routing_with_proof(0, proof, routing, sizeof routing);
        send_routing(h, routing, n, sealed);
    }
    // A routing reply to `h`: 0 acknowledges, anything else is a NAK.
    void refuse(const meshtastic::Header& h, std::uint32_t reason) noexcept {
        std::uint8_t routing[4];
        const auto n = meshtastic::encode_routing_error(reason, routing, sizeof routing);
        send_routing(h, routing, n);
    }
    void send_routing(const meshtastic::Header& h, const std::uint8_t* routing, std::size_t n,
                      bool sealed = false) noexcept {
        meshtastic::Data d{};
        d.portnum = meshtastic::port_routing;
        d.payload = routing;
        d.payload_size = n;
        d.request_id = h.id;
        (void)enqueue(h.from, d, fresh_id(), 0, false, true, sealed);
    }

    // A node asked for our node info: reply to it (request_id set, as
    // Meshtastic apps expect), at most once per gap per node.
    void answer_info(const meshtastic::Header& h) noexcept {
        if (!valid_node(h.from)) return;
        auto& p = peer(h.from);
        if (p.informed && now_ - p.last_info < info_reply_gap_ms) return;
        p.informed = true;
        p.last_info = now_;
        announce(h.from, false, h.id);
    }
    void announce(std::uint32_t to, bool want_response, std::uint32_t request_id = 0) noexcept {
        std::uint8_t user[120];
        const auto n = meshtastic::encode_user(cfg_.user, user, sizeof user);
        if (!n) return;
        meshtastic::Data d{};
        d.portnum = meshtastic::port_nodeinfo;
        d.payload = user;
        d.payload_size = n;
        d.want_response = want_response;
        d.request_id = request_id;
        (void)enqueue(to, d, fresh_id(), 0, false, false);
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

    struct Seen {
        std::uint32_t from{}, id{};
        bool operator==(const Seen& o) const noexcept { return from == o.from && id == o.id; }
    };

    LoRaRadio& radio_;
    NodeConfig cfg_{};
    x25519::Key public_key_{};
    Worker* worker_{&inline_worker()};
    PkiJob pki_job_{};
    std::uint32_t pki_epoch_{};
    std::array<Kept, kept_capacity> kept_{};
    bool reading_kept_{};
    meshtastic::LoRaParams params_{};
    bool running_{}, transmitting_{};
    std::size_t sending_{};
    std::array<Outgoing, queue_capacity> queue_{};
    std::size_t queued_{};
    AirtimeHour airtime_{};
    Recent<Seen, 64> seen_{};
    // Messages to us that we confirmed, to confirm them again when repeated.
    struct Receipt {
        std::uint32_t from{}, id{};
        std::uint64_t at{};
        bool pki{};
    };
    std::array<Receipt, 8> receipts_{};
    std::size_t next_receipt_{};
    std::array<Peer, peers_capacity> peers_{};
    std::uint32_t use_clock_{}, key_epoch_{}, slot_ms_{1};
    std::array<Event, events_capacity> events_{};
    std::size_t events_size_{};
    std::uint64_t now_{}, next_info_{};
    std::uint32_t rng_{0x9e3779b9u};
    Stats stats_{};
};

}  // namespace meshable::mesh
