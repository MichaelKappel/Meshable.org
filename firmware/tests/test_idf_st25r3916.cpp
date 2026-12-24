// ST25R3916 NFC reader driver against a simulated chip and tag (v0.1.242).
// The chip model answers the SPI protocol of the datasheet (register spaces A
// and B, FIFO load and read, direct commands, IRQ registers that clear when
// read, FIFO status) and passes each transmitted frame to a simulated NTAG
// (ISO 14443-A: REQA, two cascade levels of anticollision and select, READ of
// four pages, WRITE of one page with a 4-bit ACK). Checks: bring-up and the
// receiver settings, reading a real join tag back to its link, writing one
// and reading it from the tag's memory, and every way a tag or chip can fail.
#include "check.hpp"
#include "../native-idf/main/idf_st25r3916.hpp"
#include "meshable/contacts/join.hpp"
#include <string>
#include <vector>

using namespace meshable;
using native_nfc::IdfSt25r3916;
using Result = contacts::Nfc::Result;

namespace {
std::int64_t clock_us = 1000000;
}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us += 50;
}

namespace {
// NTAG213 by default: 45 pages, 144 data bytes from page 4.
struct Tag {
    std::array<std::uint8_t, 7> uid{0x04, 0x51, 0xA2, 0x13, 0x8C, 0x42, 0x80};
    std::vector<std::uint8_t> pages;  // 4 bytes per page
    bool present{true};
    bool ignore_writes{};  // ACKs but keeps the old data (verify must catch it)
    bool nak_writes{};
    int keep_page{-1};    // this page ACKs but keeps its old data
    int leave_after{-1};  // walks away after this many frames
    int frames{};
    int level{};  // cascade level reached by select
    explicit Tag(std::size_t data_bytes = 144, std::uint8_t lock = 0x00) {
        pages.assign(4 * (4 + data_bytes / 4 + 5), 0);
        pages[0] = uid[0];
        pages[1] = uid[1];
        pages[2] = uid[2];
        pages[3] = static_cast<std::uint8_t>(0x88 ^ uid[0] ^ uid[1] ^ uid[2]);
        pages[12] = 0xE1;  // capability container: NDEF, version 1.0
        pages[13] = 0x10;
        pages[14] = static_cast<std::uint8_t>(data_bytes / 8);
        pages[15] = lock;
    }
    void put_data(const std::uint8_t* d, std::size_t n) { std::memcpy(pages.data() + 16, d, n); }
    std::size_t page_count() const { return pages.size() / 4; }
    // The tag's answer to one frame, or nothing.
    bool answer(const std::vector<std::uint8_t>& f, bool reqa, std::vector<std::uint8_t>& out) {
        out.clear();
        if (!present || (leave_after >= 0 && frames >= leave_after)) return false;
        ++frames;
        if (reqa) {
            level = 0;
            out = {0x44, 0x00};  // ATQA: double-size UID
            return true;
        }
        if (f.size() == 2 && (f[0] == 0x93 || f[0] == 0x95) && f[1] == 0x20) {
            if (f[0] == 0x93)
                out = {0x88, uid[0], uid[1], uid[2]};
            else
                out = {uid[3], uid[4], uid[5], uid[6]};
            out.push_back(static_cast<std::uint8_t>(out[0] ^ out[1] ^ out[2] ^ out[3]));
            return true;
        }
        if (f.size() == 7 && (f[0] == 0x93 || f[0] == 0x95) && f[1] == 0x70) {
            level = f[0] == 0x93 ? 1 : 2;
            out = {static_cast<std::uint8_t>(level == 1 ? 0x04 : 0x00)};  // SAK: cascade bit
            return true;
        }
        if (level != 2) return false;  // not selected: commands are ignored
        if (f.size() == 2 && f[0] == 0x30) {
            for (std::size_t i = 0; i < 16; ++i)
                out.push_back(pages[(f[1] * 4u + i) % pages.size()]);
            return true;
        }
        if (f.size() == 6 && f[0] == 0xA2) {
            if (nak_writes || (pages[15] & 0x0F) || f[1] < 4 || f[1] >= page_count()) {
                out = {0x00};
                return true;
            }
            if (!ignore_writes && f[1] != keep_page)
                std::memcpy(pages.data() + f[1] * 4u, f.data() + 2, 4);
            out = {0x0A};
            return true;
        }
        return false;
    }
};

struct Chip {
    std::array<std::uint8_t, 64> a{}, b{};
    std::uint32_t irq{};
    std::vector<std::uint8_t> fifo_out, fifo_in;
    Tag* tag{};
    std::uint8_t identity{0x2A};  // ST25R3916, revision 2
    bool osc_never_ready{}, crc_error{}, collision{};
    int fail_at{-1}, calls{};
    std::vector<std::vector<std::uint8_t>> log;
    bool field_on() const { return (a[0x02] & 0x48) == 0x48; }

    void deliver(bool reqa) {
        std::vector<std::uint8_t> frame(fifo_out);
        const std::size_t want = static_cast<std::size_t>(a[0x22]) << 5 | a[0x23] >> 3;
        if (!reqa) frame.resize(std::min(frame.size(), want));
        fifo_in.clear();
        if (!field_on() || !tag || !tag->answer(frame, reqa, fifo_in)) {
            irq |= 0x4000;  // no-response timer expired
            return;
        }
        irq |= 0x10;  // end of receive
        if (crc_error) irq |= 0x800000;
        if (collision) irq |= 0x04;
    }
    esp_err_t transact(spi_transaction_t* t) {
        if (calls++ == fail_at) return ESP_ERR_INVALID_STATE;
        const auto* tx = static_cast<const std::uint8_t*>(t->tx_buffer);
        auto* rx = static_cast<std::uint8_t*>(t->rx_buffer);
        const std::size_t n = t->length / 8;
        log.emplace_back(tx, tx + n);
        std::memset(rx, 0, n);
        const std::uint8_t op = tx[0];
        if (op == 0xFB && n == 3) {
            b[tx[1] & 0x3f] = tx[2];
        } else if ((op & 0xC0) == 0x00) {  // write registers, space A
            for (std::size_t i = 1; i < n; ++i)
                a[(op + i - 1) & 0x3f] = tx[i];
        } else if ((op & 0xC0) == 0x40) {  // read registers, space A
            for (std::size_t i = 1; i < n; ++i) {
                const std::size_t r = ((op & 0x3f) + i - 1) & 0x3f;
                if (r >= 0x1a && r <= 0x1d) {  // IRQ status: reading clears
                    rx[i] = static_cast<std::uint8_t>(irq >> (8 * (r - 0x1a)));
                    irq &= ~(0xffu << (8 * (r - 0x1a)));
                } else if (r == 0x1e) {
                    rx[i] = static_cast<std::uint8_t>(fifo_in.size());
                } else if (r == 0x1f) {
                    rx[i] = static_cast<std::uint8_t>((fifo_in.size() >> 8) << 6);
                } else if (r == 0x31) {
                    rx[i] = (a[0x02] & 0x80) && !osc_never_ready ? 0x10 : 0x00;
                } else if (r == 0x3f) {
                    rx[i] = identity;
                } else {
                    rx[i] = a[r];
                }
            }
        } else if (op == 0x80) {  // FIFO load
            fifo_out.assign(tx + 1, tx + n);
        } else if (op == 0x9F) {  // FIFO read
            for (std::size_t i = 1; i < n && i - 1 < fifo_in.size(); ++i)
                rx[i] = fifo_in[i - 1];
        } else if (n == 1) {  // direct commands
            switch (op) {
                case 0xC1:  // set default
                    a.fill(0);
                    b.fill(0);
                    break;
                case 0xDB:  // clear FIFO
                    fifo_out.clear();
                    fifo_in.clear();
                    break;
                case 0xC4:
                case 0xC5:
                    deliver(false);
                    break;
                case 0xC6:
                    deliver(true);
                    break;
                default:
                    break;
            }
        }
        return ESP_OK;
    }
    // Frames the tag was sent: FIFO loads (command byte first).
    std::vector<std::vector<std::uint8_t>> frames() const {
        std::vector<std::vector<std::uint8_t>> out;
        for (const auto& t : log)
            if (!t.empty() && t[0] == 0x80) out.emplace_back(t.begin() + 1, t.end());
        return out;
    }
    bool wrote(std::uint8_t reg, std::uint8_t v) const {
        for (const auto& t : log)
            if (t.size() == 2 && t[0] == reg && t[1] == v) return true;
        return false;
    }
    bool wrote_b(std::uint8_t reg, std::uint8_t v) const {
        for (const auto& t : log)
            if (t.size() == 3 && t[0] == 0xFB && t[1] == reg && t[2] == v) return true;
        return false;
    }
};

Chip* chip = nullptr;
esp_err_t hook(spi_device_handle_t, spi_transaction_t* t) {
    return chip->transact(t);
}

struct Board final : native_nfc::NfcBoard {
    FakeSpiDevice dev{};
    bool ready{true}, powered{}, power_ok{true};
    unsigned power_ons{};
    bool nfc_ready() noexcept override { return ready; }
    bool nfc_power(bool on) noexcept override {
        if (on) ++power_ons;
        powered = on && power_ok;
        return on ? power_ok : true;
    }
    spi_device_handle_t nfc_spi() noexcept override { return &dev; }
};

struct Rig {
    Chip c;
    Tag tag;
    Board board;
    IdfSt25r3916 nfc{board};
    explicit Rig(Tag t = Tag{}) : tag(std::move(t)) {
        c.tag = &tag;
        chip = &c;
        sdk_spi_stub::polling_hook = hook;
    }
    // Polls (150 ms apart) until something other than pending, or gives up.
    Result run(std::uint8_t* out, std::size_t cap, std::size_t& size, int tries = 20) {
        Result r = Result::pending;
        for (int i = 0; i < tries && r == Result::pending; ++i) {
            clock_us += 200000;
            r = nfc.poll(out, cap, size);
        }
        return r;
    }
};

const std::string link = "https://meshable.org/j#AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyAh";

std::vector<std::uint8_t> join_image(const std::string& url) {
    std::uint8_t ndef[600], area[700];
    const auto n = contacts::ndef_uri(url, ndef, sizeof ndef);
    const auto a = contacts::type2_image(ndef, n, area, sizeof area);
    return {area, area + a};
}
std::string link_in(const std::uint8_t* area, std::size_t n) {
    const std::uint8_t* msg = nullptr;
    std::size_t len = 0;
    char url[700]{};
    if (!contacts::type2_ndef(area, n, msg, len)) return {};
    return contacts::ndef_first_uri(msg, len, url, sizeof url) ? std::string(url) : std::string();
}
}  // namespace

int main() {
    std::uint8_t out[1024];
    std::size_t size = 0;
    {
        // Bring-up: identity, oscillator, NFC-A receiver settings; off when idle.
        Rig r;
        CHECK(r.nfc.poll(out, sizeof out, size) == Result::unavailable);  // not started
        CHECK(r.nfc.start_read() && r.board.powered);
        CHECK(r.c.log[0] == std::vector<std::uint8_t>{0xC1});  // set default first
        CHECK(r.c.wrote(0x01, 0x98));                          // 3 V supply, MISO pull-downs
        CHECK(r.c.wrote(0x16, 0) && r.c.wrote(0x19, 0));       // IRQ masks open
        CHECK(r.c.a[0x03] == 0x08 && r.c.a[0x0b] == 0x08 && r.c.a[0x0c] == 0x2d);
        CHECK(r.c.wrote_b(0x0c, 0x51) && r.c.wrote_b(0x30, 0x40) && r.c.wrote_b(0x33, 0x03));
        CHECK((r.c.a[0x02] & 0x80) && !r.c.field_on());     // oscillator on, field off until a try
        CHECK(r.c.a[0x10] == 0x04 && r.c.a[0x11] == 0x23);  // no-response timer about 5 ms
        r.nfc.stop();
        CHECK(!r.board.powered && r.c.a[0x02] == 0x00);
        CHECK(r.nfc.poll(out, sizeof out, size) == Result::unavailable);
    }
    {
        // Reading a join tag: two cascade levels, the link comes back whole.
        Tag t;
        const auto img = join_image(link);
        t.put_data(img.data(), img.size());
        Rig r(t);
        CHECK(r.nfc.start_read());
        CHECK(r.run(out, sizeof out, size) == Result::read);
        CHECK(link_in(out, size) == link);
        CHECK(size >= img.size() - 3 && size <= 144);  // stops after the terminator
        CHECK(!r.c.field_on());                        // field off between tries
        const auto f = r.c.frames();
        CHECK(f.size() >= 5);
        if (f.size() >= 5) {
            CHECK((f[0] == std::vector<std::uint8_t>{0x93, 0x20}));
            CHECK(f[1].size() == 7 && f[1][0] == 0x93 && f[1][1] == 0x70 && f[1][2] == 0x88);
            CHECK((f[2] == std::vector<std::uint8_t>{0x95, 0x20}));
            CHECK(f[3].size() == 7 && f[3][2] == t.uid[3] && f[3][5] == t.uid[6]);
            CHECK((f[4] == std::vector<std::uint8_t>{0x30, 3}));  // capability container first
        }
        // The result stays until the next start, and a small buffer gets a prefix.
        std::uint8_t small[8];
        CHECK(r.nfc.poll(small, sizeof small, size) == Result::read && size == 8);
        CHECK(small[0] == 0x03);
    }
    {
        // A long NDEF message (256 bytes: the 3-byte TLV length) reads to its end.
        Tag t(496);  // NTAG215
        const std::string longer = "https://meshable.org/j#" + std::string(236, 'A');
        const auto img = join_image(longer);
        CHECK(img[1] == 0xFF);
        t.put_data(img.data(), img.size());
        Rig r(t);
        CHECK(r.nfc.start_read() && r.run(out, sizeof out, size) == Result::read);
        CHECK(link_in(out, size) == longer);
    }
    {
        // Writing: every page lands on the tag, then verifies by reading back.
        Rig r;
        const auto img = join_image(link);
        CHECK(r.nfc.start_write(img.data(), img.size()));
        CHECK(r.run(out, sizeof out, size) == Result::written);
        CHECK(std::memcmp(r.tag.pages.data() + 16, img.data(), img.size()) == 0);
        CHECK(link_in(r.tag.pages.data() + 16, 144) == link);
        unsigned writes = 0;
        for (const auto& f : r.c.frames())
            if (f.size() == 6 && f[0] == 0xA2) ++writes;
        CHECK(writes == img.size() / 4);
        // Bad write areas are refused before the reader powers up.
        const auto ons = r.board.power_ons;
        CHECK(!r.nfc.start_write(nullptr, 4) && !r.nfc.start_write(img.data(), 0));
        CHECK(!r.nfc.start_write(img.data(), 6) && r.board.power_ons == ons);
    }
    {
        // v0.1.244: any length up to the largest, onto a tag that holds other
        // data: only the pages written are compared, what follows stays.
        for (const std::size_t n : {4u, 12u, 16u, 20u, 32u, 880u, 888u}) {
            Tag used(888);
            for (std::size_t i = 16; i < used.pages.size(); ++i)
                used.pages[i] = 0x55;
            std::vector<std::uint8_t> area(n);
            for (std::size_t i = 0; i < n; ++i)
                area[i] = static_cast<std::uint8_t>(i * 3 + 1);
            Rig r(used);
            CHECK(r.nfc.start_write(area.data(), n));
            CHECK(r.run(out, sizeof out, size) == Result::written);
            CHECK(std::equal(area.begin(), area.end(), r.tag.pages.begin() + 16));
            CHECK(r.tag.pages[16 + n] == 0x55);
            // The last page did not take: seen, whatever the length.
            Rig worn(used);
            CHECK(worn.nfc.start_write(area.data(), n));
            worn.tag.keep_page = static_cast<int>(4 + n / 4 - 1);
            CHECK(worn.run(out, sizeof out, size) == Result::failed);
        }
        std::vector<std::uint8_t> over(892);
        Rig r(Tag(888));
        CHECK(!r.nfc.start_write(over.data(), over.size()));
        // Reading stops with the block that completes the message.
        for (const std::size_t length : {1u, 13u, 14u, 29u, 30u, 254u, 255u, 300u}) {
            const std::size_t used = (length < 255 ? 2 : 4) + length + 1;
            std::vector<std::uint8_t> ndef(length, 0xd1), image(800);
            const auto n = contacts::type2_image(ndef.data(), length, image.data(), image.size());
            Tag t(888);
            t.put_data(image.data(), n);
            Rig q(t);
            CHECK(q.nfc.start_read() && q.run(out, sizeof out, size) == Result::read);
            CHECK(size == (used + 15) / 16 * 16);
            CHECK(
                std::equal(image.begin(), image.begin() + static_cast<std::ptrdiff_t>(used), out));
        }
    }
    {
        // Tag problems: read-only (capability container write access 0xF, as
        // NFC Forum Type 2 marks it), too small, unformatted, NAK, writes that do not stick.
        const auto img = join_image(link);
        Rig locked(Tag(144, 0x0F));
        CHECK(locked.nfc.start_write(img.data(), img.size()));
        CHECK(locked.run(out, sizeof out, size) == Result::locked);
        Rig tiny(Tag(48));
        CHECK(tiny.nfc.start_write(img.data(), img.size()));
        CHECK(tiny.run(out, sizeof out, size) == Result::too_small);
        Tag blank;
        blank.pages[12] = 0x00;  // no capability container
        Rig unformatted(blank);
        CHECK(unformatted.nfc.start_read() &&
              unformatted.run(out, sizeof out, size) == Result::failed);
        Rig unformatted_w(blank);
        CHECK(unformatted_w.nfc.start_write(img.data(), img.size()));
        CHECK(unformatted_w.run(out, sizeof out, size) == Result::failed);
        Tag nak;
        nak.nak_writes = true;
        Rig n(nak);
        CHECK(n.nfc.start_write(img.data(), img.size()) &&
              n.run(out, sizeof out, size) == Result::failed);
        Tag stuck;
        stuck.ignore_writes = true;
        Rig s(stuck);
        CHECK(s.nfc.start_write(img.data(), img.size()) &&
              s.run(out, sizeof out, size) == Result::failed);
    }
    {
        // No tag: keeps looking (pending), field off between tries; one arrives later.
        Tag t;
        t.present = false;
        const auto img = join_image(link);
        t.put_data(img.data(), img.size());
        Rig r(t);
        CHECK(r.nfc.start_read());
        CHECK(r.run(out, sizeof out, size, 10) == Result::pending && !r.c.field_on());
        r.tag.present = true;
        CHECK(r.run(out, sizeof out, size) == Result::read && link_in(out, size) == link);
        // Tries are spaced: two polls in the same instant make one attempt.
        Rig q(t);
        q.tag.present = false;
        CHECK(q.nfc.start_read());
        clock_us += 200000;
        (void)q.nfc.poll(out, sizeof out, size);
        const auto calls = q.c.calls;
        (void)q.nfc.poll(out, sizeof out, size);
        CHECK(q.c.calls == calls);
    }
    {
        // A tag pulled away at any frame: never a wrong result. Before the data
        // starts it keeps looking; in the middle of a read or write it fails.
        const auto img = join_image(link);
        for (int write = 0; write < 2; ++write)
            for (int leave = 0; leave < 30; ++leave) {
                Tag t;
                t.put_data(img.data(), img.size());
                t.leave_after = leave;
                Rig r(t);
                CHECK(write ? r.nfc.start_write(img.data(), img.size()) : r.nfc.start_read());
                const auto res = r.run(out, sizeof out, size, 6);
                CHECK(res == Result::pending || res == Result::failed ||
                      (res == Result::read && link_in(out, size) == link) ||
                      res == Result::written);
                if (leave <= 5) CHECK(res == Result::pending);  // still at REQA, select, CC
            }
    }
    {
        // Receive errors (CRC, collision outside anticollision) never pass as data.
        const auto img = join_image(link);
        Tag t;
        t.put_data(img.data(), img.size());
        Rig crc(t);
        crc.c.crc_error = true;
        CHECK(crc.nfc.start_read() && crc.run(out, sizeof out, size, 6) == Result::pending);
        Rig col(t);
        col.c.collision = true;  // anticollision tolerates it; select and READ do not
        CHECK(col.nfc.start_read() && col.run(out, sizeof out, size, 6) == Result::pending);
    }
    {
        // Chip problems: another chip, no oscillator, no power, bus down, SPI
        // failure at every step of bring-up. start fails, power goes off.
        Rig other;
        other.c.identity = 0x50;
        CHECK(!other.nfc.start_read() && !other.board.powered);
        Rig b(Tag{});
        b.c.identity = 0x31;  // ST25R3916B
        CHECK(b.nfc.start_read());
        Rig osc;
        osc.c.osc_never_ready = true;
        const auto before = clock_us;
        CHECK(!osc.nfc.start_read() && !osc.board.powered && clock_us - before < 100000);
        Rig power;
        power.board.power_ok = false;
        CHECK(!power.nfc.start_read() && power.c.log.empty());
        Rig bus;
        bus.board.ready = false;
        CHECK(!bus.nfc.start_read() && !bus.board.powered);
        int total = 0;
        {
            Rig clean;
            CHECK(clean.nfc.start_read());
            total = clean.c.calls;
        }
        CHECK(total >= 25);
        for (int at = 0; at < total; ++at) {
            Rig r;
            r.c.fail_at = at;
            CHECK(!r.nfc.start_read() && !r.board.powered);
            CHECK(r.nfc.poll(out, sizeof out, size) == Result::unavailable);
        }
        // An SPI failure while reading a tag is a missed try, not a result.
        const auto img = join_image(link);
        for (int k = 0; k < 40; ++k) {
            Tag t;
            t.put_data(img.data(), img.size());
            Rig r(t);
            CHECK(r.nfc.start_read());
            r.c.fail_at = r.c.calls + k;
            const auto res = r.run(out, sizeof out, size, 4);
            CHECK(res == Result::pending || res == Result::failed ||
                  (res == Result::read && link_in(out, size) == link));
        }
    }
    {
        // Tag memory is untrusted: random capability containers, lengths and
        // contents, on tags of every size up to NTAG216. The reader never
        // reads past its buffer or returns more than the tag declares. (This
        // found the v0.1.242 overrun: a container claiming more than 888
        // bytes wrote past the read buffer, inside the object where ASan
        // cannot see it; the result size gave it away.)
        std::uint64_t seed = 0x243f6a8885a308d3ull;
        auto next = [&seed] {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            return seed;
        };
        int reads = 0;
        for (int k = 0; k < 400; ++k) {
            const std::size_t bytes = 8 * (1 + next() % 111);  // 8 to 888 data bytes
            Tag t(bytes);
            for (std::size_t i = 16; i < t.pages.size(); ++i)
                t.pages[i] = static_cast<std::uint8_t>(next());
            if (next() % 2) t.pages[16] = 0x03;       // often an NDEF TLV
            if (next() % 4 == 0) t.pages[17] = 0xFF;  // long length form
            if (next() % 3 == 0) t.pages[14] = static_cast<std::uint8_t>(next());  // CC size lies
            if (next() % 8 == 0) t.pages[12] = static_cast<std::uint8_t>(next());  // not E1
            const std::size_t declared = t.pages[12] == 0xE1 ? t.pages[14] * 8u : 0;
            Rig r(t);
            CHECK(r.nfc.start_read());
            const auto res = r.run(out, sizeof out, size, 3);
            CHECK(res == Result::read || res == Result::failed || res == Result::pending);
            if (res == Result::read) {
                ++reads;
                CHECK(size > 0 && size <= declared && size <= 888);
            }
        }
        CHECK(reads > 100);
    }
    sdk_spi_stub::polling_hook = nullptr;
    return meshable_test::summary("idf_st25r3916");
}
