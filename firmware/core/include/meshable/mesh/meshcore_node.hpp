#pragma once
// A MeshCore companion node on one LoRa radio (v0.1.232): the same role as
// the MeshCore "companion radio" firmware a phone app talks to, built into
// the device. It announces itself with signed adverts, learns the people it
// hears (chat adverts), sends and receives private messages with
// acknowledgements, learns the route to each person from their path
// returns, and reads and writes the "Public" channel.
//
// Behaviour follows meshcore-dev/MeshCore 0ec908371c9e (BaseChatMesh and
// Mesh, see meshcore.hpp):
//  - Passing on is the repeaters' work; a companion does it only on the
//    frequencies kept for groups without one, and only if the owner wants
//    (v0.1.248; companion_radio repeat_freq_ranges, 0ec9083): floods with its
//    hash added to the path, direct packets when it is the next hop, traces
//    with the signal it heard. Not what it could read as its own, no adverts
//    with a bad signature, no zero-hop control packets, nothing twice.
//  - A message goes direct along the learned route, else by flood. A flood
//    message is answered with a path return that carries the ACK; the
//    sender stores the path and returns its own path directly.
//  - Timeouts: 500 ms + 16 x airtime (flood) or 500 ms + (6 x airtime +
//    250 ms) x (hops + 1) (direct), counted from the end of transmission.
//    Up to three attempts; the last one floods and forgets the route, as
//    the companion app does after a failure.
//  - Adverts from repeaters, rooms and sensors are ignored without checking
//    their signature: this node cannot message them, and a check costs two
//    Ed25519 scalar multiplications. Replayed adverts (timestamp not newer
//    than the last one from that key) are dropped before checking.
//  - Crypto runs on a Worker (v0.1.235, worker.hpp): shared secrets per
//    person, advert signatures and advert checks are jobs, one of each at a
//    time, so the UI loop never waits for them. Messages wait for their
//    person's secret; a private packet that arrives before it is ready is
//    kept (three at most, ten seconds) and read when it is.
//  - The clock: MeshCore timestamps are Unix seconds and receivers reject
//    an advert that is not newer than the last one from the same key. The
//    node continues from the last timestamp it used (saved with the
//    peers) and moves forward to the time in an advert from a person whose
//    clock looks real (a phone app sets it), never backwards. Once the device
//    itself knows the time (v0.1.253, set_time()), only that counts.
//
// Transmit power and duty cycle come from the Meshtastic region data for
// the band that contains the whole MeshCore channel (already reviewed
// values); a channel outside every unlicensed band is refused, so this
// node never transmits anywhere the Meshtastic node could not.
#include "airtime.hpp"
#include "meshcore.hpp"
#include "node.hpp"
#include "recent.hpp"
#include "worker.hpp"
#include "../reset.hpp"
#include <algorithm>

namespace meshable::mesh {

struct CoreConfig {
    contacts::MeshCoreSettings settings{};
    ed25519::PublicKey public_key{};
    ed25519::PrivateKey private_key{};
    contacts::Text<31> name{};
    std::uint32_t clock{};  // last timestamp used (from storage), Unix seconds
    bool relay{};           // pass on what others send, where MeshCore allows it
};

// The radio parameters for these MeshCore settings: frequency, bandwidth,
// spreading factor and coding rate as set, sync word 0x12, the MeshCore
// preamble, and power and duty cycle from the unlicensed band holding the
// channel. Empty when the settings are not usable.
inline std::optional<meshtastic::LoRaParams> core_params(
    const contacts::MeshCoreSettings& s) noexcept {
    if (!s.set() || !contacts::meshcore::valid(s)) return std::nullopt;
    const std::uint64_t f = std::uint64_t{s.frequency_khz} * 1000u;
    const std::uint64_t half = s.bandwidth_hz / 2;
    for (const auto& r : contacts::meshtastic::regions) {
        if (r.licensed) continue;
        if (f - half < std::uint64_t{r.lower_khz} * 1000u ||
            f + half > std::uint64_t{r.upper_khz} * 1000u)
            continue;
        const auto* facts = meshtastic::radio_facts(r.code);
        if (!facts) continue;
        meshtastic::LoRaParams p{};
        p.frequency_hz = static_cast<std::uint32_t>(f);
        p.bandwidth_hz = s.bandwidth_hz;
        p.spreading_factor = s.spreading_factor;
        p.coding_rate = s.coding_rate;
        p.preamble = meshcore::preamble_for(s.spreading_factor);
        p.sync_word = meshcore::sync_word;
        p.power_dbm = facts->power_dbm;
        p.wide = facts->wide;
        p.low_data_rate = (1000000ull << s.spreading_factor) / s.bandwidth_hz >= 16000;
        p.duty_permille = facts->duty_permille;
        return p;
    }
    return std::nullopt;
}

class CoreNode {
public:
    // peer: a person's advert was heard (new, renamed or moved).
    // passed_on: another device passed our flooded message on (once each).
    enum class EventKind : std::uint8_t { text, channel, delivered, failed, peer, passed_on };
    enum class Failure : std::uint8_t { none, no_ack, busy, radio, unknown };
    struct Event {
        EventKind kind{};
        ed25519::PublicKey from{};
        std::uint32_t token{};
        Failure failure{};
        contacts::Text<200> text{};
        contacts::Text<31> name{};
        std::uint32_t timestamp{};
        std::int16_t rssi_dbm{};
        std::int8_t snr_db{};
        bool direct{};           // text: arrived along a route (not flooded)
        bool is_new{};           // peer: first advert from them, or a new name
        std::uint8_t channel{};  // channel text: 0 Public, then as set (set_channel)
        places::Point at{};      // peer: where they say they are, if they do (v0.1.255)
    };
    struct Peer {
        ed25519::PublicKey key{};
        contacts::Text<31> name{};
        std::uint8_t type{};
        std::uint32_t last_advert{};
        std::uint8_t out_len{meshcore::path_unknown};
        std::array<std::uint8_t, meshcore::max_path> out{};
        std::uint64_t heard_ms{};
        // Shared secret with this person, made on the worker (v0.1.235).
        meshcore::Secret secret{};
        std::uint8_t secret_state{};  // secret_unknown, secret_busy, secret_ready, secret_bad
        bool used() const noexcept { return key != ed25519::PublicKey{}; }
        bool route_known() const noexcept { return out_len != meshcore::path_unknown; }
    };
    // A repeater or room server whose advert was heard, so that a route can
    // show names (v0.1.250). Routes only carry the first byte or bytes of an ID.
    struct Place {
        std::array<std::uint8_t, 3> id{};
        contacts::Text<20> name{};
        std::uint32_t last_advert{};
        std::uint64_t heard_ms{};
        bool used() const noexcept { return !name.empty(); }
    };
    struct Stats {
        std::uint32_t sent{}, received{}, ignored{}, duplicates{}, adverts{}, adverts_bad{},
            adverts_skipped{}, texts{}, channel_texts{}, acks{}, paths{}, undecryptable{}, kept{},
            relayed{}, relays_skipped{}, passed_on{};
        std::int16_t last_rssi{};
        std::int8_t last_snr{};
    };

    static constexpr std::size_t peers_capacity = 32, queue_capacity = 10, relay_capacity = 4,
                                 events_capacity = 12, attempts = 3;
    // Public, four hashtag channels (v0.1.234) and four private ones (v0.1.250).
    static constexpr std::size_t channels_capacity = 9;
    static constexpr std::uint64_t first_advert_ms = 20000,
                                   advert_interval_ms = 12ull * 3600 * 1000, ack_delay_ms = 200,
                                   path_delay_ms = 500;
    static constexpr std::uint8_t secret_unknown = 0, secret_busy = 1, secret_ready = 2,
                                  secret_bad = 3;
    static constexpr std::uint64_t secret_wait_ms = 20000, pending_keep_ms = 10000;
    static constexpr std::size_t pending_capacity = 3, adverts_waiting = 4, places_capacity = 12;
    static constexpr std::uint32_t real_time_min = 1735689600u;  // 2025-01-01
    static constexpr std::uint32_t real_time_max = 2208988800u;  // 2040-01-01
    static constexpr std::uint32_t far_ahead_s = 600;

    explicit CoreNode(LoRaRadio& radio) noexcept : radio_(radio) {}
    // The worker for slow arithmetic; the inline one (at once) by default.
    void attach_worker(Worker& worker) noexcept { worker_ = &worker; }
    CoreNode(const CoreNode&) = delete;
    CoreNode& operator=(const CoreNode&) = delete;

    bool start(const CoreConfig& cfg, std::uint64_t now) noexcept {
        stop();
        if (cfg.public_key == ed25519::PublicKey{} || cfg.public_key[0] == 0 ||
            cfg.public_key[0] == 0xff)
            return false;
        auto p = core_params(cfg.settings);
        if (!p) return false;
        if (!radio_.can(*p)) return false;
        const auto cap = radio_.max_power_dbm(p->wide);
        if (p->power_dbm > cap) p->power_dbm = cap;
        if (!radio_.configure(*p)) {
            radio_.sleep();
            return false;
        }
        if (cfg.public_key != cfg_.public_key) forget_secrets();
        cfg_ = cfg;
        params_ = *p;
        now_ = now;
        started_ms_ = now;
        if (cfg.clock > last_time_) last_time_ = cfg.clock;
        clock_base_ = last_time_ + 1;
        channels_[0] = meshcore::public_channel();
        running_ = true;
        next_advert_ = now + first_advert_ms + jitter(10000);
        return true;
    }
    void stop() noexcept {
        if (!running_) return;
        for (std::size_t i = 0; i < queued_; ++i)
            if (queue_[i].token) emit_failed(queue_[i].token, Failure::radio);
        queued_ = 0;
        transmitting_ = false;
        radio_.sleep();
        running_ = false;
    }
    bool running() const noexcept { return running_; }
    // v0.1.236: another identity takes over (an SD card swapped). Stops and
    // forgets this identity's peers, paths, secrets and channels. The clock,
    // airtime spent, statistics and the random state stay with the device.
    // Refused while a job is out on the worker.
    bool forget_identity() noexcept {
        if (working()) return false;
        stop();
        cfg_ = {};
        channels_ = {};
        acked_ = {};
        unanswered_ = {};
        trace_ = {};
        queue_ = {};
        queued_ = 0;
        sending_ = 0;
        events_ = {};
        events_size_ = 0;
        peers_ = {};
        places_ = {};
        kx_job_.reset();
        sign_job_.reset();
        verify_job_.reset();
        ++identity_epoch_;
        pending_ = {};
        adverts_waiting_size_ = 0;
        seen_.clear();
        echoes_ = {};
        recent_.clear();
        ++epoch_;
        next_advert_ = 0;
        return true;
    }
    // Whether this node passes on what others send. `hold` stops it for a
    // while (battery low) without changing the owner's choice.
    bool relaying() const noexcept {
        return cfg_.relay && !relay_held_ && contacts::meshcore::without_repeaters(cfg_.settings);
    }
    void set_relay(bool on) noexcept {
        cfg_.relay = on;
        drop_relays();
    }
    void hold_relay(bool hold) noexcept {
        relay_held_ = hold;
        drop_relays();
    }
    const meshtastic::LoRaParams& params() const noexcept { return params_; }
    const CoreConfig& config() const noexcept { return cfg_; }
    const Stats& stats() const noexcept { return stats_; }
    std::uint64_t airtime_used_us() const noexcept { return airtime_.used(now_); }

    // ---- people ---------------------------------------------------------------
    const Peer* find(const ed25519::PublicKey& key) const noexcept {
        for (const auto& p : peers_)
            if (p.used() && p.key == key) return &p;
        return nullptr;
    }
    // The person whose key starts with these bytes (Meshable contact IDs
    // carry the first 14).
    const Peer* find_prefix(const std::uint8_t* prefix, std::size_t n) const noexcept {
        for (const auto& p : peers_)
            if (p.used() && std::memcmp(p.key.data(), prefix, n) == 0) return &p;
        return nullptr;
    }
    const std::array<Peer, peers_capacity>& peers() const noexcept { return peers_; }
    // Adds or renames a person known some other way (a paired Meshable
    // device, a saved peer). Keeps their route and advert time.
    bool add_peer(const ed25519::PublicKey& key, std::string_view name,
                  std::uint8_t type = meshcore::advert_chat) noexcept {
        if (key == cfg_.public_key || key == ed25519::PublicKey{}) return false;
        auto* p = slot_for(key);
        if (!p) return false;
        if (!name.empty()) p->name.assign(name.substr(0, contacts::Text<31>::capacity));
        if (!p->type) p->type = type;
        ++epoch_;
        return true;
    }
    // The next message to them finds its way anew, as the MeshCore apps' "reset
    // path" does. False when no route was known.
    bool forget_route(const ed25519::PublicKey& key) noexcept {
        auto* p = peer_by_key(key);
        if (!p || !p->route_known()) return false;
        p->out_len = meshcore::path_unknown;
        ++epoch_;
        return true;
    }
    // How well the repeaters on the route to a person hear each other
    // (v0.1.251): a trace packet goes along the known route to the last
    // repeater and back, and each writes down the signal it heard. People do
    // not take part, so the last step to the person stays unknown.
    struct Trace {
        enum class State : std::uint8_t { none, waiting, known, silent };
        static constexpr std::size_t repeaters_max = 8;
        State state{};
        ed25519::PublicKey to{};
        std::uint8_t out_len{};  // the route it went along
        std::array<std::uint8_t, meshcore::max_path> out{};
        // Quarter dB. Of repeater i there; on the way back of all but the last
        // one, the nearest to them first; and of this device.
        std::array<std::int8_t, repeaters_max> there{};
        std::array<std::int8_t, repeaters_max> back{};
        std::int8_t here{};
        std::uint64_t at{};
    };
    static constexpr std::uint64_t trace_gap_ms = 30'000;
    const Trace& tracing() const noexcept { return trace_; }
    // The last question went along the route that is known now.
    bool traced(const ed25519::PublicKey& to) const noexcept {
        const auto* p = find(to);
        return p && trace_.state != Trace::State::none && trace_.to == to &&
               trace_.out_len == p->out_len &&
               std::memcmp(trace_.out.data(), p->out.data(), meshcore::path_bytes(p->out_len)) == 0;
    }
    // False when it cannot be asked now: no route, a direct one, one that is
    // too long, or too soon after the last question.
    bool trace(const ed25519::PublicKey& to) noexcept {
        const auto* peer = find(to);
        if (!running_ || !peer || !peer->route_known() || (trace_at_ && now_ < trace_at_))
            return false;
        const std::size_t n = peer->out_len & 63u, known = (peer->out_len >> 6) + 1u;
        if (!n || n > Trace::repeaters_max) return false;
        // Hashes of one, two or four bytes; of three known bytes two are used.
        const std::size_t size = known > 1 ? 2 : 1;
        meshcore::Packet p{};
        p.set(meshcore::type_trace, meshcore::route_direct);
        for (auto& b : trace_tag_)
            b = static_cast<std::uint8_t>(jitter(256));
        std::memcpy(p.payload.data(), trace_tag_.data(), trace_tag_.size());
        p.payload[8] = static_cast<std::uint8_t>(size - 1);  // bytes 4 to 7: no code
        std::size_t at = 9;
        for (std::size_t i = 0; i < 2 * n - 1; ++i, at += size)
            std::memcpy(p.payload.data() + at,
                        peer->out.data() + (i < n ? i : 2 * n - 2 - i) * known, size);
        p.payload_len = at;
        if (!queue_raw(p, 0)) return false;
        trace_ = Trace{};
        trace_.state = Trace::State::waiting;
        trace_.to = to;
        trace_.out_len = peer->out_len;
        trace_.out = peer->out;
        trace_.at = now_;
        trace_at_ = now_ + trace_gap_ms;
        trace_until_ = now_ + 10'000 + 3'000 * n;
        return true;
    }
    // Who the first `n` (1 to 3) bytes of an ID on a route may be: empty when
    // nobody heard, or more than one, starts like that.
    contacts::Text<31> name_of(const std::uint8_t* id, std::size_t n) const noexcept {
        contacts::Text<31> name{};
        unsigned found = 0;
        for (const auto& p : places_)
            if (p.used() && std::memcmp(p.id.data(), id, n) == 0 && ++found == 1)
                name.assign(p.name.view());
        for (const auto& p : peers_)
            if (p.used() && std::memcmp(p.key.data(), id, n) == 0 && ++found == 1) name = p.name;
        return found == 1 ? name : contacts::Text<31>{};
    }
    // The names for name_of() across restarts: repeaters announce themselves
    // once or twice a day. "MCR" 1 | count | per place: id 3, length, name.
    static constexpr std::size_t places_max =
        5 + places_capacity * (3 + 1 + decltype(Place::name)::capacity);
    std::size_t save_places(std::uint8_t* out, std::size_t cap) const noexcept {
        if (cap < places_max) return 0;
        const std::uint8_t head[5] = {'M', 'C', 'R', 1, 0};
        std::memcpy(out, head, sizeof head);
        std::size_t i = sizeof head;
        for (const auto& p : places_) {
            if (!p.used()) continue;
            std::memcpy(out + i, p.id.data(), p.id.size());
            out[i + 3] = static_cast<std::uint8_t>(p.name.size());
            std::memcpy(out + i + 4, p.name.chars.data(), p.name.size());
            i += 4 + p.name.size();
            ++out[4];
        }
        return i;
    }
    void restore_places(const std::uint8_t* in, std::size_t n) noexcept {
        if (!in || n < 5 || std::memcmp(in, "MCR\x01", 4) != 0) return;
        std::size_t i = 5;
        for (std::size_t k = 0; k < in[4] && k < places_capacity; ++k) {
            if (i + 4 > n) return;
            const std::size_t len = in[i + 3];
            if (i + 4 + len > n) return;
            Place p{};
            std::memcpy(p.id.data(), in + i, p.id.size());
            meshtastic::assign_lossy(p.name, in + i + 4, len);
            places_[k] = p;
            i += 4 + len;
        }
        places_epoch_ = 0;
    }
    std::uint32_t places_epoch() const noexcept { return places_epoch_; }
    // Saved form of the people heard and this node's clock, for storage
    // across restarts: "MCP" 1 | clock u32 | count | per person: key 32,
    // type, last advert u32, out path length, out path, name length, name.
    // The 16 most recently heard are kept (about 2 KB at most), leaving NVS
    // room beside the contact record and Bluetooth bonds.
    static constexpr std::size_t saved_peers = 16;
    static constexpr std::size_t saved_max =
        9 + saved_peers * (32 + 1 + 4 + 1 + meshcore::max_path + 1 + 31);
    std::size_t save(std::uint8_t* out, std::size_t cap) const noexcept {
        if (cap < 9) return 0;
        std::size_t i = 0;
        out[i++] = 'M';
        out[i++] = 'C';
        out[i++] = 'P';
        out[i++] = 1;
        meshtastic::put32(out + i, clock_now());
        i += 4;
        const std::size_t count_at = i++;
        std::uint8_t count = 0;
        // Most recently heard first, at most saved_peers.
        std::array<bool, peers_capacity> taken{};
        while (count < saved_peers) {
            std::size_t best = peers_capacity;
            for (std::size_t k = 0; k < peers_capacity; ++k)
                if (peers_[k].used() && !taken[k] &&
                    (best == peers_capacity || peers_[k].heard_ms > peers_[best].heard_ms))
                    best = k;
            if (best == peers_capacity) break;
            taken[best] = true;
            const auto& p = peers_[best];
            const std::size_t pb = p.route_known() ? meshcore::path_bytes(p.out_len) : 0;
            const std::size_t nl = p.name.size();
            if (i + 32 + 1 + 4 + 1 + pb + 1 + nl > cap) return 0;
            std::memcpy(out + i, p.key.data(), 32);
            i += 32;
            out[i++] = p.type;
            meshtastic::put32(out + i, p.last_advert);
            i += 4;
            out[i++] = p.out_len;
            std::memcpy(out + i, p.out.data(), pb);
            i += pb;
            out[i++] = static_cast<std::uint8_t>(nl);
            std::memcpy(out + i, p.name.chars.data(), nl);
            i += nl;
            ++count;
        }
        out[count_at] = count;
        return i;
    }
    // Restores what save() wrote; false (and nothing changed) if malformed.
    // Read twice, first only to check it: a second list of people is 6 KB,
    // which overflowed the device's main task stack and restarted a MeshCore
    // device that had saved people, over and over (fixed in v0.1.245).
    bool restore(const std::uint8_t* in, std::size_t n) noexcept {
        if (!read_saved(in, n, nullptr)) return false;
        reset(peers_);
        (void)read_saved(in, n, peers_.data());
        const std::uint32_t clock = meshtastic::get32(in + 4);
        if (clock > last_time_) last_time_ = clock;
        if (clock_base_ <= last_time_) clock_base_ = last_time_ + 1;
        forget_secrets();
        return true;
    }
    // Changes whenever a person or route is learned, to know when to save.
    std::uint32_t epoch() const noexcept { return epoch_; }
    // Current MeshCore time (Unix seconds as far as this node knows).
    std::uint32_t clock_now() const noexcept {
        const auto t = clock_base_ + static_cast<std::uint32_t>((now_ - started_ms_) / 1000u);
        return t > last_time_ ? t : last_time_;
    }

    // The device knows the time, from better than what others say on the air.
    // A clock that others had pushed far ahead comes back: people here would
    // see tomorrow's date on every message of this device.
    void set_time(std::uint32_t utc) noexcept {
        if (utc < real_time_min || utc >= real_time_max) return;
        time_known_ = true;
        if (last_time_ > utc + far_ahead_s) last_time_ = utc;
        clock_base_ = utc - static_cast<std::uint32_t>((now_ - started_ms_) / 1000u);
    }

    // ---- sending -------------------------------------------------------------------
    // A private message to a person heard before (their key is needed).
    bool send_text(const ed25519::PublicKey& to, const char* text, std::uint32_t token) noexcept {
        if (!running_ || !text || !*text || !token) return false;
        const auto n = std::strlen(text);
        if (n > meshcore::max_text) return false;
        if (!find(to)) return false;
        auto* q = enqueue(Kind::text, token);
        if (!q) return false;
        q->to = to;
        std::memcpy(q->text.data(), text, n);
        q->text_len = n;
        auto& u = numbered(token, to, std::string_view(text, n));
        q->timestamp = u.timestamp;
        q->first = u.next;
        q->queued_at = now_;
        return true;
    }
    // The time a text has on MeshCore, or gets when it is sent: with the sender
    // it is what tells it from every other message.
    std::uint32_t time_of(const ed25519::PublicKey& to, std::string_view text,
                          std::uint32_t token) noexcept {
        return text.empty() || text.size() > meshcore::max_text
                   ? 0
                   : numbered(token, to, text).timestamp;
    }
    // A message on the Public channel (no acknowledgement in MeshCore:
    // "delivered" means sent).
    bool send_channel(const char* text, std::uint32_t token) noexcept {
        return send_channel(0, text, token);
    }
    // The longest channel text: MeshCore sends "name: text" in 160 bytes.
    std::size_t channel_room() const noexcept { return meshcore::max_text - 2 - cfg_.name.size(); }
    // The same on channel `slot` (0 Public, then as set).
    bool send_channel(std::size_t slot, const char* text, std::uint32_t token) noexcept {
        if (!running_ || !text || !*text || !token || slot >= channels_capacity ||
            !channels_[slot].set)
            return false;
        const auto n = std::strlen(text);
        if (n > channel_room()) return false;  // never cut (v0.1.244)
        auto* q = enqueue(Kind::channel, token);
        if (!q) return false;
        q->channel = static_cast<std::uint8_t>(slot);
        std::memcpy(q->text.data(), text, n);
        q->text_len = n;
        // A chip can fail after the packet went out: sent again it is the same.
        ed25519::PublicKey group{};
        group[0] = static_cast<std::uint8_t>(slot + 1);
        auto& u = unanswered(token, group, std::string_view(text, n));
        if (!u.timestamp) u.timestamp = unique_time();
        q->timestamp = u.timestamp;
        return true;
    }
    // Joins hashtag channel `name` (with its "#") in `slot` 1.., or leaves
    // it with an empty name. Kept across start and stop.
    bool set_channel(std::size_t slot, std::string_view name) noexcept {
        if (slot == 0 || slot >= channels_capacity) return false;
        if (name.empty()) {
            channels_[slot] = meshcore::Channel{};
            return true;
        }
        const auto ch = meshcore::hashtag_channel(name);
        return ch.set && set_channel(slot, ch);
    }
    // The same with a key of its own; an unset one leaves the channel.
    bool set_channel(std::size_t slot, const meshcore::Channel& channel) noexcept {
        if (slot == 0 || slot >= channels_capacity) return false;
        channels_[slot] = channel;
        return true;
    }
    bool channel_set(std::size_t slot) const noexcept {
        return slot < channels_capacity && channels_[slot].set;
    }

    // Floods this node's advert now (also sent automatically after start
    // and every 12 hours).
    void advertise() noexcept {
        if (!running_) return;
        next_advert_ = now_;
    }

    void service(std::uint64_t now) noexcept {
        now_ = now;
        if (!running_) return;
        LoRaRadio::Frame f{};
        pump();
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
        for (std::size_t i = 0; i < queued_;) {
            auto& q = queue_[i];
            if (q.sent && q.kind == Kind::text && now_ >= q.ack_deadline) {
                if (std::size_t{q.attempt} + 1 < attempts) {
                    retry(q);
                    ++i;
                } else {
                    emit_failed(q.token, Failure::no_ack);
                    drop(i);
                }
            } else {
                ++i;
            }
        }
        if (trace_.state == Trace::State::waiting && now_ >= trace_until_)
            trace_.state = Trace::State::silent;
        if (now_ >= next_advert_) {
            next_advert_ = now_ + (enqueue(Kind::advert, 0) ? advert_interval_ms : 60000);
        }
        pump();
        if (!transmitting_) transmit_next();
    }
    // True while any crypto job is out on the worker (tests).
    bool working() const noexcept {
        return kx_job_.busy() || sign_job_.busy() || verify_job_.busy();
    }

    bool poll(Event& out) noexcept {
        if (!events_size_) return false;
        out = events_[0];
        for (std::size_t i = 1; i < events_size_; ++i)
            events_[i - 1] = events_[i];
        --events_size_;
        return true;
    }

private:
    // Reads a saved list into `list`, or only checks it when `list` is null.
    static bool read_saved(const std::uint8_t* in, std::size_t n, Peer* list) noexcept {
        if (!in || n < 9 || in[0] != 'M' || in[1] != 'C' || in[2] != 'P' || in[3] != 1)
            return false;
        const std::uint8_t count = in[8];
        if (count > peers_capacity) return false;
        std::size_t i = 9;
        for (std::uint8_t k = 0; k < count; ++k) {
            if (i + 38 > n) return false;
            Peer p{};
            std::memcpy(p.key.data(), in + i, 32);
            i += 32;
            p.type = in[i++];
            p.last_advert = meshtastic::get32(in + i);
            i += 4;
            p.out_len = in[i++];
            if (p.out_len != meshcore::path_unknown) {
                if (!meshcore::valid_path_len(p.out_len)) return false;
                const auto pb = meshcore::path_bytes(p.out_len);
                if (i + pb > n) return false;
                std::memcpy(p.out.data(), in + i, pb);
                i += pb;
            }
            if (i >= n) return false;
            const std::size_t nl = in[i++];
            if (nl > 31 || i + nl > n) return false;
            meshtastic::assign_lossy(p.name, in + i, nl);
            i += nl;
            if (!p.used()) return false;
            if (list) list[k] = p;
        }
        return i == n;
    }
    enum class Kind : std::uint8_t { text, channel, advert, raw };
    struct Outgoing {
        Kind kind{};
        std::uint32_t token{};
        ed25519::PublicKey to{};
        std::array<char, 200> text{};
        std::size_t text_len{};
        std::uint32_t timestamp{};
        std::uint8_t channel{};
        std::uint8_t first{}, attempt{};                 // number of the first try, and tries since
        std::array<std::uint32_t, attempts> expected{};  // one per attempt made
        bool sent{}, flooded{};
        std::uint8_t hops{};
        std::uint64_t ack_deadline{}, not_before{}, queued_at{};
        bool signing{};  // advert: waiting for its signature
        bool relay{};    // raw: someone else's packet
        // raw: a built reply (ACK, path return) sent as is.
        std::array<std::uint8_t, meshcore::max_frame> frame{};
        std::size_t size{};
    };
    // A text nobody has confirmed yet, or one to a channel that may not have been
    // sent (v0.1.251), known by its token. Sent again
    // it is the same message to MeshCore: the same time and the next attempt
    // number. They show it once, nobody on the way takes it for a packet already
    // passed on, and a receipt that comes late still counts.
    struct Unanswered {
        std::uint32_t token{}, content{}, timestamp{};
        std::uint8_t next{};
        ed25519::PublicKey to{};
        // By the last two bits of the attempt number, all a receipt depends on.
        std::array<std::uint32_t, 4> expected{};
    };
    static std::uint32_t content_of(const ed25519::PublicKey& to, std::string_view text) noexcept {
        std::uint32_t h = 2166136261u;  // FNV-1a
        for (const auto b : to)
            h = (h ^ b) * 16777619u;
        for (const char c : text)
            h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
        return h;
    }
    // The same with a time, and with room for the numbers of the next tries. A
    // long text has none for numbers above 3: it is a new message then.
    Unanswered& numbered(std::uint32_t token, const ed25519::PublicKey& to,
                         std::string_view text) noexcept {
        auto& u = unanswered(token, to, text);
        if (!u.timestamp ||
            u.next + attempts > (text.size() > meshcore::max_text - 2 ? 4u : 0xffu)) {
            u.timestamp = unique_time();
            u.next = 0;
            u.expected = {};
        }
        return u;
    }
    Unanswered& unanswered(std::uint32_t token, const ed25519::PublicKey& to,
                           std::string_view text) noexcept {
        const auto content = content_of(to, text);
        for (auto& u : unanswered_)
            if (u.token == token && u.content == content) return u;
        auto& u = unanswered_[unanswered_next_];
        unanswered_next_ = (unanswered_next_ + 1) % unanswered_.size();
        u = Unanswered{};
        u.token = token;
        u.content = content;
        u.to = to;
        return u;
    }
    // ---- jobs (v0.1.235) ------------------------------------------------------------
    struct KxJob final : Job {
        ed25519::PrivateKey prv{};
        ed25519::PublicKey peer{};
        x25519::Key out{};
        bool ok{};
        std::uint32_t epoch{};
        void run() noexcept override { ok = ed25519::key_exchange(prv, peer, out); }
    };
    struct SignJob final : Job {
        ed25519::PrivateKey prv{};
        ed25519::PublicKey pub{};
        std::array<std::uint8_t, 32 + 4 + meshcore::max_advert_data> msg{};
        std::size_t n{};
        ed25519::Signature sig{};
        std::uint32_t epoch{};
        void run() noexcept override { sig = ed25519::sign(prv, pub, msg.data(), n); }
    };
    struct VerifyJob final : Job {
        meshcore::Packet packet{};
        meshcore::Advert advert{};
        bool ok{}, genuine{};
        bool relay{};  // to be passed on if genuine, whoever sent it
        void run() noexcept override {
            ok = meshcore::read_advert(packet, advert);
            genuine = ok || (relay && meshcore::genuine_advert(packet));
        }
    };
    struct Pending {
        bool used{};
        meshcore::Packet packet{};
        std::int16_t rssi{};
        std::int8_t snr{};
        std::uint64_t at{};
    };

    std::uint32_t jitter(std::uint32_t max_ms) noexcept {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 7;
        rng_ ^= rng_ << 17;
        rng_ += now_;
        return max_ms ? static_cast<std::uint32_t>(rng_ % max_ms) : 0;
    }
    void random_bytes(std::uint8_t* out, std::size_t n) noexcept {
        for (std::size_t i = 0; i < n; ++i)
            out[i] = static_cast<std::uint8_t>(jitter(256));
    }
    std::uint32_t unique_time() noexcept {
        auto t = clock_now();
        if (t <= last_time_) t = last_time_ + 1;
        last_time_ = t;
        return t;
    }
    void adopt_time(std::uint32_t t) noexcept {
        if (time_known_ || t < real_time_min || t >= real_time_max) return;
        const auto ours = clock_now();
        if (t > ours + 60) clock_base_ += t - ours;
    }

    Peer* slot_for(const ed25519::PublicKey& key) noexcept {
        for (auto& p : peers_)
            if (p.used() && p.key == key) return &p;
        Peer* victim = nullptr;
        for (auto& p : peers_) {
            if (!p.used()) {
                victim = &p;
                break;
            }
            if (!victim || p.heard_ms < victim->heard_ms) victim = &p;
        }
        if (!victim) return nullptr;
        *victim = Peer{};
        victim->key = key;
        victim->heard_ms = now_;
        return victim;
    }
    // The shared secret with this person if made; asks for it otherwise.
    const meshcore::Secret* secret_for(const ed25519::PublicKey& key) noexcept {
        for (auto& p : peers_)
            if (p.used() && p.key == key)
                return p.secret_state == secret_ready ? &p.secret : nullptr;
        return nullptr;
    }
    void forget_secrets() noexcept {
        ++identity_epoch_;  // jobs still out come back stale
        unanswered_ = {};
        for (auto& p : peers_)
            p.secret_state = secret_unknown;
    }
    Peer* peer_by_key(const ed25519::PublicKey& key) noexcept {
        for (auto& p : peers_)
            if (p.used() && p.key == key) return &p;
        return nullptr;
    }
    bool needs_secret(const Peer& p) const noexcept {
        return p.used() && p.secret_state == secret_unknown;
    }
    // Collects finished jobs and hands out new ones; with the inline worker
    // a job finishes inside submit, so this loops a few times.
    void pump() noexcept {
        for (int round = 0; round < 4; ++round) {
            bool progress = collect();
            progress |= schedule();
            if (!progress) break;
        }
        retry_pending();
    }
    bool collect() noexcept {
        bool any = false;
        if (kx_job_.done()) {
            any = true;
            if (kx_job_.epoch == identity_epoch_)
                if (auto* p = peer_by_key(kx_job_.peer)) {
                    p->secret_state = kx_job_.ok ? secret_ready : secret_bad;
                    if (kx_job_.ok) std::memcpy(p->secret.data(), kx_job_.out.data(), 32);
                }
            kx_job_.reset();
        }
        if (sign_job_.done()) {
            any = true;
            for (std::size_t i = 0; i < queued_; ++i) {
                auto& q = queue_[i];
                if (q.kind != Kind::advert || !q.signing) continue;
                q.signing = false;
                if (sign_job_.epoch != identity_epoch_)
                    break;  // signed with an old key: sign again
                meshcore::Packet p{};
                meshcore::assemble_advert(p, sign_job_.msg.data(), sign_job_.n, sign_job_.sig);
                meshcore::route_flood_way(p);
                q.size = meshcore::serialize(p, q.frame.data(), q.frame.size());
                if (q.size) seen(meshcore::packet_hash(p));
                break;
            }
            sign_job_.reset();
        }
        if (verify_job_.done()) {
            any = true;
            if (verify_job_.ok)
                apply_advert(verify_job_.advert);
            else if (!verify_job_.genuine)
                ++stats_.adverts_bad;
            if (verify_job_.genuine) pass_on(verify_job_.packet);
            verify_job_.reset();
        }
        return any;
    }
    bool schedule() noexcept {
        bool any = false;
        if (running_ && kx_job_.idle()) {
            // People waiting most first: a kept packet, then a queued message, then anyone.
            Peer* pick = nullptr;
            for (const auto& w : pending_)
                if (w.used && !pick)
                    for (auto& p : peers_)
                        if (needs_secret(p) && p.key[0] == w.packet.payload[1]) {
                            pick = &p;
                            break;
                        }
            for (std::size_t i = 0; i < queued_ && !pick; ++i)
                if (queue_[i].kind == Kind::text)
                    if (auto* p = peer_by_key(queue_[i].to); p && needs_secret(*p)) pick = p;
            for (auto& p : peers_)
                if (!pick && needs_secret(p) && p.type == meshcore::advert_chat) pick = &p;
            if (pick) {
                kx_job_.prv = cfg_.private_key;
                kx_job_.peer = pick->key;
                kx_job_.epoch = identity_epoch_;
                if (worker_->submit(kx_job_)) {
                    pick->secret_state = secret_busy;
                    any = true;
                }
            }
        }
        if (running_ && verify_job_.idle()) {
            while (adverts_waiting_size_) {
                const auto& packet = adverts_waiting_[0];
                // Still newer than what we know? (Another advert may have come first.)
                ed25519::PublicKey key{};
                std::memcpy(key.data(), packet.payload.data(), 32);
                const auto ts = meshtastic::get32(packet.payload.data() + 32);
                const auto* known = find(key);
                const bool stale =
                    !relaying() && known && known->last_advert && ts <= known->last_advert;
                if (!stale) {
                    verify_job_.packet = packet;
                    verify_job_.relay = relaying();
                    if (!worker_->submit(verify_job_)) break;  // full: it keeps its place
                    any = true;
                }
                for (std::size_t i = 1; i < adverts_waiting_size_; ++i)
                    adverts_waiting_[i - 1] = adverts_waiting_[i];
                --adverts_waiting_size_;
                if (!stale) break;
            }
        }
        if (running_ && sign_job_.idle())
            for (std::size_t i = 0; i < queued_; ++i) {
                auto& q = queue_[i];
                if (q.kind != Kind::advert || q.size || q.signing) continue;
                std::uint8_t app[meshcore::max_advert_data];
                const auto a =
                    meshcore::advert_app_data(app, meshcore::advert_chat, cfg_.name.view());
                sign_job_.n = meshcore::advert_signed_part(sign_job_.msg.data(), cfg_.public_key,
                                                           unique_time(), app, a);
                sign_job_.prv = cfg_.private_key;
                sign_job_.pub = cfg_.public_key;
                sign_job_.epoch = identity_epoch_;
                if (worker_->submit(sign_job_)) {
                    q.signing = true;
                    any = true;
                }
                break;
            }
        return any;
    }
    // Kept private packets: read once their people's secrets are known (or
    // given up on), dropped after ten seconds.
    void retry_pending() noexcept {
        for (auto& w : pending_) {
            if (!w.used) continue;
            bool waiting = false;
            for (const auto& p : peers_)
                if (p.used() && p.key[0] == w.packet.payload[1] &&
                    (p.secret_state == secret_unknown || p.secret_state == secret_busy))
                    waiting = true;
            if (waiting && now_ < w.at + pending_keep_ms) continue;
            w.used = false;
            LoRaRadio::Frame f{};
            f.rssi_dbm = w.rssi;
            f.snr_db = w.snr;
            if (datagram(w.packet, f, false) == Read::others) pass_on(w.packet);
        }
    }

    // ---- passing on what others send (v0.1.248) ------------------------------------
    bool on_air(std::size_t i) const noexcept { return transmitting_ && sending_ == i; }
    // Own packets come first: a relay that has not started gives up its place.
    bool make_room() noexcept {
        for (std::size_t i = queued_; i > 0; --i)
            if (queue_[i - 1].relay && !on_air(i - 1)) {
                drop(i - 1);
                ++stats_.relays_skipped;
                return true;
            }
        return false;
    }
    void drop_relays() noexcept {
        if (relaying()) return;
        for (std::size_t i = 0; i < queued_;) {
            if (queue_[i].relay && !on_air(i))
                drop(i);
            else
                ++i;
        }
    }
    // Queues someone else's packet with a random wait of up to `tenths` / 2
    // times its airtime (companion tx_delay_factor 0.5, direct 0.2), so that
    // several devices that heard it do not all start at once.
    void queue_relay(const meshcore::Packet& p, unsigned tenths,
                     std::uint64_t delay_ms = 0) noexcept {
        std::size_t waiting = 0;
        for (std::size_t i = 0; i < queued_; ++i)
            waiting += queue_[i].relay;
        if (waiting >= relay_capacity || queued_ == queue_capacity) {
            ++stats_.relays_skipped;
            return;
        }
        auto& q = queue_[queued_];
        reset(q);
        q.kind = Kind::raw;
        q.relay = true;
        q.size = meshcore::serialize(p, q.frame.data(), q.frame.size());
        if (!q.size) return;
        const auto air_ms = meshtastic::airtime_us(params_, q.size) / 1000u;
        q.not_before =
            now_ + delay_ms + jitter(static_cast<std::uint32_t>(air_ms * tenths / 2 + 1));
        ++queued_;
    }
    // These two change the packet in place, when nobody needs it any more: a
    // copy would cost the main task 270 bytes of stack.
    // A flood goes on with our hash at the end of its path.
    void pass_on(meshcore::Packet& p) noexcept {
        if (!relaying() || !p.flood() || !meshcore::join_path(p, cfg_.public_key)) return;
        queue_relay(p, 5);
    }
    // A direct packet that names us as the next hop, less that hop.
    void pass_along(meshcore::Packet& p) noexcept {
        std::uint64_t delay_ms = 0;
        if (p.type() == meshcore::type_multipart) {
            // One of several ACKs on their way: the ACK in it goes on alone.
            if ((p.payload[0] & 15) != meshcore::type_ack || p.payload_len < 5) return;
            delay_ms = ((p.payload[0] >> 4) + 1u) * 300u;
            --p.payload_len;
            for (std::size_t i = 0; i < p.payload_len; ++i)
                p.payload[i] = p.payload[i + 1];
        }
        if (seen(meshcore::packet_hash(p))) return;
        if (p.type() == meshcore::type_multipart || p.type() == meshcore::type_ack)
            p.set(meshcore::type_ack, meshcore::route_direct);
        meshcore::leave_path(p);
        queue_relay(p, 2, delay_ms);
    }

    // A place for an own packet, to be filled in; null when there is none.
    Outgoing* enqueue(Kind kind, std::uint32_t token) noexcept {
        if (queued_ == queue_capacity && !make_room()) return nullptr;
        auto& q = queue_[queued_++];
        reset(q);
        q.kind = kind;
        q.token = token;
        q.not_before = now_ + jitter(200);
        return &q;
    }
    bool queue_raw(meshcore::Packet& p, std::uint64_t delay_ms) noexcept {
        if (queued_ == queue_capacity && !make_room()) return false;
        auto& q = queue_[queued_];
        reset(q);
        q.kind = Kind::raw;
        q.size = meshcore::serialize(p, q.frame.data(), q.frame.size());
        if (!q.size) return false;
        seen(meshcore::packet_hash(p));  // our own packet echoed back is not new
        q.not_before = now_ + delay_ms;
        ++queued_;
        return true;
    }
    static std::int8_t quarters(int snr_db) noexcept {
        return static_cast<std::int8_t>(std::clamp(snr_db * 4, -128, 127));
    }
    // This device's own trace: on its way, or back with every signal.
    bool trace_back(const meshcore::Packet& p, int snr_db) noexcept {
        if (trace_.state != Trace::State::waiting || p.payload_len < 9 ||
            std::memcmp(p.payload.data(), trace_tag_.data(), trace_tag_.size()) != 0)
            return false;
        const std::size_t n = trace_.out_len & 63u;
        if (p.path_len != 2 * n - 1) return true;  // heard while it is still on its way
        for (std::size_t i = 0; i < n; ++i)
            trace_.there[i] = static_cast<std::int8_t>(p.path[i]);
        for (std::size_t i = 0; i + 1 < n; ++i)
            trace_.back[i] = static_cast<std::int8_t>(p.path[n + i]);
        trace_.here = quarters(snr_db);
        trace_.state = Trace::State::known;
        trace_.at = now_;
        return true;
    }
    void drop(std::size_t i) noexcept {
        for (std::size_t k = i + 1; k < queued_; ++k)
            queue_[k - 1] = queue_[k];
        --queued_;
        if (transmitting_ && sending_ > i) --sending_;
    }
    void retry(Outgoing& q) noexcept {
        ++q.attempt;
        q.sent = false;
        q.not_before = now_ + jitter(500);
        if (std::size_t{q.attempt} + 1 == attempts) {  // last try floods and forgets the route
            for (auto& p : peers_)
                if (p.used() && p.key == q.to && p.route_known()) {
                    p.out_len = meshcore::path_unknown;
                    ++epoch_;
                }
        }
    }

    // Builds the frame for an own packet (text, channel or advert).
    bool build(Outgoing& q) noexcept {
        meshcore::Packet p{};
        if (q.kind == Kind::advert) {
            return q.size != 0;  // signed on the worker (schedule, collect)
        } else if (q.kind == Kind::channel) {
            std::uint8_t body[5 + meshcore::max_text];
            const auto n = meshcore::channel_body(body, q.timestamp, cfg_.name.view(),
                                                  std::string_view(q.text.data(), q.text_len));
            if (q.channel >= channels_capacity || !channels_[q.channel].set) return false;
            if (!n || !meshcore::make_group(p, channels_[q.channel], body, n)) return false;
            meshcore::route_flood_way(p);
        } else if (q.kind == Kind::text) {
            const auto* peer = find(q.to);
            const auto* secret = secret_for(q.to);
            if (!peer || !secret) return false;  // transmit_next waits for the secret first
            std::uint8_t body[5 + meshcore::max_text + 2];
            std::uint32_t expected = 0;
            const auto number = static_cast<std::uint8_t>(q.first + q.attempt);
            const auto n = meshcore::text_body(body, q.timestamp, number,
                                               std::string_view(q.text.data(), q.text_len),
                                               cfg_.public_key, expected);
            if (!n || !meshcore::make_datagram(p, meshcore::type_txt, q.to[0], cfg_.public_key[0],
                                               *secret, body, n))
                return false;
            q.expected[q.attempt] = expected;
            for (auto& u : unanswered_)
                if (u.token == q.token && u.timestamp == q.timestamp) {
                    u.next = static_cast<std::uint8_t>(number + 1);
                    u.expected[number & 3] = expected;
                }
            q.flooded = !peer->route_known();
            q.hops = 0;
            if (q.flooded) {
                meshcore::route_flood_way(p);
            } else {
                meshcore::route_direct_way(p, peer->out_len, peer->out.data());
                q.hops = peer->out_len & 63;
            }
        } else {
            return q.size != 0;
        }
        q.size = meshcore::serialize(p, q.frame.data(), q.frame.size());
        if (!q.size) return false;
        const auto hash = meshcore::packet_hash(p);
        if (!seen(hash) && p.flood()) {  // we may hear it from someone who passes it on
            echoes_[next_echo_] = Echo{hash, q.token};
            next_echo_ = (next_echo_ + 1) % echoes_.size();
        }
        return true;
    }

    void transmit_next() noexcept {
        for (std::size_t i = 0; i < queued_; ++i) {
            auto& q = queue_[i];
            if (q.sent || now_ < q.not_before) continue;
            if (q.kind == Kind::advert && !q.size) continue;  // its signature is still being made
            if (q.kind == Kind::text) {
                const auto* peer = peer_by_key(q.to);
                if (!peer || peer->secret_state == secret_bad ||
                    (peer->secret_state != secret_ready && now_ >= q.queued_at + secret_wait_ms)) {
                    if (q.token) emit_failed(q.token, Failure::unknown);
                    drop(i);
                    return;
                }
                if (peer->secret_state != secret_ready) continue;  // the worker is making it
            }
            if (q.kind != Kind::raw && q.kind != Kind::advert && !build(q)) {
                if (q.token) emit_failed(q.token, Failure::unknown);
                drop(i);
                return;
            }
            const auto cost = meshtastic::airtime_us(params_, q.size);
            const std::uint32_t duty = params_.duty_permille;  // half of it for others
            if (duty < 1000 && !airtime_.allows(now_, cost, q.relay ? duty / 2 : duty)) {
                if (q.token) emit_failed(q.token, Failure::busy);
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
            if (q.token) emit_failed(q.token, Failure::radio);
            drop(sending_);
            return;
        }
        if (q.relay) {
            ++stats_.relayed;
            drop(sending_);
            return;
        }
        ++stats_.sent;
        if (q.kind == Kind::text) {
            const auto air_ms = meshtastic::airtime_us(params_, q.size) / 1000u;
            q.sent = true;
            q.ack_deadline =
                now_ + (q.flooded ? 500 + 16 * air_ms : 500 + (6 * air_ms + 250) * (q.hops + 1u));
            return;
        }
        if (q.kind == Kind::channel && q.token) {
            for (auto& u : unanswered_)
                if (u.token == q.token) u = Unanswered{};
            Event e{};
            e.kind = EventKind::delivered;
            e.token = q.token;
            push(e);
        }
        drop(sending_);
    }

    bool seen(const meshcore::Hash& h) noexcept { return seen_.seen_or_remember(h); }

    void receive(const LoRaRadio::Frame& f) noexcept {
        meshcore::Packet p{};
        if (!meshcore::parse(f.data.data(), f.size, p) || p.version() != 0) {
            ++stats_.ignored;
            return;
        }
        ++stats_.received;
        stats_.last_rssi = f.rssi_dbm;
        stats_.last_snr = f.snr_db;
        if (p.direct() && p.type() == meshcore::type_trace) {
            if (trace_back(p, f.snr_db)) return;
            if (!relaying() || !meshcore::next_on_trace(p, cfg_.public_key) ||
                seen(meshcore::packet_hash(p))) {
                ++stats_.ignored;
                return;
            }
            p.path[p.path_len++] = static_cast<std::uint8_t>(quarters(f.snr_db));
            queue_relay(p, 2);
            return;
        }
        // A routed packet still on its way: an ACK can matter here, and we may
        // be the next hop.
        if (p.direct() && p.path_count() > 0) {
            if (p.type() == meshcore::type_ack && p.payload_len >= 4)
                ack_received(meshtastic::get32(p.payload.data()));
            const bool one_hop_only = p.type() == meshcore::type_control && (p.payload[0] & 0x80);
            if (relaying() && !one_hop_only && meshcore::next_on_path(p, cfg_.public_key))
                pass_along(p);
            return;
        }
        const auto hash = meshcore::packet_hash(p);
        if (seen(hash)) {
            ++stats_.duplicates;
            if (p.flood() && p.path_count()) passed_on(hash);
            return;
        }
        switch (p.type()) {
            case meshcore::type_ack:
                if (p.payload_len >= 4) {
                    const auto* to = ack_received(meshtastic::get32(p.payload.data()));
                    // Flooded although we have their route: they lack ours, so
                    // send it again directly (handleReturnPathRetry, 3 s).
                    if (to && p.flood())
                        for (auto& peer : peers_)
                            if (peer.used() && peer.key == *to && peer.route_known())
                                if (const auto* secret = secret_for(peer.key)) {
                                    send_path_return(peer, *secret, p, 0, nullptr, 0, true, 3000);
                                    break;
                                }
                    pass_on(p);
                }
                break;
            case meshcore::type_txt:
            case meshcore::type_path:
                if (datagram(p, f, true) == Read::others) pass_on(p);
                break;
            case meshcore::type_grp_txt:
                group(p, f);
                pass_on(p);
                break;
            case meshcore::type_req:
            case meshcore::type_response:
            case meshcore::type_grp_data:
            case meshcore::type_anon_req:
                ++stats_.ignored;
                pass_on(p);
                break;
            case meshcore::type_multipart:
                // A multipart ACK (Mesh::onRecvPacket): remaining << 4 | ACK, then the ACK.
                // Companions with "multi ACKs" send one 300 ms before the plain ACK.
                if (p.payload_len >= 5 && (p.payload[0] & 15) == meshcore::type_ack)
                    ack_received(meshtastic::get32(p.payload.data() + 1));
                break;
            case meshcore::type_advert:
                advert(p);
                break;
            default:
                ++stats_.ignored;
                break;
        }
    }

    // The person whose message this acknowledges, or null.
    const ed25519::PublicKey* ack_received(std::uint32_t ack) noexcept {
        if (!ack) return nullptr;
        std::uint32_t token = 0;
        for (std::size_t i = 0; i < queued_ && !token; ++i) {
            const auto& q = queue_[i];
            if (q.kind != Kind::text) continue;
            for (const auto expected : q.expected)
                if (expected == ack) {
                    token = q.token;
                    acked_ = q.to;
                }
        }
        for (std::size_t i = 0; i < unanswered_.size() && !token; ++i)
            for (const auto expected : unanswered_[i].expected)
                if (expected == ack) {  // of an earlier try
                    token = unanswered_[i].token;
                    acked_ = unanswered_[i].to;
                }
        if (!token) return nullptr;
        ++stats_.acks;
        Event e{};
        e.kind = EventKind::delivered;
        e.token = token;
        e.from = acked_;
        push(e);
        for (auto& u : unanswered_)
            if (u.token == token) u = Unanswered{};
        for (std::size_t i = 0; i < queued_; ++i) {
            auto& q = queue_[i];
            if (q.kind != Kind::text || q.token != token) continue;
            if (transmitting_ && sending_ == i) {
                q.kind = Kind::raw;  // finish the transmission, then drop quietly
                q.token = 0;
                q.size = 0;
            } else {
                drop(i);
            }
            break;
        }
        return &acked_;
    }

    // Our own flooded message came back with someone's hash on its path.
    void passed_on(const meshcore::Hash& hash) noexcept {
        for (auto& e : echoes_)
            if (e.token && e.hash == hash) {
                ++stats_.passed_on;
                Event out{};
                out.kind = EventKind::passed_on;
                out.token = e.token;
                push(out);
                e.token = 0;
            }
    }

    enum class Read : std::uint8_t { ours, others, later, broken };
    Read datagram(const meshcore::Packet& p, const LoRaRadio::Frame& f, bool may_keep) noexcept {
        if (p.payload_len < 2 + meshcore::mac_size + 1) return Read::broken;
        if (p.payload[0] != cfg_.public_key[0]) return Read::others;
        const std::uint8_t src = p.payload[1];
        std::uint8_t data[meshcore::max_payload + 1];
        bool waiting = false;
        for (auto& peer : peers_) {
            if (!peer.used() || peer.key[0] != src) continue;
            if (peer.secret_state == secret_unknown || peer.secret_state == secret_busy)
                waiting = true;
            const auto* secret = secret_for(peer.key);
            if (!secret) continue;
            const auto len = meshcore::mac_then_decrypt(*secret, data, sizeof data - 1,
                                                        p.payload.data() + 2, p.payload_len - 2);
            if (!len) continue;
            if (p.type() == meshcore::type_path)
                path_received(p, peer, *secret, data, len);
            else
                text_received(p, f, peer, *secret, data, len);
            return Read::ours;
        }
        if (waiting && may_keep) {  // read it once the worker has the secret
            Pending* slot = &pending_[0];
            for (auto& w : pending_) {
                if (!w.used) {
                    slot = &w;
                    break;
                }
                if (w.at < slot->at) slot = &w;
            }
            if (slot->used) pass_on(slot->packet);  // given up on: it may be someone else's
            *slot = Pending{true, p, f.rssi_dbm, f.snr_db, now_};
            ++stats_.kept;
            return Read::later;
        }
        ++stats_.undecryptable;
        return Read::others;  // one byte of the address is the same as ours, no more
    }

    void path_received(const meshcore::Packet& p, Peer& peer, const meshcore::Secret& secret,
                       const std::uint8_t* d, std::size_t len) noexcept {
        const std::uint8_t path_len = d[0];
        if (!meshcore::valid_path_len(path_len)) return;
        const auto pb = meshcore::path_bytes(path_len);
        if (1 + pb + 1 > len) return;
        ++stats_.paths;
        peer.out_len = path_len;
        std::memcpy(peer.out.data(), d + 1, pb);
        peer.heard_ms = now_;
        ++epoch_;
        const std::uint8_t extra_type = d[1 + pb] & 0x0f;
        if (extra_type == meshcore::type_ack && len >= 1 + pb + 1 + 4)
            ack_received(meshtastic::get32(d + 2 + pb));
        if (p.flood()) send_path_return(peer, secret, p, 0, nullptr, 0, true);
    }

    // A path return to `peer` with the route their packet took to us.
    // reciprocal: sent directly along the route they just told us.
    void send_path_return(const Peer& peer, const meshcore::Secret& secret,
                          const meshcore::Packet& in, std::uint8_t extra_type,
                          const std::uint8_t* extra, std::size_t extra_len, bool reciprocal,
                          std::uint64_t delay_ms = 0) noexcept {
        std::uint8_t body[meshcore::max_payload];
        std::uint8_t rnd[4];
        random_bytes(rnd, 4);
        const auto n = meshcore::path_body(body, sizeof body, in.path_len, in.path.data(),
                                           extra_type, extra, extra_len, rnd);
        meshcore::Packet out{};
        if (!n || !meshcore::make_datagram(out, meshcore::type_path, peer.key[0],
                                           cfg_.public_key[0], secret, body, n))
            return;
        if (reciprocal && peer.route_known())
            meshcore::route_direct_way(out, peer.out_len, peer.out.data());
        else
            meshcore::route_flood_way(out);
        queue_raw(out, delay_ms ? delay_ms : reciprocal ? path_delay_ms : ack_delay_ms);
    }

    void text_received(const meshcore::Packet& p, const LoRaRadio::Frame& f, Peer& peer,
                       const meshcore::Secret& secret, std::uint8_t* d, std::size_t len) noexcept {
        if (len <= 5) return;
        if ((d[4] >> 2) != meshcore::txt_plain)
            return;  // CLI and signed text are not for this device
        const int tl = meshcore::text_length(d + 5, len - 5);
        if (tl <= 0) return;
        const auto text_len = static_cast<std::size_t>(tl);
        const std::uint32_t ts = meshtastic::get32(d);
        peer.heard_ms = now_;
        // ACK: hash of timestamp, flags and text with the sender's key, the
        // extended attempt byte (or the NUL padding), one random byte.
        std::uint8_t ack[6];
        const auto a = meshcore::ack_for(d, text_len, peer.key);
        meshtastic::put32(ack, a);
        ack[4] = 5 + text_len + 1 < len ? d[5 + text_len + 1] : 0;
        random_bytes(ack + 5, 1);
        if (p.flood()) {
            send_path_return(peer, secret, p, meshcore::type_ack, ack, sizeof ack, false);
        } else {
            meshcore::Packet out{};
            meshcore::make_ack(out, ack, sizeof ack);
            if (peer.route_known()) meshcore::route_direct_way(out, peer.out_len, peer.out.data());
            queue_raw(out, ack_delay_ms);
        }
        // A retry of a message already shown is acknowledged again, not shown twice.
        const auto key = recent_key(peer.key, ts, d + 5, text_len);
        if (recent_.seen_or_remember(key)) return;
        ++stats_.texts;
        Event e{};
        e.kind = EventKind::text;
        e.from = peer.key;
        e.name = peer.name;
        e.timestamp = ts;
        e.rssi_dbm = f.rssi_dbm;
        e.snr_db = f.snr_db;
        e.direct = p.direct();
        meshtastic::assign_lossy(e.text, d + 5, text_len);
        push(e);
    }
    static std::uint32_t recent_key(const ed25519::PublicKey& k, std::uint32_t ts,
                                    const std::uint8_t* t, std::size_t n) noexcept {
        Sha256 h;
        h.update(k.data(), 8);
        std::uint8_t b[4];
        meshtastic::put32(b, ts);
        h.update(b, 4);
        h.update(t, n);
        const auto v = meshtastic::get32(h.finish().data());
        return v ? v : 1;
    }

    void group(const meshcore::Packet& p, const LoRaRadio::Frame& f) noexcept {
        if (p.payload_len < 1 + meshcore::mac_size + 1) return;
        std::uint8_t d[meshcore::max_payload + 1];
        std::size_t len = 0;
        std::uint8_t slot = 0;
        // Channel hashes are one byte, so several may match: the MAC decides.
        for (std::size_t i = 0; i < channels_capacity && !len; ++i) {
            if (!channels_[i].set || channels_[i].hash != p.payload[0]) continue;
            len = meshcore::mac_then_decrypt(channels_[i].secret, d, sizeof d - 1,
                                             p.payload.data() + 1, p.payload_len - 1);
            slot = static_cast<std::uint8_t>(i);
        }
        if (!len) return;  // not one of our channels
        if (len < 5 || (d[4] >> 2) != 0) {
            ++stats_.undecryptable;
            return;
        }
        const int tl = meshcore::text_length(d + 5, len - 5);
        if (tl <= 0) return;
        ++stats_.channel_texts;
        Event e{};
        e.kind = EventKind::channel;
        e.channel = slot;
        e.timestamp = meshtastic::get32(d);
        e.rssi_dbm = f.rssi_dbm;
        e.snr_db = f.snr_db;
        meshtastic::assign_lossy(e.text, d + 5, static_cast<std::size_t>(tl));
        push(e);
    }

    void advert(const meshcore::Packet& p) noexcept {
        if (p.payload_len < 101) return;
        ed25519::PublicKey key{};
        std::memcpy(key.data(), p.payload.data(), 32);
        if (key == cfg_.public_key) return;
        // Passed on whoever sent it, but not before the signature is checked.
        if (!relaying()) {
            const auto type = p.payload[100] & 15;
            const auto ts = meshtastic::get32(p.payload.data() + 32);
            if (type != meshcore::advert_chat) {
                // Repeaters only give names to routes: read when nothing else
                // waits, and only what is newer.
                const auto* place = place_of(key);
                if ((type != meshcore::advert_repeater && type != meshcore::advert_room) ||
                    adverts_waiting_size_ || (place && ts <= place->last_advert)) {
                    ++stats_.adverts_skipped;
                    return;
                }
            }
            const auto* known = find(key);
            if (known && known->last_advert && ts <= known->last_advert) return;  // replay
        }
        // The signature is checked on the worker; the newest few wait.
        if (adverts_waiting_size_ == adverts_waiting_.size()) {
            for (std::size_t i = 1; i < adverts_waiting_size_; ++i)
                adverts_waiting_[i - 1] = adverts_waiting_[i];
            --adverts_waiting_size_;
        }
        adverts_waiting_[adverts_waiting_size_++] = p;
    }
    Place* place_of(const ed25519::PublicKey& key) noexcept {
        for (auto& p : places_)
            if (p.used() && std::memcmp(p.id.data(), key.data(), p.id.size()) == 0) return &p;
        return nullptr;
    }
    void remember_place(const meshcore::Advert& a) noexcept {
        auto* p = place_of(a.key);
        if (!p) {  // a free place, or that of the one not heard for the longest time
            p = &places_[0];
            for (auto& q : places_)
                if (p->used() && (!q.used() || q.heard_ms < p->heard_ms)) p = &q;
            *p = Place{};
            std::memcpy(p->id.data(), a.key.data(), p->id.size());
        }
        const auto name = p->name;
        p->name.assign(a.name.view().substr(0, decltype(p->name)::capacity));
        p->last_advert = a.timestamp;
        p->heard_ms = now_;
        if (p->name != name) ++places_epoch_;
    }
    void apply_advert(const meshcore::Advert& a) noexcept {
        const auto& key = a.key;
        if (key == cfg_.public_key) return;
        if (a.type != meshcore::advert_chat) {
            ++stats_.adverts_skipped;
            if (a.type == meshcore::advert_repeater || a.type == meshcore::advert_room)
                remember_place(a);
            return;
        }
        const auto* known = find(key);
        if (known && known->last_advert && a.timestamp <= known->last_advert)
            return;  // a newer one came first
        ++stats_.adverts;
        auto* peer = slot_for(key);
        if (!peer) return;
        const bool changed = !known || peer->name != a.name;
        peer->name = a.name;
        peer->type = a.type;
        peer->last_advert = a.timestamp;
        peer->heard_ms = now_;
        ++epoch_;
        adopt_time(a.timestamp);
        Event e{};
        e.kind = EventKind::peer;
        e.from = key;
        e.name = a.name;
        e.timestamp = a.timestamp;
        e.is_new = changed;
        if (a.has_location) e.at = places::from_e6(a.lat_e6, a.lon_e6);
        push(e);
    }

    void emit_failed(std::uint32_t token, Failure why) noexcept {
        Event e{};
        e.kind = EventKind::failed;
        e.token = token;
        e.failure = why;
        push(e);
    }
    void push(const Event& e) noexcept {
        if (events_size_ == events_.size()) {
            for (std::size_t i = 1; i < events_size_; ++i)
                events_[i - 1] = events_[i];
            --events_size_;
        }
        events_[events_size_++] = e;
    }

    LoRaRadio& radio_;
    CoreConfig cfg_{};
    meshtastic::LoRaParams params_{};
    std::array<meshcore::Channel, channels_capacity> channels_{};
    ed25519::PublicKey acked_{};
    std::array<Unanswered, 16> unanswered_{};
    Trace trace_{};
    std::array<std::uint8_t, 4> trace_tag_{};
    std::uint64_t trace_at_{}, trace_until_{};  // when it may be asked again, and given up
    std::size_t unanswered_next_{};
    bool running_{}, transmitting_{}, relay_held_{};
    std::uint64_t now_{}, started_ms_{}, next_advert_{};
    std::uint32_t clock_base_{}, last_time_{}, epoch_{}, places_epoch_{};
    bool time_known_{};
    std::array<Place, places_capacity> places_{};
    std::uint64_t rng_{0x9e3779b97f4a7c15ull};
    std::array<Outgoing, queue_capacity> queue_{};
    std::size_t queued_{}, sending_{};
    std::array<Event, events_capacity> events_{};
    std::size_t events_size_{};
    std::array<Peer, peers_capacity> peers_{};
    Worker* worker_{&inline_worker()};
    KxJob kx_job_{};
    SignJob sign_job_{};
    VerifyJob verify_job_{};
    std::uint32_t identity_epoch_{};
    std::array<Pending, pending_capacity> pending_{};
    std::array<meshcore::Packet, adverts_waiting> adverts_waiting_{};
    std::size_t adverts_waiting_size_{};
    Recent<meshcore::Hash, 160> seen_{};  // as many as the stock table
    struct Echo {
        meshcore::Hash hash{};
        std::uint32_t token{};
    };
    std::array<Echo, 8> echoes_{};
    std::size_t next_echo_{};
    Recent<std::uint32_t, 16> recent_{};  // texts already shown, by recent_key()
    AirtimeHour airtime_{};
    Stats stats_{};
};

}  // namespace meshable::mesh
