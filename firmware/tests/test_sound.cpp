// Sounds (v0.1.246): the chimes as samples, the player against a simulated
// speaker that can be slow, partial or broken, and the sound chip's register
// steps against the state LilyGO's own driver leaves behind.
#include "check.hpp"
#include "meshable/sound/chime.hpp"
#include "meshable/sound/es8311.hpp"
#include "meshable/sound/player.hpp"
#include "meshable/sound/vibration.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <vector>
using namespace meshable::sound;

constexpr Chime all_chimes[] = {Chime::alarm,  Chime::pairing, Chime::message, Chime::timer,
                                Chime::paired, Chime::channel, Chime::astray};
static_assert(std::size(all_chimes) == chime_count);

static std::vector<std::int16_t> render(Chime c, unsigned percent, std::size_t step = 64) {
    Bell bell;
    bell.start(c, percent);
    std::vector<std::int16_t> out;
    std::vector<std::int16_t> piece(step);
    while (const auto n = bell.fill(piece.data(), step))
        out.insert(out.end(), piece.begin(), piece.begin() + static_cast<std::ptrdiff_t>(n));
    return out;
}
static int peak(const std::vector<std::int16_t>& v) {
    int best = 0;
    for (const int x : v)
        best = std::max(best, std::abs(x));
    return best;
}

static void test_chimes_are_clean_tones() {
    for (const auto c : all_chimes) {
        const auto v = render(c, 100);
        CHECK(v.size() == length(c) && v.size() >= 160 * 16 && v.size() <= 1000 * 16);
        CHECK(v == render(c, 100, 1) && v == render(c, 100, 777));  // any buffer size
        CHECK(std::abs(int(v.front())) < 300 && std::abs(int(v.back())) < 300);
        // Nowhere a jump larger than the steepest slope of the tone itself.
        int jump = 0;
        for (std::size_t i = 1; i < v.size(); ++i)
            jump = std::max(jump, std::abs(int(v[i]) - int(v[i - 1])));
        CHECK(jump < 28000 * 8.1 * 1760 / 16000);
        CHECK(peak(v) <= 28000 && peak(v) > (c == Chime::channel ? 11000 : 22000));
        // As many waves per note as its pitch says, with no offset left over.
        std::size_t at = 0;
        long sum = 0;
        const auto s = score(c);
        for (const auto& note : s.notes) {
            unsigned crossings = 0;
            const auto n = note_samples(note);
            for (std::size_t i = at + 1; i < at + n; ++i)
                crossings += (v[i - 1] < 0) != (v[i] < 0);
            if (note.hz) {
                const double waves = double(note.hz) * note.ms / 1000;
                CHECK(std::fabs(crossings / 2.0 - waves) <= 1.6);
                CHECK(note.hz >= 850 && note.hz <= 1800);
            } else
                CHECK(std::all_of(v.begin() + long(at), v.begin() + long(at + n),
                                  [](auto x) { return x == 0; }));
            at += n;
        }
        for (const int x : v)
            sum += x;
        CHECK(std::labs(sum / long(v.size())) < 40);
    }
}

static void test_volume_steps_can_be_heard() {
    for (const auto c : all_chimes) {
        CHECK(peak(render(c, 0)) == 0);
        int before = 0;
        for (unsigned p = 20; p <= 100; p += 20) {
            const int now = peak(render(c, p));
            CHECK(now > before * 3 / 2 && (p == 20 || now < before * 2));
            before = now;
        }
    }
    // The website plays the same samples (backend/tests/check_sounds.js has this
    // table too): name, volume, samples and FNV-1a over them.
    const struct {
        Chime chime;
        unsigned volume, samples;
        std::uint32_t mark;
    } website[] = {
        {Chime::alarm, 20, 15680, 0x4bd3934au},   {Chime::alarm, 60, 15680, 0xea5d7a31u},
        {Chime::alarm, 100, 15680, 0xeb094640u},  {Chime::pairing, 20, 7680, 0x8ab228b6u},
        {Chime::message, 20, 5760, 0x98027b24u},  {Chime::timer, 20, 14080, 0x0c51c40cu},
        {Chime::paired, 20, 6400, 0xf51251adu},   {Chime::channel, 20, 2880, 0xd36c932au},
        {Chime::pairing, 60, 7680, 0x83db9c1au},  {Chime::message, 60, 5760, 0x8fb03c48u},
        {Chime::timer, 60, 14080, 0x37f5794cu},   {Chime::paired, 60, 6400, 0x37c777c8u},
        {Chime::channel, 60, 2880, 0x48a466a0u},  {Chime::pairing, 100, 7680, 0x66771019u},
        {Chime::message, 100, 5760, 0x293582beu}, {Chime::timer, 100, 14080, 0x14813060u},
        {Chime::paired, 100, 6400, 0xd8974928u},  {Chime::channel, 100, 2880, 0xc48768f8u},
        {Chime::astray, 20, 9600, 0x2b8c9197u},   {Chime::astray, 60, 9600, 0x9c01ea72u},
        {Chime::astray, 100, 9600, 0x37bb9275u},
    };
    for (const auto& w : website) {
        const auto v = render(w.chime, w.volume);
        std::uint32_t h = 2166136261u;
        for (const auto x : v)
            for (const unsigned shift : {0u, 8u})
                h = (h ^ (static_cast<std::uint16_t>(x) >> shift & 0xffu)) * 16777619u;
        CHECK(v.size() == w.samples && h == w.mark);
    }
    CHECK(gain(1) == gain(20) && gain(100) == gain(500) && gain(0) == 0);
    Bell bell;
    std::int16_t x[8];
    CHECK(bell.done() && bell.fill(x, 8) == 0);
    bell.start(Chime::message, 60);
    CHECK(!bell.done());
    bell.stop();
    CHECK(bell.done() && bell.fill(x, 8) == 0);
}

// Takes samples like a DMA ring and plays them in real time; when it runs
// empty, silence is heard, as on the devices.
struct FakeSpeaker final : Speaker {
    static constexpr std::size_t ring = 2048;
    std::size_t limit{ring};
    std::vector<std::int16_t> heard{};
    unsigned opens{}, closes{}, open_busy{}, close_busy{}, left{};
    bool on{}, stuck{}, open_fails{}, write_fails{}, too_much{}, close_fails{}, close_hangs{};
    bool cut{};  // switched off with samples of a chime still waiting
    std::vector<std::int16_t> queue{};

    Step open() noexcept override {
        if (!on && !left) left = open_busy + 1;
        if (open_fails) return Step::failed;
        if (--left) return Step::busy;
        ++opens;
        on = true;
        return Step::done;
    }
    std::optional<std::size_t> write(const std::int16_t* p, std::size_t n) noexcept override {
        CHECK(on && n && n <= Player::chunk);
        if (write_fails) return {};
        if (too_much) return n + 1;
        const auto k = std::min({n, limit, ring - queue.size()});
        queue.insert(queue.end(), p, p + k);
        return k;
    }
    Step close() noexcept override {
        if (close_hangs) return Step::busy;
        if (close_busy) {
            --close_busy;
            return Step::busy;
        }
        ++closes;
        cut = std::any_of(queue.begin(), queue.end(), [](auto x) { return x != 0; });
        queue.clear();
        on = false;
        left = 0;
        return close_fails ? Step::failed : Step::done;
    }
    std::size_t buffered() const noexcept override { return ring; }
    void play(std::size_t ms) {
        if (!on || stuck) return;
        const auto n = std::min(queue.size(), ms * 16);
        heard.insert(heard.end(), queue.begin(), queue.begin() + long(n));
        queue.erase(queue.begin(), queue.begin() + long(n));
        heard.insert(heard.end(), ms * 16 - n, 0);
    }
};
struct Rig {
    FakeSpeaker speaker{};
    Player player{speaker};
    std::uint64_t now{1000};
    // The main loop, `gap` ms per pass, until the player rests.
    unsigned run(unsigned gap = 10, unsigned most = 4000) {
        unsigned n = 0;
        for (; n < most && player.busy(); ++n) {
            player.step(now);
            now += gap;
            speaker.play(gap);
        }
        return n;
    }
    std::size_t notes() const {
        return static_cast<std::size_t>(std::count_if(speaker.heard.begin(), speaker.heard.end(),
                                                      [](auto x) { return x != 0; }));
    }
};

static std::vector<std::int16_t> trimmed(const std::vector<std::int16_t>& v) {
    const auto sounds = [](auto x) { return x != 0; };
    const auto first = std::find_if(v.begin(), v.end(), sounds);
    return {first, std::find_if(v.rbegin(), v.rend(), sounds).base()};
}
static void test_player_plays_whole_chimes() {
    for (const unsigned gap : {1u, 10u, 40u, 100u}) {
        Rig r;
        CHECK(!r.player.busy() && r.player.play(Chime::message) && r.player.busy());
        r.speaker.open_busy = 3;
        r.speaker.close_busy = 2;
        r.run(gap);
        // Heard to the last note, then switched off, whatever the loop does.
        CHECK(trimmed(r.speaker.heard) == trimmed(render(Chime::message, 60)));
        CHECK(r.speaker.opens == 1 && r.speaker.closes == 1 && !r.speaker.on && !r.speaker.cut);
        CHECK(r.player.state() == Player::State::idle && r.player.played() == 1);
        CHECK(r.now < 1000 + 360 + 128 + 12 * gap);
    }
    // A speaker that takes a few samples at a time gets the same ones.
    Rig r;
    r.speaker.limit = 37;
    CHECK(r.player.play(Chime::timer));
    r.run(1);
    CHECK(trimmed(r.speaker.heard) == trimmed(render(Chime::timer, 60)));
}

static void test_player_order_and_repeats() {
    Rig r;
    // Asked for in the wrong order and twice; the code to compare comes first.
    CHECK(r.player.play(Chime::channel) && r.player.play(Chime::message) &&
          r.player.play(Chime::message) && r.player.play(Chime::pairing));
    r.run();
    CHECK(r.player.played() == 3 && r.speaker.opens == 1 && r.speaker.closes == 1);
    std::vector<std::int16_t> want;
    for (const auto c : {Chime::pairing, Chime::message, Chime::channel}) {
        const auto v = render(c, 60);
        want.insert(want.end(), v.begin(), v.end());
        want.insert(want.end(), FakeSpeaker::ring, 0);
    }
    CHECK(trimmed(r.speaker.heard) == trimmed(want));
    // A busy channel is announced every 30 seconds, messages always.
    const auto channel_only = [&] {
        const auto before = r.player.played();
        CHECK(r.player.play(Chime::channel));
        r.run();
        return r.player.played() - before;
    };
    CHECK(channel_only() == 0);
    r.now += Player::channel_gap_ms;
    CHECK(channel_only() == 1 && channel_only() == 0);
    CHECK(r.player.play(Chime::message));
    r.run();
    CHECK(r.player.played() == 5);
}

static void test_player_silence() {
    Rig r;
    r.player.volume(0);
    CHECK(!r.player.play(Chime::message) && !r.player.busy());
    r.run();
    CHECK(!r.speaker.opens);
    r.player.volume(100);
    CHECK(r.player.play(Chime::message) && r.player.volume() == 100);
    for (unsigned i = 0; i < 8; ++i) {
        r.player.step(r.now += 10);
        r.speaker.play(10);
    }
    CHECK(r.player.state() == Player::State::playing && r.notes() > 100);
    // Turned off in the middle: the amplifier goes off next, and stays off.
    CHECK(r.player.play(Chime::timer));
    r.player.volume(0);
    CHECK(r.player.state() == Player::State::closing);
    r.player.step(r.now += 10);
    CHECK(r.speaker.closes == 1 && r.speaker.cut && !r.player.busy() && r.player.played() == 0);
    r.run();
    CHECK(r.speaker.opens == 1 && !r.player.failures());
    // The loop ends in the middle of a chime.
    r.player.volume(60);
    CHECK(r.player.play(Chime::message));
    r.player.step(r.now += 10);
    r.speaker.close_busy = 3;
    r.player.shut(r.now);
    CHECK(r.speaker.closes == 2 && !r.player.busy());
    // No speaker at all.
    Player none;
    CHECK(!none.present() && !none.play(Chime::message) && !none.busy());
    none.step(5);
    none.shut(6);
    CHECK(none.state() == Player::State::idle);
}

static void test_player_survives_a_broken_speaker() {
    // Every way to fail costs the chime and switches the speaker off again.
    const auto once = [](auto break_it, auto repair) {
        Rig r;
        break_it(r.speaker);
        CHECK(r.player.play(Chime::message) && r.player.play(Chime::timer));
        r.run();
        CHECK(r.player.failures() == 1 && r.player.played() == 0 && !r.speaker.on);
        CHECK(r.speaker.closes == 1 && !r.player.busy() && !r.player.broken());
        CHECK(r.player.failing());
        repair(r.speaker);
        CHECK(r.player.play(Chime::message));
        r.run();
        CHECK(r.player.played() == 1 && r.player.failures() == 1 && !r.player.failing());
    };
    once([](auto& s) { s.open_fails = true; }, [](auto& s) { s.open_fails = false; });
    once([](auto& s) { s.write_fails = true; }, [](auto& s) { s.write_fails = false; });
    once([](auto& s) { s.too_much = true; }, [](auto& s) { s.too_much = false; });
    once([](auto& s) { s.stuck = true; }, [](auto& s) { s.stuck = false; });
    once([](auto& s) { s.open_busy = 100000; },
         [](auto& s) {
             s.open_busy = 0;
             s.left = 0;
         });
    // Three in a row, and it is left alone; five minutes later one try, or at
    // once when the user changes the volume.
    Rig r;
    r.speaker.open_fails = true;
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(!r.player.broken() && r.player.play(Chime::message));
        r.run();
    }
    CHECK(r.player.broken() && !r.player.play(Chime::message) && r.player.failures() == 3);
    r.player.step(r.now);
    const auto since = r.now;
    r.player.step(r.now = since + Player::rest_ms - 1);
    CHECK(r.player.broken());
    r.player.step(r.now = since + Player::rest_ms);
    CHECK(!r.player.broken() && r.player.play(Chime::message));
    r.run();
    CHECK(r.player.broken() && r.player.failures() == 4);
    r.speaker.open_fails = false;
    r.player.volume(60);  // no change
    CHECK(r.player.broken());
    r.player.volume(80);
    CHECK(!r.player.broken() && r.player.play(Chime::message));
    r.run();
    CHECK(r.player.played() == 1 && !r.player.broken());
    // One that cannot be switched off is not switched on again.
    for (const bool hangs : {false, true}) {
        Rig q;
        q.speaker.close_fails = !hangs;
        q.speaker.close_hangs = hangs;
        CHECK(q.player.play(Chime::message));
        q.run();
        CHECK(q.player.broken() && q.player.failures() == 1 && !q.player.play(Chime::timer));
        CHECK(q.now < 1000 + 800 + 1200);
    }
}

// Anything the app, the user and a bad speaker can do, in any order: the
// speaker is only written to while it is on, and always ends up off.
static void test_player_random_walk() {
    std::mt19937 g(246);
    for (unsigned round = 0; round < 300; ++round) {
        Rig r;
        const auto chance = [&](unsigned n) { return g() % n == 0; };
        for (unsigned i = 0; i < 600; ++i) {
            if (chance(15)) (void)r.player.play(all_chimes[g() % chime_count]);
            if (chance(60)) r.player.volume(static_cast<unsigned>(g() % 6) * 20);
            if (chance(90)) r.player.stop();
            if (chance(80)) {
                r.speaker.open_fails = chance(3);
                r.speaker.write_fails = chance(3);
                r.speaker.close_fails = chance(4);
                r.speaker.stuck = chance(4);
                r.speaker.limit = chance(3) ? 1 + g() % 100 : FakeSpeaker::ring;
                r.speaker.close_busy = g() % 4;
            }
            const auto gap = 1 + g() % 60;
            r.player.step(r.now += gap);
            r.speaker.play(gap);
            CHECK(!r.speaker.on || r.player.busy());
        }
        r.speaker.close_fails = r.speaker.close_hangs = false;
        r.player.shut(r.now);
        CHECK(!r.speaker.on && !r.player.busy());
    }
}

// The chip as a register file.
struct FakeChip final : es8311::Bus {
    std::array<std::uint8_t, 256> reg{};
    unsigned transfers{}, fail_at{};
    bool codec_read(std::uint8_t r, std::uint8_t& v) noexcept override {
        if (++transfers == fail_at) return false;
        v = reg[r];
        return true;
    }
    bool codec_write(std::uint8_t r, std::uint8_t v) noexcept override {
        if (++transfers == fail_at) return false;
        reg[r] = v;
        return true;
    }
};
static void test_sound_chip_steps() {
    // What LilyGoLib 7217cf1b leaves behind after open, set_fs(16 bit, 16 kHz)
    // and enable in playback mode at 0 dB, from an all-zero chip. Compared
    // with its compiled source over 2000 random starting states on 2026-12-24.
    const std::map<int, int> vendor = {
        {0x00, 0x80}, {0x01, 0x3f}, {0x03, 0x10}, {0x04, 0x20}, {0x06, 0x03}, {0x08, 0xff},
        {0x09, 0x0c}, {0x0a, 0x4c}, {0x0d, 0x01}, {0x0e, 0x02}, {0x10, 0x1f}, {0x11, 0x7f},
        {0x13, 0x10}, {0x14, 0x1a}, {0x15, 0x40}, {0x16, 0x24}, {0x17, 0xbf}, {0x1b, 0x0a},
        {0x1c, 0x6a}, {0x32, 0xbf}, {0x37, 0x08}, {0x44, 0x58}};
    using R = es8311::Sequence::Result;
    const auto run = [](FakeChip& chip, const auto& list, unsigned& steps) {
        es8311::Sequence q;
        q.start(list);
        steps = 0;
        for (;;) {
            const auto before = chip.transfers;
            const auto result = q.step(chip);
            ++steps;
            CHECK(chip.transfers - before <= 2 * es8311::Sequence::per_step);
            if (result != R::more) return result;
        }
    };
    FakeChip chip;
    unsigned steps = 0;
    CHECK(run(chip, es8311::on, steps) == R::done && steps == 6);
    for (int i = 0; i < 256; ++i) {
        const auto it = vendor.find(i);
        CHECK(chip.reg[std::size_t(i)] == (it == vendor.end() ? 0 : it->second));
    }
    const auto on_transfers = chip.transfers;
    CHECK(run(chip, es8311::off, steps) == R::done && steps == 2);
    CHECK(chip.reg[0x32] == 0 && chip.reg[0x0E] == 0xFF && chip.reg[0x0D] == 0xFC &&
          chip.reg[0x01] == 0 && chip.reg[0x00] == 0x1F && chip.reg[0x12] == 2);
    // Switching on again from the resting chip gives the same registers.
    CHECK(run(chip, es8311::on, steps) == R::done && chip.reg[0x0D] == 1 && chip.reg[0x32] == 0xBF);
    // A transfer that fails ends the attempt right there.
    for (unsigned at = 1; at <= on_transfers; ++at) {
        FakeChip bad;
        bad.fail_at = at;
        CHECK(run(bad, es8311::on, steps) == R::failed && bad.transfers == at);
    }
    es8311::Sequence empty;
    CHECK(empty.step(chip) == R::done);
}

// The motor chip as registers and a power switch; turns only when both say so.
struct FakeMotor final : Motor {
    std::array<std::uint8_t, 256> reg{};
    bool power{};
    unsigned calls{}, fail_at{}, fail_from{~0u};
    bool ok() { return ++calls != fail_at && calls < fail_from; }
    bool motor_power(bool on) noexcept override {
        if (!ok()) return false;
        power = on;
        return true;
    }
    bool motor_read(std::uint8_t r, std::uint8_t& v) noexcept override {
        if (!ok() || !power) return false;
        v = reg[r];
        return true;
    }
    bool motor_write(std::uint8_t r, std::uint8_t v) noexcept override {
        if (!ok() || !power) return false;
        reg[r] = v;
        return true;
    }
    bool turning() const { return power && reg[0x01] == 0x05 && reg[0x02] == Vibration::strong; }
};
static void test_vibration() {
    FakeMotor motor;
    motor.reg[0x1A] = 0xB6;  // the chip's own start values, with the LRA bit set
    motor.reg[0x1D] = 0xA8;
    Vibration v;
    v.play(Chime::message);
    v.step(1);
    CHECK(!v.present() && !v.busy());
    v.attach(&motor);
    std::uint64_t now = 1000;
    // Lengths of turning and resting, as felt.
    const auto feel = [&](unsigned gap = 5) {
        std::vector<unsigned> spans;
        bool before = false;
        unsigned length = 0;
        for (unsigned i = 0; i < 2000 && (v.busy() || i < 3); ++i) {
            v.step(now += gap);
            if (motor.turning() != before) {
                if (before || !spans.empty()) spans.push_back(length);
                if (spans.empty()) spans.push_back(0);
                before = motor.turning();
                length = 0;
            }
            length += gap;
        }
        if (!spans.empty()) spans.erase(spans.begin());
        return spans;
    };
    v.play(Chime::message);
    CHECK((feel() == std::vector<unsigned>{180, 100, 180}));
    CHECK(!motor.power && motor.reg[0x02] == 0 && motor.reg[0x01] == 0x40);  // off, standby
    CHECK(motor.reg[0x1A] == 0x36 && motor.reg[0x1D] == 0xA0);  // plain motor, open loop, signed
    // The chip gets five milliseconds to wake before it is spoken to.
    motor.calls = 0;
    v.play(Chime::pairing);
    v.step(now);
    v.step(now + Vibration::wake_ms - 1);
    CHECK(motor.power && motor.calls == 1);
    v.step(now += Vibration::wake_ms);
    CHECK(motor.turning());
    v.stop();
    v.play(Chime::pairing);
    CHECK((feel() == std::vector<unsigned>{120, 80, 120, 80, 240}));
    v.play(Chime::timer);
    CHECK(feel().size() == 5 && !motor.power);
    v.play(Chime::channel);  // channels do not shake
    CHECK(feel().empty() && !v.busy());
    // The more important of two that wait; the one running is not cut short.
    v.play(Chime::paired);
    v.play(Chime::message);
    v.play(Chime::timer);
    v.step(now += 5);
    v.play(Chime::timer);
    v.play(Chime::paired);
    const auto both = feel();
    CHECK(both.size() == 9 && both[0] == 180 && both[4] == 300 && both[8] == 300);
    // Switched off in the middle: still at once, and nothing while it is off.
    v.play(Chime::message);
    for (int i = 0; i < 5; ++i)
        v.step(now += 5);
    CHECK(motor.turning());
    v.enable(false);
    CHECK(!motor.turning() && !motor.power && !v.busy());
    v.play(Chime::message);
    CHECK(feel().empty());
    v.enable(true);
    // Any one call that fails: it ends without power, and the next one works.
    motor.calls = 0;
    v.play(Chime::message);
    (void)feel();
    const auto whole = motor.calls;
    CHECK(whole == 14 && !v.failures());
    for (unsigned n = 1; n <= whole; ++n) {
        motor.calls = 0;
        motor.fail_at = n;
        v.play(Chime::message);
        (void)feel();
        CHECK(!motor.power && !v.busy() && !motor.turning());
        CHECK(motor.calls <= n + 4);                      // given up, not tried again
        CHECK(v.failures() == n - (n == whole ? 1 : 0));  // the last switch is tried twice
        motor.fail_at = 0;
        v.play(Chime::paired);
        // (Had even the stop been lost, the motor turns from power-up on.)
        const auto felt = feel();
        CHECK(felt.size() == 1 && felt[0] >= 90 && felt[0] <= 90 + Vibration::wake_ms);
        CHECK(!v.resting());
    }
    // One that never answers is left alone for five minutes after three tries.
    motor.fail_from = 0;
    for (int i = 0; i < 6; ++i) {
        v.play(Chime::message);
        (void)feel();
    }
    CHECK(v.resting() && v.failures() == whole - 1 + 3);
    motor.fail_from = ~0u;
    v.play(Chime::message);
    v.step(now += 5);
    CHECK(!v.busy());
    now += Vibration::rest_ms - 6000;
    v.play(Chime::message);
    CHECK(feel().empty());
    now += 6000;
    v.play(Chime::message);
    CHECK(feel().size() == 3 && !v.resting());
}

int main() {
    test_vibration();
    test_chimes_are_clean_tones();
    test_volume_steps_can_be_heard();
    test_player_plays_whole_chimes();
    test_player_order_and_repeats();
    test_player_silence();
    test_player_survives_a_broken_speaker();
    test_player_random_walk();
    test_sound_chip_steps();
    return meshable_test::summary("test_sound");
}
