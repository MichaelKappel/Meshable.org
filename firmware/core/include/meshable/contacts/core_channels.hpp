#pragma once
// MeshCore channels with a key of their own (v0.1.250), and the links the
// MeshCore apps share them with (docs/qr_codes.md, 0ec9083). A topic such as
// "#hiking" needs neither: its key comes from its name.
#include "card.hpp"
#include "records.hpp"
#include "../mesh/meshcore.hpp"
#include "../mesh/meshtastic.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace meshable::contacts {

struct PrivateChannel {
    Name name{};  // what people call it; only the key matters
    std::array<std::uint8_t, 16> key{};
    bool used() const noexcept { return !name.empty(); }
    mesh::meshcore::Channel channel() const noexcept {
        return used() ? mesh::meshcore::channel_from_key(key.data(), key.size())
                      : mesh::meshcore::Channel{};
    }
};
using PrivateChannels = std::array<PrivateChannel, records::private_slots>;

namespace core_link {
inline constexpr std::string_view channel_start = "meshcore://channel/add?",
                                  contact_start = "meshcore://contact/add?";
// The longest: "meshcore://contact/add?name=" + 3 x 20 + "&public_key=" + 64 + "&type=1",
// and its end.
inline constexpr std::size_t link_max = 28 + 60 + 12 + 64 + 7 + 1;

class Text {
public:
    Text(char* out, std::size_t cap) noexcept : out_(out), cap_(cap) {}
    Text& add(std::string_view s) noexcept {
        for (const char c : s)
            put(c);
        return *this;
    }
    // Letters, digits and - _ . ~ as they are; everything else as %XX.
    Text& encoded(std::string_view s) noexcept {
        for (const char c : s) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '-' || c == '_' || c == '.' || c == '~') {
                put(c);
            } else {
                put('%');
                hex(static_cast<std::uint8_t>(c), "0123456789ABCDEF");
            }
        }
        return *this;
    }
    Text& hex(const std::uint8_t* d, std::size_t n) noexcept {
        for (std::size_t i = 0; i < n; ++i)
            hex(d[i], "0123456789abcdef");
        return *this;
    }
    // Its length, or 0 when it did not fit.
    std::size_t done() noexcept {
        if (at_ >= cap_) return 0;
        out_[at_] = 0;
        return at_;
    }

private:
    void hex(std::uint8_t b, const char* digits) noexcept {
        put(digits[b >> 4]);
        put(digits[b & 15]);
    }
    void put(char c) noexcept {
        if (at_ < cap_) out_[at_] = c;
        ++at_;
    }
    char* out_;
    std::size_t cap_, at_{};
};
inline int digit(char c) noexcept {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}
// A form-encoded value ("+" is a space) as a name; empty when it is damaged.
inline Name name(std::string_view v) noexcept {
    std::uint8_t b[64];  // UTF-8: more bytes than the name has places
    std::size_t n = 0;
    for (std::size_t i = 0; i < v.size() && n < sizeof b; ++i) {
        if (v[i] == '%') {
            const int hi = i + 2 < v.size() ? digit(v[i + 1]) : -1,
                      lo = hi >= 0 ? digit(v[i + 2]) : -1;
            if (lo < 0) return {};
            b[n++] = static_cast<std::uint8_t>(hi << 4 | lo);
            i += 2;
        } else {
            b[n++] = v[i] == '+' ? std::uint8_t{' '} : static_cast<std::uint8_t>(v[i]);
        }
    }
    Name out{};
    mesh::meshtastic::assign_lossy(out, b, n);
    return out;
}
}  // namespace core_link

// The link the MeshCore apps add a channel from; whoever has it can read the
// channel. Returns its length, 0 when it does not fit.
inline std::size_t channel_link(const PrivateChannel& c, char* out, std::size_t cap) noexcept {
    return core_link::Text(out, cap)
        .add(core_link::channel_start)
        .add("name=")
        .encoded(c.name.view())
        .add("&secret=")
        .hex(c.key.data(), c.key.size())
        .done();
}
// The link they add a person from: nothing in it is secret.
inline std::size_t contact_link(const Name& name, const mesh::ed25519::PublicKey& key, char* out,
                                std::size_t cap) noexcept {
    return core_link::Text(out, cap)
        .add(core_link::contact_start)
        .add("name=")
        .encoded(name.view())
        .add("&public_key=")
        .hex(key.data(), key.size())
        .add("&type=1")
        .done();
}
// Reads a channel link. Fields it does not know (a region's scope) are left
// out; a channel without a name is called "Channel".
inline std::optional<PrivateChannel> parse_channel_link(std::string_view s) noexcept {
    const auto start = core_link::channel_start;
    if (s.substr(0, start.size()) != start) return std::nullopt;
    s.remove_prefix(start.size());
    if (const auto end = s.find(' '); end != s.npos) s = s.substr(0, end);
    PrivateChannel c{};
    bool secret = false;
    while (!s.empty()) {
        const auto end = s.find('&');
        const auto field = s.substr(0, end);
        s = end == s.npos ? std::string_view{} : s.substr(end + 1);
        if (field.substr(0, 5) == "name=") {
            c.name = core_link::name(field.substr(5));
        } else if (field.substr(0, 7) == "secret=") {
            const auto v = field.substr(7);
            if (v.size() != 2 * c.key.size()) return std::nullopt;
            for (std::size_t i = 0; i < c.key.size(); ++i) {
                const int hi = core_link::digit(v[2 * i]), lo = core_link::digit(v[2 * i + 1]);
                if (hi < 0 || lo < 0) return std::nullopt;
                c.key[i] = static_cast<std::uint8_t>(hi << 4 | lo);
            }
            secret = true;
        }
    }
    if (!secret) return std::nullopt;
    if (c.name.empty()) c.name.assign("Channel");
    return c;
}

// The record "corekeys": "MCK" 1, then per slot a length byte, the name and,
// unless the slot is free, the key. Beside "corechans", which versions before
// v0.1.250 rewrite without what they do not know.
inline std::size_t encode_private(const PrivateChannels& list, std::uint8_t* out) noexcept {
    std::memcpy(out, "MCK\x01", 4);
    std::size_t i = 4;
    for (const auto& c : list) {
        const auto len = c.name.size();
        out[i++] = static_cast<std::uint8_t>(len);
        if (!len) continue;
        std::memcpy(out + i, c.name.chars.data(), len);
        std::memcpy(out + i + len, c.key.data(), c.key.size());
        i += len + c.key.size();
    }
    return i;
}
inline PrivateChannels decode_private(const std::uint8_t* in, std::size_t n) noexcept {
    PrivateChannels list{};
    if (n < 4 || std::memcmp(in, "MCK\x01", 4) != 0) return list;
    std::size_t i = 4;
    for (auto& c : list) {
        if (i >= n) return list;
        const std::size_t len = in[i++];
        if (!len) continue;
        if (len > name_max || i + len + c.key.size() > n ||
            !c.name.assign({reinterpret_cast<const char*>(in + i), len}))
            return list;
        std::memcpy(c.key.data(), in + i + len, c.key.size());
        i += len + c.key.size();
    }
    return list;
}

}  // namespace meshable::contacts
