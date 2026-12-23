// Deterministic host-only model checks; no radio, device, or filesystem access.
#include "dualmesh/inbox.hpp"
#include "dualmesh/lora_airtime.hpp"
#include "app/countdown.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>
#include <string>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::pager_app;
static std::uint32_t seed{}, rng{};
static unsigned step{};
std::uint32_t next() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
void inbox_model() {
    struct Entry {
        std::uint32_t id;
        Network net;
        std::string text;
        bool unread{true};
    };
    Inbox box;
    std::vector<Entry> model;
    std::uint32_t id = 1, rejected = 0;
    IncomingMessage got{};
    auto equal = [&](const Entry& e) {
        CHECK(got.local_id == e.id && got.network == e.net && got.text.view() == e.text &&
              got.sender.view() == "p" && got.unread == e.unread);
    };
    for (step = 0; step < 10000; ++step) {
        auto op = next() % 12;
        auto net = next() % 2 ? Network::meshcore : Network::meshtastic;
        if (op < 5) {
            auto text = std::to_string(step);
            auto result = box.receive(net, "p", text);
            if (model.size() == inbox_capacity) {
                CHECK(result == Error::full);
                ++rejected;
            } else {
                CHECK(result == Error::none);
                model.push_back({id++, net, text});
            }
        } else if (op == 5) {
            CHECK(box.pop(got) == !model.empty());
            if (!model.empty()) {
                equal(model.front());
                model.erase(model.begin());
            }
        } else if (op == 6 || op == 7) {
            auto target = (model.empty() || next() % 3 == 0) ? 0 : model[next() % model.size()].id;
            auto it =
                std::find_if(model.begin(), model.end(), [&](auto& e) { return e.id == target; });
            CHECK(box.remove(target, got) == (it != model.end()));
            if (it != model.end()) {
                equal(*it);
                model.erase(it);
            }
            CHECK(!box.find(target, got));
        } else if (op == 8) {
            CHECK(box.receive(net, "", "invalid") == Error::invalid);
        } else if (op == 9) {
            CHECK(box.receive(static_cast<Network>(99), "p", "invalid") == Error::invalid);
        } else {
            auto target = (model.empty() || next() % 3 == 0) ? 0 : model[next() % model.size()].id;
            auto it =
                std::find_if(model.begin(), model.end(), [&](auto& e) { return e.id == target; });
            CHECK(box.set_unread(target, op == 10) == (it != model.end()));
            if (it != model.end()) it->unread = op == 10;
        }
        for (auto n : {Network::meshtastic, Network::meshcore})
            CHECK(box.unread(n) ==
                  static_cast<std::size_t>(std::count_if(model.begin(), model.end(), [&](auto& e) {
                      return e.net == n && e.unread;
                  })));
        CHECK(box.pending() == model.size() && box.rejected() == rejected);
        CHECK(box.peek(got) == !model.empty());
        if (!model.empty()) equal(model.front());
        for (std::size_t i = 0; i < model.size(); ++i) {
            CHECK(box.at(i, got));
            equal(model[i]);
            CHECK(box.find(model[i].id, got));
            equal(model[i]);
        }
        CHECK(!box.at(model.size(), got));
    }
}
void countdown_model() {
    // Reference uses duration remaining, not a deadline; resets on cancellation.
    for (unsigned trial = 0; trial < 100; ++trial) {
        Countdown c;
        unsigned choice = 0;
        const unsigned minutes[]{1, 5, 15, 30, 60};
        CountdownState state = CountdownState::ready;
        CountdownAlert alert = CountdownAlert::none;
        std::uint64_t remaining = 0, now = 0;
        bool observed = false;
        for (unsigned i = 0; i < 100; ++i) {
            step = trial * 100 + i;
            unsigned op = next() % 10;
            if (op < 2) {
                bool allowed = state == CountdownState::ready;
                CHECK(c.choose(op == 0) == allowed);
                if (allowed) choice = (choice + (op == 0 ? 1 : 4)) % 5;
            } else if (op == 2) {
                bool allowed = state == CountdownState::ready;
                CHECK(c.request_start() == allowed);
                if (allowed) state = CountdownState::starting;
            } else if (op == 3) {
                bool allowed =
                    state != CountdownState::ready && state != CountdownState::clock_fault;
                CHECK(c.cancel_or_acknowledge() == allowed);
                if (allowed) {
                    state = CountdownState::ready;
                    alert = CountdownAlert::none;
                    remaining = 0;
                }
            } else if (op < 8) {
                std::uint64_t delta = next() % 4000000;
                auto new_now = now + delta;
                if (op == 7 && observed && now && next() % 8 == 0) new_now = now - 1;
                c.observe(new_now);
                if (state != CountdownState::clock_fault) {
                    if (observed && new_now < now) {
                        state = CountdownState::clock_fault;
                        alert = CountdownAlert::none;
                        remaining = 0;
                    } else if (state == CountdownState::starting) {
                        state = CountdownState::running;
                        remaining = std::uint64_t(minutes[choice]) * 60000;
                    } else if (state == CountdownState::running) {
                        if (delta >= remaining) {
                            remaining = 0;
                            state = CountdownState::expired;
                            alert = CountdownAlert::pending;
                        } else
                            remaining -= delta;
                    }
                }
                now = new_now;
                observed = true;
            } else {
                auto result = op == 8 ? CountdownAlert::accepted : CountdownAlert::suppressed;
                bool allowed = state == CountdownState::expired && alert == CountdownAlert::pending;
                CHECK(c.finish_alert(result) == allowed);
                if (allowed) alert = result;
            }
            CHECK(c.state() == state && c.alert() == alert && c.minutes() == minutes[choice]);
            auto seconds = state == CountdownState::starting  ? minutes[choice] * 60ULL
                           : state == CountdownState::running ? (remaining + 999) / 1000
                                                              : 0;
            CHECK(c.seconds_remaining() == seconds);
        }
    }
    Countdown c;
    CHECK(c.request_start());
    c.observe(UINT64_MAX - 59999);
    CHECK(c.state() == CountdownState::clock_fault);
    CHECK(!c.request_start() && !c.cancel_or_acknowledge());
}
void airtime_model() {
    // Floating-point oracle; exact fixtures already in test_regional_admission.
    // Tolerance only near integer boundaries; no regulatory or RF claim.
    for (step = 0; step < 10000; ++step) {
        LoRaAirtimeInput p{static_cast<std::uint16_t>(1 + next() % 255),
                           static_cast<std::uint16_t>(6 + next() % 1024),
                           1 + next() % 1000000,
                           static_cast<std::uint8_t>(7 + next() % 6),
                           static_cast<std::uint8_t>(1 + next() % 4),
                           bool(next() % 2),
                           bool(next() % 2),
                           bool(next() % 2)};
        long double symbol = std::ldexp(1.0L, p.spreading_factor) / p.bandwidth_hz;
        auto result = model_lora_airtime_us(p);
        if (symbol > 0.016L && !p.low_data_rate_optimization) {
            CHECK(!result);
            continue;
        }
        CHECK(result.has_value());
        long double n = 8 * p.phy_bytes - 4 * p.spreading_factor + 28 + (p.payload_crc ? 16 : 0) -
                        (p.implicit_header ? 20 : 0);
        long double d = 4 * (p.spreading_factor - (p.low_data_rate_optimization ? 2 : 0));
        auto symbols = p.preamble_symbols + 4.25L + 8 +
                       std::max(0.0L, std::ceil(n / d)) * (p.coding_rate_index + 4);
        long double expected = symbols * symbol * 1000000;
        CHECK(static_cast<long double>(*result) + 0.001L >= expected &&
              static_cast<long double>(*result) - expected < 1.001L);
        if (p.phy_bytes < 255) {
            ++p.phy_bytes;
            auto larger = model_lora_airtime_us(p);
            CHECK(larger && *larger >= *result);
        }
        ++p.preamble_symbols;
        auto longer = model_lora_airtime_us(p);
        CHECK(longer && *longer >= *result);
    }
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string mode = argv[1];
    for (auto s : {1u, 0x31415926u, 0xdeadbeefu, 0xffffffffu}) {
        seed = rng = s;
        if (mode == "inbox")
            inbox_model();
        else if (mode == "countdown")
            countdown_model();
        else if (mode == "airtime")
            airtime_model();
        else
            return 2;
    }
    std::cout << mode << ": 40000 deterministic model iterations passed (plus edge fixtures)\n";
    return meshable_test::summary("model_properties");
}
