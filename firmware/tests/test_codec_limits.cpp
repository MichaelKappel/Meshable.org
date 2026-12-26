// Limits of the MeshCore, Meshtastic, join/NFC and contact codecs (v0.1.244), written
// from the mutation survivors of tools/mutate.py: every other codec test used
// comfortable sizes, so an off-by-one at a boundary went unnoticed. Each
// writer is run at every buffer size from nothing to more than enough, in
// buffers of exactly that size (ASan sees one byte too many); each reader
// gets every truncation, also in exact buffers.
#include "check.hpp"
#include "meshable/contacts/book.hpp"
#include "meshable/contacts/join.hpp"
#include "meshable/mesh/meshcore.hpp"
#include "meshable/mesh/meshtastic.hpp"
#include <memory>
#include <string>
#include <vector>

using namespace meshable;
namespace mc = mesh::meshcore;
namespace mt = mesh::meshtastic;
namespace ed = mesh::ed25519;
using Bytes = std::vector<std::uint8_t>;

namespace {
Bytes counting(std::size_t n, unsigned first = 1) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i)
        b[i] = static_cast<std::uint8_t>(first + i);
    return b;
}
// `write(out, cap)` must return 0 for every room below `size` and the same
// `size` bytes for every room from there on.
template <class Write>
Bytes at_every_size(std::size_t size, Write write) {
    Bytes first;
    bool ok = true;
    for (std::size_t cap = 0; cap <= size + 3; ++cap) {
        const std::unique_ptr<std::uint8_t[]> out(new std::uint8_t[cap]());
        const std::size_t n = write(out.get(), cap);
        ok = ok && n == (cap < size ? 0 : size);
        if (n != size) continue;
        const Bytes got(out.get(), out.get() + n);
        if (first.empty()) first = got;
        ok = ok && got == first;
    }
    CHECK(ok);
    return first;
}
// `read(data, n)` for every truncation: refused, except at the full size.
template <class Read>
bool only_complete(const Bytes& b, Read read) {
    for (std::size_t n = 0; n <= b.size(); ++n) {
        const Bytes part(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n));
        if (read(part.data(), n) != (n == b.size())) return false;
    }
    return true;
}

void meshcore_packets() {
    for (const auto route : {mc::route_flood, mc::route_transport_flood}) {
        mc::Packet p{};
        p.set(mc::type_txt, route);
        p.transport[0] = 0x1234;
        p.path_len = 3;
        p.path = {0xa1, 0xa2, 0xa3};
        const auto body = counting(20);
        std::copy(body.begin(), body.end(), p.payload.begin());
        p.payload_len = 20;
        const auto size = std::size_t{1 + 1 + 3 + 20} + (p.has_transport() ? 4u : 0u);
        const auto out =
            at_every_size(size, [&](auto* o, auto cap) { return mc::serialize(p, o, cap); });
        CHECK(mc::serialize(p, nullptr, 255) == 0);
        std::uint8_t room[300];
        auto bad = p;
        bad.path_len = 0xc1;  // reserved hash size
        CHECK(mc::serialize(bad, room, sizeof room) == 0);
        bad = p;
        bad.payload_len = 0;
        CHECK(mc::serialize(bad, room, sizeof room) == 0);
        bad.payload_len = mc::max_payload;
        CHECK(mc::serialize(bad, room, sizeof room) == size - 20 + mc::max_payload);
        bad.payload_len = mc::max_payload + 1;
        CHECK(mc::serialize(bad, room, sizeof room) == 0);
        // Everything shorter than header, path and one payload byte is refused.
        mc::Packet q{};
        for (std::size_t n = 0; n <= out.size(); ++n) {
            const Bytes part(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n));
            CHECK(mc::parse(part.data(), n, q) == (n > size - 20));
        }
        CHECK(q.payload_len == 20 && q.path_count() == 3 && q.path == p.path &&
              q.transport[0] == (p.has_transport() ? 0x1234 : 0));
    }
}

void meshcore_payloads() {
    mc::Secret secret{};
    for (std::size_t i = 0; i < secret.size(); ++i)
        secret[i] = static_cast<std::uint8_t>(i * 7);
    for (const std::size_t n : {1u, 15u, 16u, 17u, 32u}) {
        const auto in = counting(n);
        const std::size_t size = 2 + (n + 15) / 16 * 16;
        const auto out = at_every_size(size, [&](auto* o, auto cap) {
            return mc::encrypt_then_mac(secret, o, cap, in.data(), n);
        });
        const auto plain = at_every_size(size - 2, [&](auto* o, auto cap) {
            return mc::mac_then_decrypt(secret, o, cap, out.data(), out.size());
        });
        CHECK(Bytes(plain.begin(), plain.begin() + static_cast<std::ptrdiff_t>(n)) == in);
        std::uint8_t room[64];
        CHECK(only_complete(out, [&](const auto* d, auto k) {
            return mc::mac_then_decrypt(secret, room, sizeof room, d, k) != 0;
        }));
    }
    std::uint8_t room[64];
    const std::uint8_t one = 1;
    CHECK(mc::encrypt_then_mac(secret, room, sizeof room, &one, 0) == 0);
    CHECK(mc::encrypt_then_mac(secret, nullptr, 64, &one, 1) == 0);
    CHECK(mc::mac_then_decrypt(secret, nullptr, 64, room, 18) == 0);
    CHECK(mc::mac_then_decrypt(secret, room, 64, nullptr, 18) == 0);

    // Channel keys: 16 or 32 bytes, nothing else.
    const auto key = counting(33);
    for (std::size_t n = 0; n <= 33; ++n) {
        const auto c = mc::channel_from_key(key.data(), n);
        CHECK(c.set == (n == 16 || n == 32));
        if (!c.set) continue;
        CHECK(c.hash == mesh::Sha256::of(key.data(), n)[0]);
        for (std::size_t i = 0; i < 32; ++i)
            CHECK(c.secret[i] == (i < n ? key[i] : 0));
    }
    CHECK(!mc::channel_from_key(nullptr, 16).set);
    // The largest channel and direct payloads (whole AES blocks); one more is refused.
    mc::Packet p{};
    const auto big = counting(192);
    const auto ch = mc::public_channel();
    CHECK(mc::make_group(p, ch, big.data(), 176) && p.payload_len == 1 + 2 + 176);
    CHECK(!mc::make_group(p, ch, big.data(), 177));
    CHECK(mc::make_datagram(p, mc::type_txt, 1, 2, secret, big.data(), 176) &&
          p.payload_len == 2 + 2 + 176);
    CHECK(!mc::make_datagram(p, mc::type_txt, 1, 2, secret, big.data(), 177));

    // Path return: 1 + path + type + extra, or four random bytes without extra.
    const auto path = counting(4), extra = counting(6, 50);
    const std::uint8_t rnd[4] = {9, 8, 7, 6};
    auto body = at_every_size(1 + 4 + 1 + 6, [&](auto* o, auto cap) {
        return mc::path_body(o, cap, 0x42, path.data(), mc::type_ack, extra.data(), 6, rnd);
    });
    CHECK(body == (Bytes{0x42, 1, 2, 3, 4, mc::type_ack, 50, 51, 52, 53, 54, 55}));
    body = at_every_size(1 + 4 + 1 + 4, [&](auto* o, auto cap) {
        return mc::path_body(o, cap, 0x42, path.data(), mc::type_ack, nullptr, 0, rnd);
    });
    CHECK(body == (Bytes{0x42, 1, 2, 3, 4, 0xff, 9, 8, 7, 6}));
    CHECK(mc::path_body(room, sizeof room, 0xc1, path.data(), 0, nullptr, 0, rnd) == 0);
}

int text_length(const Bytes& b) {
    const Bytes exact(b.begin(), b.end());
    return mc::text_length(exact.data(), exact.size());
}
void meshcore_text() {
    // The first and last lead byte of every UTF-8 length, and the bytes beside them.
    const struct {
        unsigned lead;
        std::size_t length;  // 0 = never starts a character
    } leads[] = {{0x01, 0}, {0x08, 0}, {0x09, 1}, {0x0a, 1}, {0x0b, 0}, {0x0d, 1}, {0x0e, 0},
                 {0x1f, 0}, {0x20, 1}, {0x7f, 1}, {0x80, 0}, {0xbf, 0}, {0xc1, 0}, {0xc2, 2},
                 {0xdf, 2}, {0xe0, 3}, {0xef, 3}, {0xf0, 4}, {0xf4, 4}, {0xf5, 0}, {0xff, 0}};
    for (const auto& l : leads) {
        Bytes b{static_cast<std::uint8_t>(l.lead)};
        for (std::size_t n = 1; n <= 4; ++n) {
            CHECK(text_length(b) == (l.length == n ? static_cast<int>(n) : -1));
            b.push_back(0x80);
        }
    }
    CHECK(text_length({0xc2, 0x7f}) == -1 && text_length({0xc2, 0xc0}) == -1 &&
          text_length({0xc2, 0xbf}) == 2);
    CHECK(text_length({}) == 0 && text_length({0}) == 0 && text_length({'a', 0}) == 1);
    // After the first NUL: one extended attempt byte of 4..254, then zeros.
    CHECK(text_length({'a', 0, 3}) == -1 && text_length({'a', 0, 4}) == 1 &&
          text_length({'a', 0, 254, 0}) == 1 && text_length({'a', 0, 255}) == -1 &&
          text_length({'a', 0, 4, 4}) == -1);

    // Direct text: up to 160 bytes, two fewer when the attempt byte is added.
    ed::PublicKey sender{};
    std::uint32_t ack = 0;
    std::uint8_t out[5 + mc::max_text];
    const std::string full(mc::max_text + 1, 't');
    const auto body = [&](std::size_t n, unsigned attempt) {
        return mc::text_body(out, 1, static_cast<std::uint8_t>(attempt),
                             std::string_view(full).substr(0, n), sender, ack);
    };
    CHECK(body(0, 0) == 0 && body(1, 0) == 6);
    for (unsigned attempt = 0; attempt <= 3; ++attempt)
        CHECK(body(160, attempt) == 165 && out[4] == attempt && body(161, attempt) == 0);
    CHECK(body(158, 4) == 165 && out[4] == 0 && out[163] == 0 && out[164] == 4);
    CHECK(body(159, 4) == 0);
    // Channel text: "name: " counts; the text fills what is left.
    CHECK(mc::channel_body(out, 1, "Al", "hi") == 5 + 6 &&
          std::string(reinterpret_cast<char*>(out) + 5, 6) == "Al: hi");
    CHECK(mc::channel_body(out, 1, "Al", full) == 165);
    CHECK(mc::channel_body(out, 1, std::string(157, 'n'), full) == 165 && out[164] == 't');
    CHECK(mc::channel_body(out, 1, std::string(158, 'n'), "x") == 0);
}

void meshcore_adverts() {
    ed::Seed seed{};
    seed[0] = 7;
    ed::PublicKey pub{};
    ed::PrivateKey prv{};
    ed::keypair(seed, pub, prv);
    // Signed for real, with any app data: what read_advert makes of it.
    const auto read = [&](const Bytes& app, mc::Advert& out) {
        std::uint8_t msg[36 + mc::max_advert_data]{};
        const auto n = mc::advert_signed_part(msg, pub, 77, app.data(), app.size());
        mc::Packet p{};
        mc::assemble_advert(p, msg, n, ed::sign(prv, pub, msg, n));
        CHECK(p.payload_len == 100 + app.size() &&
              std::equal(app.begin(), app.end(), p.payload.begin() + 100));
        return mc::read_advert(p, out);
    };
    using mc::advert_name;
    const std::uint8_t name = mc::advert_chat | advert_name;
    mc::Advert a{};
    CHECK(read({name, 'A'}, a) && a.name.view() == "A" && !a.has_location);
    CHECK(!read({name}, a) && !read({mc::advert_chat, 'A'}, a) && !read({name, 0}, a));
    CHECK(read({name, 'A', 0, 'B'}, a) && a.name.view() == "A");
    Bytes located{
        static_cast<std::uint8_t>(name | mc::advert_location), 1, 0, 0, 0, 0xfe, 0xff, 0xff, 0xff};
    CHECK(!read(located, a));  // a place but no name
    located.push_back('Z');
    CHECK(read(located, a) && a.has_location && a.lat_e6 == 1 && a.lon_e6 == -2 &&
          a.name.view() == "Z");
    CHECK(!read({static_cast<std::uint8_t>(name | mc::advert_location), 1, 0, 0}, a));
    const auto features =
        static_cast<std::uint8_t>(name | mc::advert_feature1 | mc::advert_feature2);
    CHECK(!read({features, 1, 1, 2}, a) && !read({features, 1, 1, 2, 2}, a) &&
          read({features, 1, 1, 2, 2, 'F'}, a) && a.name.view() == "F");
    // The longest name: 31 bytes; a longer one is cut there.
    mc::Packet p{};
    CHECK(mc::make_advert(p, pub, prv, 1, mc::advert_chat, std::string(40, 'n')));
    CHECK(p.payload_len == 132 && mc::read_advert(p, a) && a.name.view() == std::string(31, 'n'));
    auto other = p;
    other.set(mc::type_txt, mc::route_flood);
    CHECK(!mc::read_advert(other, a));
    other = p;
    other.payload_len = 100;
    CHECK(!mc::read_advert(other, a));
}

void meshtastic_radio() {
    // LoRa time on air, by the Semtech formula: 13 bytes at SF7/125 kHz 4/5
    // with preamble 8 is 46.336 ms; SF12 with low data rate 1155.072 ms.
    mt::LoRaParams p{};
    p.bandwidth_hz = 125000;
    p.spreading_factor = 7;
    p.coding_rate = 5;
    p.preamble = 8;
    CHECK(mt::airtime_us(p, 13) == 46336);
    CHECK(mt::airtime_us(p, 12) == 41216);  // one block less: 28 symbols - 5
    p.spreading_factor = 12;
    p.low_data_rate = true;
    CHECK(mt::airtime_us(p, 13) == 1155072);
    CHECK(mt::airtime_us(p, 0) == 663552);  // no payload symbols beyond the CRC block
    p.bandwidth_hz = 0;
    CHECK(mt::airtime_us(p, 13) == 0);
    // Slots in a padded region (32): one step is the bandwidth and both sides.
    const mt::Channel def{};
    const auto first = mt::params({32, contacts::meshtastic::narrow_slow, 1}, def);
    const auto second = mt::params({32, contacts::meshtastic::narrow_slow, 2}, def);
    CHECK(first && second && second->frequency_hz - first->frequency_hz == 62500 + 2 * 10400);
    // Channels are the same only when everything is.
    mt::Channel a{}, b{};
    CHECK(a == b && !(a != b));
    b.name.assign("x");
    CHECK(a != b);
    b = a;
    b.key[0] = 2;
    CHECK(a != b);
    b = a;
    b.aead = true;
    CHECK(a != b);
    b = a;
    b.key_size = 16;
    CHECK(a != b);
}

void meshtastic_fields() {
    // Every field of Data, then unknown fields of every wire type in between.
    const Bytes all{0x08, 1, 0x12, 2, 'h', 'i',  0x18, 1, 0x35, 1, 0,    0, 0,
                    0x3d, 2, 0,    0, 0,   0x45, 3,    0, 0,    0, 0x48, 3};
    const Bytes unknown{0xf9, 1, 1,    2, 3, 4, 5, 6, 7, 8,  // 31: fixed64
                        0xf8, 1, 0x80, 1,                    // varint of two bytes
                        0xfa, 1, 2,    9, 9,                 // bytes
                        0xfd, 1, 1,    2, 3, 4};             // fixed32
    for (const bool before : {false, true}) {
        Bytes b = before ? unknown : all;
        const auto& rest = before ? all : unknown;
        b.insert(b.end(), rest.begin(), rest.end());
        const auto d = mt::decode_data(b.data(), b.size());
        REQUIRE(d);
        CHECK(d->portnum == 1 && d->payload_size == 2 && d->want_response && d->request_id == 1 &&
              d->reply_id == 2 && d->emoji == 3 && d->bitfield == 3);
    }
    // Groups (wire 3 and 4) and wire 6 and 7 do not exist here.
    for (const std::uint8_t wire : {3, 4, 6, 7}) {
        auto b = all;
        b.push_back(static_cast<std::uint8_t>(15 << 3 | wire));
        CHECK(!mt::decode_data(b.data(), b.size()));
    }
    // An unknown field cut short anywhere is refused.
    for (const Bytes& field : {Bytes{0x79, 1, 2, 3, 4, 5, 6, 7, 8}, Bytes{0x78, 0x80, 1},
                               Bytes{0x7a, 2, 9, 9}, Bytes{0x7d, 1, 2, 3, 4}})
        for (std::size_t cut = 0; cut <= field.size(); ++cut) {
            Bytes b(all);
            b.insert(b.end(), field.begin(), field.begin() + static_cast<std::ptrdiff_t>(cut));
            const Bytes exact(b.begin(), b.end());
            CHECK(mt::decode_data(exact.data(), exact.size()).has_value() ==
                  (cut == 0 || cut == field.size()));
        }
    // An ACK proof taken out of a Routing message, with room for exactly the rest.
    const Bytes routing{0x18, 0, 0x22, 8, 1, 2, 3, 4, 5, 6, 7, 8, 0x28, 5};
    for (std::size_t room = 0; room <= 6; ++room) {
        Bytes rest(room);
        auto size = room;
        const auto proof = mt::split_ack_proof(routing.data(), routing.size(), rest.data(), size);
        CHECK(proof.has_value() == (room >= 4));
        if (proof) CHECK(size == 4 && rest[0] == 0x18 && rest[2] == 0x28 && (*proof)[7] == 8);
    }
}

void meshtastic_frames() {
    const auto text = counting(10, 'a');
    mt::Data d{};
    d.portnum = mt::port_text;
    d.payload = text.data();
    d.payload_size = text.size();
    mt::Header h{};
    h.from = 5;
    h.id = 6;
    const auto preset = contacts::meshtastic::long_fast;
    mt::Channel plain{}, sealed{};
    sealed.aead = true;
    mt::PkiKey key{};
    key.fill(3);
    mt::Parsed p;
    const std::size_t data = 4 + text.size();
    // A plain frame has no checksum of its own, so only its length is checked.
    const auto open = at_every_size(
        16 + data, [&](auto* o, auto cap) { return mt::build(h, d, plain, preset, o, cap); });
    CHECK(only_complete(open, [&](const auto* f, auto n) {
        return mt::parse(f, n, plain, preset, p) && p.data.payload_size == 10;
    }));
    const auto aead = at_every_size(16 + data + mt::aead_tag, [&](auto* o, auto cap) {
        return mt::build(h, d, sealed, preset, o, cap);
    });
    CHECK(only_complete(aead,
                        [&](const auto* f, auto n) { return mt::parse(f, n, sealed, preset, p); }));
    const auto pki = at_every_size(16 + data + mt::pki_overhead, [&](auto* o, auto cap) {
        return mt::build_pki(h, d, key, 1, o, cap);
    });
    CHECK(only_complete(pki, [&](const auto* f, auto n) { return mt::parse_pki(f, n, key, p); }));
    // Could be a private message: channel 0, at least one byte, at most a frame.
    Bytes f(mt::max_frame + 1);
    for (std::size_t n = 0; n <= f.size(); ++n)
        CHECK(mt::maybe_pki(f.data(), n) == (n > 16 + mt::pki_overhead && n <= mt::max_frame));
    f[13] = 1;
    CHECK(!mt::maybe_pki(f.data(), 100) && !mt::maybe_pki(nullptr, 100));
}

void join_payloads() {
    using namespace contacts;
    // Every optional part on its own, by hand.
    const auto decode = [](Bytes tail, std::uint8_t flags = 0) {
        Bytes b{'M', 'J', 1, flags};
        b.insert(b.end(), tail.begin(), tail.end());
        const Bytes exact(b.begin(), b.end());
        return decode_join(exact.data(), exact.size());
    };
    const Bytes radio{1, 4, 1, 0, 0, 0};
    const auto with = [&](Bytes more) {
        more.insert(more.begin(), radio.begin(), radio.end());
        return more;
    };
    CHECK(decode(radio) && !decode({}));
    CHECK(!decode(with({9})) && !decode(with({9, 2, 1})) && decode(with({9, 2, 1, 1})));
    CHECK(decode(with({8, 0, 8, 0, 0, 0, 0, 0})));  // unknown tags may repeat
    CHECK(!decode(with({7, 0})));                   // tamper protection is version 2 only
    CHECK(!decode(with({2, 1, 'a', 2, 1, 'b'})));   // known ones may not
    CHECK(!decode(with({6, 0, 6, 0})) && decode(with({6, 0})) && !decode(with({6, 1, 0})));
    CHECK(!decode({2, 1, 'a'}) && !decode({3, 1, 1}) && !decode({6, 0}));  // no network
    CHECK(!decode(with({3, 1, 1, 6, 0})));  // a key both given and withheld
    const Bytes contact{4, 23, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,
                        0, 0,  0, 0, 0, 1, 9, 0, 0, 0, 1, 'M'};
    CHECK(decode(contact, 1) && !decode(contact, 0) && !decode(radio, 1) && !decode(contact, 3));
    auto channel_too = contact;
    channel_too.insert(channel_too.end(), {2, 1, 'a'});
    CHECK(!decode(channel_too, 1));  // a channel name without a network
    auto cut = contact;
    cut[1] = 22;
    CHECK(!decode(cut, 1));
}

void links_and_ndef() {
    using namespace contacts;
    Join j{};
    j.meshtastic = {1, meshtastic::long_fast, 0};
    std::uint8_t payload[join_payload_max];
    const auto n = encode(j, payload, sizeof payload);
    REQUIRE(n);
    at_every_size(n, [&](auto* o, auto cap) { return encode(j, o, cap); });
    // Text writers need one more byte for the terminator.
    const auto text_at_every_size = [](std::size_t size, auto write) {
        for (std::size_t cap = 0; cap <= size + 3; ++cap) {
            const std::unique_ptr<char[]> out(new char[cap]());
            CHECK(write(out.get(), cap) == (cap <= size ? 0 : size));
            if (cap > size) CHECK(std::strlen(out.get()) == size);
        }
    };
    for (std::size_t k = 1; k <= 6; ++k)
        text_at_every_size((k * 4 + 2) / 3,
                           [&](char* o, std::size_t cap) { return base64url(payload, k, o, cap); });
    const auto url_size = std::strlen(join_url_prefix) + (n * 4 + 2) / 3;
    text_at_every_size(url_size, [&](char* o, std::size_t cap) { return join_url(j, o, cap); });
    // The whole alphabet, both spellings of 62 and 63, and nothing else.
    const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::uint8_t raw[48];
    char back[80];
    CHECK(unbase64url(alphabet, raw, sizeof raw) == 48 && raw[0] == 0x00 && raw[1] == 0x10 &&
          raw[47] == 0xbf);
    CHECK(base64url(raw, 48, back, sizeof back) == 64 && alphabet == back);
    CHECK(unbase64url(alphabet, raw, 47) == 0);
    std::uint8_t three[3];
    CHECK(unbase64url("+/-_", three, 3) == 3 && three[0] == 0xfb && three[1] == 0xff &&
          three[2] == 0xbf);
    for (int c = 0; c < 256; ++c) {
        const std::string s{'A', static_cast<char>(c)};
        const bool known =
            alphabet.find(static_cast<char>(c)) != std::string::npos || c == '+' || c == '/';
        CHECK((unbase64url(s, three, 3) == 1) == known);
    }

    // One URI record: at most 255 payload bytes.
    const std::string url = "https://meshable.org/x";
    const auto record = at_every_size(4 + 1 + url.size() - 8,
                                      [&](auto* o, auto cap) { return ndef_uri(url, o, cap); });
    std::uint8_t big[300];
    CHECK(ndef_uri(std::string(254, 'u'), big, sizeof big) == 259 &&
          ndef_uri(std::string(255, 'u'), big, sizeof big) == 0);
    text_at_every_size(url.size(), [&](char* o, std::size_t cap) {
        return ndef_first_uri(record.data(), record.size(), o, cap);
    });
    char out[300];
    const auto uri = [&](const Bytes& m) {
        const Bytes exact(m.begin(), m.end());
        return std::string(out, ndef_first_uri(exact.data(), exact.size(), out, sizeof out));
    };
    CHECK(only_complete(
        record, [&](const auto* m, auto k) { return ndef_first_uri(m, k, out, sizeof out) != 0; }));
    // The long form (4-byte length), an ID, and records in front of it.
    const Bytes longer{0xc1, 1, 0, 0, 0, 4, 'U', 3, 'a', '.', 'b'};
    CHECK(uri(longer) == "http://a.b");
    CHECK(only_complete(
        longer, [&](const auto* m, auto k) { return ndef_first_uri(m, k, out, sizeof out) != 0; }));
    const Bytes with_id{0xd9, 1, 3, 2, 'U', 'i', 'd', 1, 'a', 'b'};
    CHECK(uri(with_id) == "http://www.ab");
    CHECK(only_complete(with_id, [&](const auto* m, auto k) {
        return ndef_first_uri(m, k, out, sizeof out) != 0;
    }));
    Bytes chain{0x99, 1, 2, 1, 'T', 'i', 7, 7};  // a text record with an ID, message begin
    chain.insert(chain.end(), {0x01, 1, 0, 0, 1, 0, 'T'});
    chain.insert(chain.end(), 256, 0xc1);  // and a long one of 256 bytes
    chain.insert(chain.end(), with_id.begin(), with_id.end());
    CHECK(uri(chain) == "http://www.ab");
    chain[0] |= 0x40;  // message end in the first record: nothing after it counts
    CHECK(uri(chain).empty());
    for (const std::uint8_t top : {0xff, 0x01}) {  // lengths far past the message
        auto wrong = longer;
        wrong[2] = top;
        CHECK(uri(wrong).empty());
    }
    CHECK(uri({0xd1, 1, 3, 'U', 0, 'a', 0x1f}).empty() &&
          uri({0xd1, 1, 3, 'U', 0, 'a', 0x7f}).empty() &&
          uri({0xd1, 1, 3, 'U', 0, ' ', '~'}) == " ~" && uri({0xd1, 1, 0, 'U'}).empty());

    // Type 2 tag area: short and long lengths, whole pages, every truncation.
    for (const std::size_t k : {1u, 254u, 255u, 256u, 300u}) {
        const auto message = counting(k);
        const std::size_t header = k < 255 ? 2 : 4, used = header + k;
        const auto area = at_every_size((used + 1 + 3) / 4 * 4, [&](auto* o, auto cap) {
            return type2_image(message.data(), k, o, cap);
        });
        for (std::size_t n2 = 0; n2 <= area.size(); ++n2) {
            const Bytes part(area.begin(), area.begin() + static_cast<std::ptrdiff_t>(n2));
            const std::uint8_t* msg = nullptr;
            std::size_t len = 0;
            CHECK(type2_ndef(part.data(), n2, msg, len) == (n2 >= used));
            if (n2 >= used) CHECK(len == k && msg == part.data() + header);
        }
    }
    CHECK(type2_image(big, 0xffff, big, 0x20000) == 0);
    const std::uint8_t* msg = nullptr;
    std::size_t len = 0;
    const Bytes nothing(8), ended{0xfe, 0x03, 1, 9}, lock{0x01, 1, 5, 0, 0x03, 1, 9};
    CHECK(!type2_ndef(nothing.data(), 8, msg, len) && !type2_ndef(ended.data(), 4, msg, len));
    CHECK(type2_ndef(lock.data(), lock.size(), msg, len) && len == 1 && *msg == 9);
}

contacts::Card full_card(std::uint8_t n) {
    contacts::Card c{};
    c.id.fill(n);
    c.model = contacts::Model::pager;
    c.firmware = {1, 2, 3};
    c.name.assign(std::string(contacts::name_max - 1, 'n') + static_cast<char>('a' + n));
    c.settings.meshtastic = {1, contacts::meshtastic::long_fast, 0x1234};
    c.settings.meshcore = contacts::meshcore::presets[0].settings;
    c.node = 0x01020300u + n;
    c.meshcore_key.fill(static_cast<std::uint8_t>(0x40 + n));
    return c;
}
void contact_cards() {
    using namespace contacts;
    const auto card = full_card(1);
    const std::size_t base = 4 + 16 + 4 + 1 + name_max + 6 + 12, size = base + 6 + 34;
    const auto bytes = at_every_size(size, [&](auto* o, auto cap) { return encode(card, o, cap); });
    CHECK(size <= card_max);
    // Cut between two extensions it is still a card (older firmware sent
    // fewer of them); cut anywhere else it is refused.
    for (std::size_t n = 0; n <= size; ++n) {
        const Bytes part(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
        const auto got = decode_card(part.data(), n);
        const bool seam =
            n == base - 18 || n == base - 12 || n == base || n == base + 6 || n == size;
        CHECK(got.has_value() == seam);
        if (n == size) CHECK(got && *got == card);
        if (n == base) CHECK(got && got->node == 0 && !got->has_meshcore_key());
    }
    // Every field counts when cards are compared.
    std::vector<Card> others(7, card);
    others[0].id[15] ^= 1;
    others[1].model = Model::tdeck_plus;
    others[2].firmware.patch ^= 1;
    others[3].name.assign("x");
    others[4].settings.meshtastic.slot ^= 1;
    others[5].node ^= 1;
    others[6].meshcore_key[31] ^= 1;
    for (const auto& o : others)
        CHECK(o != card && !(o == card) && encode(o, Bytes(200).data(), 200) >= base - 19);
    // An extension twice, or of another length; an unknown one is skipped.
    const auto with = [&](Bytes more) {
        Bytes b(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(base - 18));
        b.insert(b.end(), more.begin(), more.end());
        return decode_card(b.data(), b.size());
    };
    const Bytes parts[] = {Bytes(6, 1), Bytes(12, 1), Bytes(6, 1), Bytes(34, 1)};
    for (std::uint8_t tag = 1; tag <= 4; ++tag) {
        Bytes ext = parts[tag - 1];
        ext[0] = tag;
        ext[1] = static_cast<std::uint8_t>(ext.size() - 2);
        CHECK(with(ext));
        Bytes twice = ext;
        twice.insert(twice.end(), ext.begin(), ext.end());
        CHECK(!with(twice));
        auto shorter = ext;
        shorter.pop_back();
        --shorter[1];
        CHECK(!with(shorter));
        auto longer = ext;
        longer.push_back(1);
        ++longer[1];
        CHECK(!with(longer));
    }
    CHECK(with({9, 0, 9, 0}) && with({200, 3, 1, 2, 3}) && !with({200, 3, 1, 2}) && !with({200}));

    Frame f{};
    f.id = 0x0102030405060708;
    f.text.assign(std::string(text_max, 't'));
    f.sender = card.settings;
    const auto frame =
        at_every_size(frame_max, [&](auto* o, auto cap) { return encode(f, o, cap); });
    for (std::size_t n = 0; n <= frame.size(); ++n) {
        const Bytes part(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(decode_frame(part.data(), n).has_value() ==
              (n == frame_max || n == frame_max - 12 || n == frame_max - 18));
    }
    CHECK(!decode_frame(nullptr, 40));
}

void contact_book_and_record() {
    using namespace contacts;
    Saved s{};
    s.has_identity = true;
    s.id.fill(9);
    s.name.assign(std::string(name_max, 'm'));
    s.settings = full_card(0).settings;
    s.channel.name.assign("elevenchars");
    s.channel.key_size = 32;
    s.channel.key.fill(5);
    // Full: 16 people. A 17th is refused, a known one updated in its place.
    const auto address = [](std::uint8_t n) {
        Address a{};
        a.bytes = {n, 1, 2, 3, 4, 5};
        return a;
    };
    for (std::uint8_t n = 1; n <= ContactBook::capacity; ++n)
        CHECK((n % 2 ? s.book.put(address(n), full_card(n)) : s.book.put_remote(full_card(n))) ==
              ContactBook::Put::added);
    CHECK(s.book.full() && s.book.put(address(99), full_card(25)) == ContactBook::Put::full &&
          s.book.put_remote(full_card(25)) == ContactBook::Put::full);
    s.book.at(4)->heard = 7;
    s.book.at(4)->via = Via::all;
    auto changed = full_card(5);
    changed.name.assign("Renamed");
    changed.node = 0;  // unknown here: what was known stays
    changed.meshcore_key = {};
    CHECK(s.book.put_remote(changed) == ContactBook::Put::updated);
    CHECK(s.book.at(4)->card.name.view() == "Renamed" && s.book.at(4)->paired() &&
          s.book.at(4)->card.node == 0x01020305 && s.book.at(4)->card.has_meshcore_key() &&
          s.book.at(4)->heard == 7);
    auto remote = full_card(6);
    remote.name.assign("Six");
    CHECK(s.book.put_remote(remote) == ContactBook::Put::updated && s.book.at(5)->card == remote &&
          !s.book.at(5)->paired());
    CHECK(s.book.find_node(0x01020310) == s.book.at(15) && !s.book.find_node(0) &&
          s.book.find_meshcore(full_card(16).meshcore_key) == s.book.at(15) &&
          !s.book.find_meshcore({}) && s.book.at(16) == nullptr);

    // The largest record, at every size; and each saved field comes back.
    const auto n = encode(s, Bytes(saved_max).data(), saved_max);
    CHECK(n && n <= saved_max);
    const auto bytes = at_every_size(n, [&](auto* o, auto cap) { return encode(s, o, cap); });
    Saved back{};
    CHECK(decode(bytes.data(), n, back) == Load::ok && back.book.size() == 16);
    for (std::size_t i = 0; i < 16; ++i)
        CHECK(back.book.at(i)->card == s.book.at(i)->card &&
              back.book.at(i)->address == s.book.at(i)->address &&
              back.book.at(i)->via == s.book.at(i)->via &&
              back.book.at(i)->heard == s.book.at(i)->heard);
    CHECK(only_complete(bytes, [](const auto* d, auto k) {
        Saved out{};
        return decode(d, k, out) == Load::ok;
    }));
    // The same with a right checksum: every cut, and every changed byte of the
    // head either loads as what it says or is refused, never read past.
    const auto load = [](Bytes body, Saved& out) {
        const auto crc = crc32(body.data(), body.size());
        for (unsigned i = 0; i < 4; ++i)
            body.push_back(static_cast<std::uint8_t>(crc >> (8 * i)));
        const Bytes exact(body.begin(), body.end());
        return decode(exact.data(), exact.size(), out) == Load::ok;
    };
    const Bytes body(bytes.begin(), bytes.end() - 4);
    for (std::size_t k = 0; k < body.size(); ++k) {
        Saved out{};
        CHECK(!load(Bytes(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(k)), out));
    }
    CHECK(load(body, back));
    const auto edited = [&](std::size_t at, unsigned value) {
        auto b = body;
        b[at] = static_cast<std::uint8_t>(value);
        Saved out{};
        return load(b, out);
    };
    for (const std::size_t at : {0u, 1u, 2u, 5u, 6u, 7u})  // magic, count, reserved
        CHECK(!edited(at, body[at] + 1u) && !edited(at, body[at] - 1u));
    CHECK(!edited(3, 0) && !edited(3, 1) && !edited(3, 3) && !edited(24, name_max + 1));
    CHECK(!edited(4, body[4] & ~1u));  // an identity, but the flag says none
    CHECK(!edited(4, body[4] | 128) && !edited(25, 0x1f) && !edited(25, 0x7f));
    const std::size_t channel = 25 + name_max + 14, key = channel + 1 + 11;
    CHECK(!edited(channel, 12) && !edited(channel + 1, 0x1f) && !edited(key, 2) &&
          !edited(key, 15) && !edited(key, 33));
    const std::size_t first = key + 1 + 32;  // address type, 6 bytes, heard, via, length
    CHECK(!edited(first + 7, 8) && !edited(first + 8, 4) && !edited(first + 9, 0));
    // The same person or address twice.
    auto twice = s;
    twice.book = {};
    CHECK(twice.book.put(address(1), full_card(1)) == ContactBook::Put::added);
    Bytes one(saved_max);
    one.resize(encode(twice, one.data(), one.size()) - 4);
    const Bytes entry(one.begin() + static_cast<std::ptrdiff_t>(first), one.end());
    for (const bool same_id : {true, false}) {
        auto two = one;
        auto second = entry;
        if (same_id)
            second[1] = 77;
        else
            second[10 + 4] ^= 1;  // the first byte of the card's ID
        two.insert(two.end(), second.begin(), second.end());
        two[5] = 2;
        Saved out{};
        CHECK(!load(two, out));
        second[1] = 77;
        second[10 + 4] = 0x33;
        two = one;
        two.insert(two.end(), second.begin(), second.end());
        two[5] = 2;
        CHECK(load(two, out) && out.book.size() == 2);
    }
    // Each switch on its own.
    for (int bit = 1; bit < 256; bit *= 2) {
        if (bit == 64) continue;  // the channel's, only with a private key
        Saved t{};
        if (bit != 1) t.has_identity = false;
        if (bit == 1) {
            t.has_identity = true;
            t.id.fill(1);
            t.name.assign("a");
        }
        t.bluetooth = bit == 2;
        t.setup_done = bit == 4;
        t.lora = bit == 8;
        t.relay = bit == 16;
        t.meshcore = bit == 32;
        Bytes b(saved_max);
        const auto k = encode(t, b.data(), b.size());
        // Passing on is flag 16 when on and 128 when turned off.
        CHECK(k && b[4] == (bit | (t.relay ? 16 : 128)));
        Saved u{};
        CHECK(decode(b.data(), k, u) == Load::ok && u.has_identity == t.has_identity &&
              u.bluetooth == t.bluetooth && u.setup_done == t.setup_done && u.lora == t.lora &&
              u.relay == t.relay && u.meshcore == t.meshcore);
    }
    // Removing keeps the order of the others.
    CHECK(s.book.remove(0) && s.book.remove(7) && !s.book.remove(14) && s.book.size() == 14);
    std::string order;
    for (std::size_t i = 0; i < s.book.size(); ++i)
        order += static_cast<char>('A' + s.book.at(i)->card.id[0]);
    CHECK(order == "CDEFGHIKLMNOPQ");
}
}  // namespace

int main() {
    meshcore_packets();
    meshcore_payloads();
    meshcore_text();
    meshcore_adverts();
    meshtastic_radio();
    meshtastic_fields();
    meshtastic_frames();
    join_payloads();
    links_and_ndef();
    contact_cards();
    contact_book_and_record();
    return meshable_test::summary("codec_limits");
}
