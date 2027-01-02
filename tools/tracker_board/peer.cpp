// The other side for the emulator (v0.1.264): a second chip with the same Bluetooth
// code, which does what a Pager does with a new tracker: finds it, pairs, sets it
// up, asks how it is, and gets a route. What happens is in its log.
#include "FreeRTOS.h"
#include "chip.hpp"
#include "esp_log.h"
#include "idf_bluetooth.hpp"
#include "idf_random.hpp"
#include "meshable/contacts/self.hpp"
#include "meshable/place/path_note.hpp"
#include "meshable/tracker/talk.hpp"
#include "nvs_flash.h"
#include "task.h"
#include <cstring>

namespace meshable {
namespace {
constexpr const char* tag = "peer";
using K = contacts::EventKind;

void send(contacts::Link& link, const contacts::Address& to, const tracker::Line& l) {
    static std::uint32_t number;
    tracker::LineText text;
    contacts::Frame f{};
    f.id = ++number;
    const bool ok = tracker::write(l, text) && f.text.assign(text) && link.send(to, f, number);
    ESP_LOGI(tag, "says %s: %s", text, ok ? "on its way" : "refused");
}

void run(void*) {
    (void)nvs_flash_init();
    static native_bt::IdfBluetooth link;
    static contacts::Saved me;
    me.id = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    (void)me.name.assign("Pager");
    me.settings.meshtastic.region = 1;  // US, LongFast
    me.settings.meshtastic.preset = 0;
    ESP_LOGI(tag, "start: %d", link.start());
    contacts::Address other{};
    bool asked = false, paired = false;
    map::Lanes* lanes = nullptr;
    std::uint32_t route = 0;
    std::uint64_t moved = 0;
    bool asked_route = false, told = false;
    unsigned asked_bytes = 0, got = 0;
    unsigned step = 0;
    std::uint64_t next = 0;
    for (;;) {
        const auto now = chip::now_ms();
        chip::feed();
        static contacts::Event e;
        while (link.poll(e)) switch (e.kind) {
                case K::started:
                    (void)link.publish(contacts::self::card(me, contacts::Model::pager, {0, 1, 0}, {}));
                    ESP_LOGI(tag, "Bluetooth: %d", link.discover(true));
                    break;
                case K::found:
                    if (asked) break;
                    asked = true;
                    ESP_LOGI(tag, "found %s: %d", e.name.chars.data(), link.pair(e.peer));
                    break;
                case K::code:
                    ESP_LOGI(tag, "code %06lu", static_cast<unsigned long>(e.value));
                    (void)link.confirm(e.peer, true);
                    break;
                case K::paired:
                    ESP_LOGI(tag, "paired with %s, model %u, node %08lx", e.card.name.chars.data(),
                             static_cast<unsigned>(e.card.model),
                             static_cast<unsigned long>(e.card.node));
                    other = e.peer;
                    (void)link.discover(false);
                    (void)link.trust(&other, 1);
                    paired = true;
                    next = now + 3000;
                    break;
                case K::pair_failed:
                    ESP_LOGI(tag, "pairing failed: %u", static_cast<unsigned>(e.failure));
                    asked = false;  // again, as somebody would
                    (void)link.discover(false);
                    (void)link.discover(true);
                    break;
                case K::received: {
                    ESP_LOGI(tag, "hears %s", e.frame.text.chars.data());
                    tracker::Line l{};
                    tracker::State st{};
                    tracker::Routes r{};
                    places::PathNote path{};
                    if (places::read_path_note(e.frame.text.chars.data(), path))
                        ESP_LOGI(tag, "path of %u places", static_cast<unsigned>(path.size));
                    if (!tracker::read(e.frame.text.chars.data(), l)) break;
                    if (tracker::take(l, st))
                        ESP_LOGI(tag, "battery %lu, warm %lu, every %lu s, region %u, rings %d",
                                 static_cast<unsigned long>(st.level),
                                 static_cast<unsigned long>(st.warm),
                                 static_cast<unsigned long>(st.profile.every_s),
                                 static_cast<unsigned>(st.profile.radio.meshtastic.region), st.rings);
                    if (tracker::News n{}; tracker::take(l, n))
                        ESP_LOGI(tag, "news %u, place %d", static_cast<unsigned>(n.what), n.placed);
                    if (tracker::take(l, r) && r.at[0].id) {
                        ESP_LOGI(tag, "route of %lu places",
                                 static_cast<unsigned long>(r.at[0].places));
                        route = r.at[0].id;
                    }
                    if (l.kind == tracker::Kind::giving && !lanes) {
                        lanes = link.lanes(other, false);
                        ESP_LOGI(tag, "goes for it: %d", lanes && lanes->dial());
                    }
                    break;
                }
                case K::delivered:
                    ESP_LOGI(tag, "%s", "delivered");
                    break;
                case K::not_delivered:
                    ESP_LOGI(tag, "not delivered: %u", static_cast<unsigned>(e.failure));
                    break;
                default:
                    ESP_LOGI(tag, "event %u", static_cast<unsigned>(e.kind));
            }
        if (paired && now >= next) {
            next = now + (step < 4 ? 5000 : 15000);
            tracker::Profile p{};
            p.every_s = 60;
            p.radio = me.settings;
            if (step == 0) {
                auto l = tracker::line(tracker::Kind::set);
                tracker::put(l, p);
                send(link, other, l);
            } else if (step == 1) {
                send(link, other, tracker::line(tracker::Kind::look));
            } else if (step == 2) {  // somebody looks for it, for eight seconds
                auto l = tracker::line(tracker::Kind::alarm);
                (void)l.add(8);
                send(link, other, l);
            } else if (step >= 4 && !route) {
                send(link, other, tracker::line(tracker::Kind::list));
            } else if (route && !asked_route) {
                asked_route = true;
                auto l = tracker::line(tracker::Kind::give);
                (void)l.add(route);
                tracker::put(l, "Test");
                send(link, other, l);
            }
            ++step;
        }
        // The file, as every device asks for one of another's.
        if (lanes && lanes->open(0)) {
            static const char ask[] = "GET /map/0 HTTP/1.1\r\nHost: x\r\n\r\n";
            char part[128];
            if (asked_bytes < sizeof ask - 1) {
                const int n = lanes->write(0, ask + asked_bytes, sizeof ask - 1 - asked_bytes);
                if (n > 0) asked_bytes += static_cast<unsigned>(n);
            }
            for (int n; (n = lanes->read(0, part, sizeof part)) > 0;) {
                if (!got) ESP_LOGI(tag, "file begins %.15s", part);
                got += static_cast<unsigned>(n);
                moved = now;
            }
            if (got && !told && now - moved > 1500) {
                told = true;
                ESP_LOGI(tag, "file of %u bytes with its head", got);
            }
        }
        vTaskDelay(10);
    }
}
}  // namespace
}  // namespace meshable

int main() {
    using namespace meshable;
    chip::begin();
    if (!native_random::seed_at_start()) device_failed("random", 0);
    static StaticTask_t task;
    static StackType_t stack[2560];
    (void)xTaskCreateStatic(run, "peer", std::size(stack), nullptr, 2, stack, &task);
    vTaskStartScheduler();
    return 0;
}
