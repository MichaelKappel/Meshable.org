// Random input through the Pager's own shell (v0.1.243), the way
// test_app_monkey.cpp drives the contacts app: the real shell, controller and
// key map with saved work (contacts, history, a draft), an archive shelf and a
// card that answers, fails, answers late and changes. Every screen and review
// is drawn after every step, in both looks. Checked throughout:
//  - rows are printable, NUL-terminated text within the panel's columns, and
//    each look fits its page;
//  - drawing changes nothing: a second drawing is identical;
//  - all 19 screens and at least 12 of the 13 reviews are reached.
// The sanitizer profiles also check library use (empty optionals, array
// bounds): the screens read optional state in many places and rely on the
// controller having set it. MESHABLE_MONKEY_STEPS and MESHABLE_MONKEY_SEED
// pick longer and other walks.
#include "check.hpp"
#include "../native-idf/main/native_probe.hpp"
#include "../native-idf/main/pager_panel_startup.hpp"
#include "app/archive_browser.hpp"
#include "app/frame.hpp"
#include "app/shell_page.hpp"
#include <cstdlib>
#include <memory>
#include <set>
#include <string>

using namespace meshable;
using namespace dualmesh;
using namespace pager_app;

namespace {
struct Rng {
    std::uint64_t s;
    unsigned below(unsigned n) noexcept {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<unsigned>(s % n);
    }
};
Rng r{0xb5026f5aa96619e9ull};

// Charger and gauge registers: missing, or random values.
struct Power final : pager_power::RegisterIo, pager_gauge::WordReader {
    bool present{};
    bool read(std::uint8_t reg, std::uint8_t& v) noexcept override {
        v = reg == pager_power::identity_register ? 0x02 : static_cast<std::uint8_t>(r.below(256));
        return present && r.below(40) != 0;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t& lo, std::uint8_t& hi) noexcept override {
        lo = static_cast<std::uint8_t>(r.below(256));
        hi = static_cast<std::uint8_t>(r.below(16));
        return present && r.below(40) != 0;
    }
};

struct Bench {
    native_probe::Adapter mt{Network::meshtastic}, mc{Network::meshcore};
    MessagingService messaging{mt, mc};
    Inbox inbox;
    Power power;
    pager_monitor::Monitor monitor{power, power};
    Workspace work, spare;
    ArchiveBrowser archive;
    Shell shell{messaging, inbox, monitor, &work};
    Controller controls{shell, true};
    native_probe::Alert alert;
    Runtime runtime{shell, controls, messaging, inbox, alert};
    pager_input::Events events{controls, native_pager::pager_base_map()};
    std::uint64_t lease{1};
    pager_storage::MediaObservation media{pager_storage::MediaKind::supported, 1};

    void tap(unsigned key) {
        (void)events.keyboard(static_cast<std::uint8_t>(0x80 | (key + 1)));
        (void)events.keyboard(static_cast<std::uint8_t>(key + 1));
    }
    void press(Action a) {
        controls.key(40, true, a);
        controls.key(40, false, a);
    }
    void fill(Workspace& w) {
        const auto net = [] { return r.below(2) ? Network::meshtastic : Network::meshcore; };
        for (unsigned i = r.below(12); i; --i)
            (void)w.append_history(static_cast<HistoryKind>(r.below(3)), net(),
                                   r.below(2) ? "alice" : "bob", "an earlier message");
        for (unsigned i = r.below(6); i; --i)
            (void)w.put_contact(net(), "peer" + std::to_string(r.below(9)), "Label");
        if (r.below(2)) (void)w.save_draft(net(), "alice", "half a thought");
    }
    // The storage owner: answers what the screens asked for, or something else.
    void storage() {
        static constexpr StorageRead reads[] = {StorageRead::ok,          StorageRead::recovered,
                                                StorageRead::missing,     StorageRead::unavailable,
                                                StorageRead::unsupported, StorageRead::invalid};
        const auto result = r.below(2) ? StorageRead::ok : reads[r.below(6)];
        if (const auto q = controls.workspace_save_request()) {
            if (q->reload) {
                spare = Workspace{};
                fill(spare);
                (void)controls.workspace_reloaded(*q, result, spare);
            } else if (q->revalidate) {
                (void)controls.workspace_revalidated(*q, static_cast<BaselineCheck>(r.below(7)));
            } else {
                (void)controls.workspace_saved(*q, r.below(4) != 0);
            }
        }
        if (const auto q = controls.archive_request()) {
            if (q->seal) {
                (void)controls.finish_archive_seal(*q, static_cast<ArchiveSeal>(r.below(8)));
            } else {
                spare = Workspace{};
                for (int i = 0; i < 9; ++i)
                    (void)spare.append_history(HistoryKind::received, Network::meshcore, "carol",
                                               i % 2 ? "sealed note" : "another");
                archive.close();
                for (unsigned i = 1 + r.below(3); i; --i)
                    (void)archive.append_segment(spare);
                archive.finish();
                (void)controls.finish_archive_browse(*q, archive, r.below(5) != 0);
            }
        }
        if (const auto q = controls.settings().request()) {
            if (q->operation == SettingsOperation::revalidate)
                (void)controls.settings().complete_revalidation(
                    *q, static_cast<BaselineCheck>(r.below(7)));
            else
                (void)controls.settings().complete(*q, result, q->blob);
        }
    }
    void card() {
        media.lease = ++lease;
        media.kind = r.below(3) ? pager_storage::MediaKind::unformatted
                                : static_cast<pager_storage::MediaKind>(r.below(7));
        controls.observe_media(media);
        if (r.below(3)) controls.workspace_loaded(static_cast<StorageRead>(r.below(6)));
    }
};

bool frame_sound(const Frame& f) {
    for (const auto& row : f.lines) {
        bool end = false;
        for (const char c : row) {
            if (!c)
                end = true;
            else if (end || c < 32 || c > 126)
                return false;
        }
        if (!end) return false;
    }
    return true;
}
bool same(const Frame& a, const Frame& b) {
    return a.lines == b.lines && a.focused == b.focused && a.blank == b.blank &&
           a.brightness == b.brightness;
}
}  // namespace

int main() {
    unsigned long steps = 200000;
    if (const char* e = std::getenv("MESHABLE_MONKEY_STEPS")) steps = std::strtoul(e, nullptr, 0);
    if (const char* e = std::getenv("MESHABLE_MONKEY_SEED"))
        r.s ^= std::strtoull(e, nullptr, 0) * 0x9e3779b97f4a7c15ull;
    std::set<int> screens, overlays;
    unsigned long unsound = 0, changed = 0, crowded = 0, pages = 0;
    std::unique_ptr<Bench> b;
    std::uint64_t now = 1000;
    for (unsigned long step = 0; step < steps; ++step) {
        if (step % 600 == 0) {
            b = std::make_unique<Bench>();
            b->fill(b->work);
            b->power.present = r.below(3) != 0;
            b->controls.observe_media(b->media);
            now = 1000;
        }
        const unsigned k = r.below(100);
        if (k < 14) {
            b->tap(r.below(31));
        } else if (k < 34) {
            b->press(Action::select);
        } else if (k < 37) {
            (void)b->events.keyboard(0x80 | 21);  // ALT and a letter
            b->tap(r.below(31));
            (void)b->events.keyboard(21);
        } else if (k < 49) {  // what the ALT chords do, without finding the letter
            static constexpr Action chords[] = {Action::confirm,      Action::confirm,
                                                Action::discard,      Action::dismiss,
                                                Action::save_draft,   Action::resume_draft,
                                                Action::view_network, Action::control_center};
            b->press(chords[r.below(8)]);
        } else if (k < 52) {  // a whole message, sent
            if (b->shell.status().screen == Screen::compose)
                for (const unsigned key : {10u, 7u}) {
                    b->tap(key);
                    b->press(Action::confirm);
                }
        } else if (k < 55) {  // home, then into one of its screens and an item there
            for (int i = 0; i < 5; ++i)
                b->press(Action::back);
            const bool shelf = r.below(3) == 0;  // Workspace, Archive shelf: the longest way
            for (int level = 0; level < 2; ++level) {
                for (unsigned n = shelf ? 7 : r.below(11); n; --n)
                    (void)b->controls.rotate(true);
                b->press(shelf && level && r.below(2) ? Action::confirm : Action::select);
            }
            if (shelf && r.below(2)) b->storage();
        } else if (k < 73) {
            for (unsigned n = 1 + r.below(6); n; --n)
                (void)b->controls.rotate(r.below(4) != 0);
        } else if (k < 74) {
            b->controls.sleep();
        } else if (k < 80) {
            auto& radio = r.below(2) ? b->mt : b->mc;
            radio.incoming = r.below(3) != 0;
            radio.report_pending = radio.saved_report.key != 0 && r.below(2);
            radio.track_next = r.below(2) != 0;
            radio.next_submit = r.below(3) ? Error::none : Error::offline;
        } else if (k < 82) {
            (void)b->messaging.activate(r.below(2) ? Network::meshtastic : Network::meshcore);
        } else if (k < 89) {
            b->storage();
        } else if (k < 90) {
            b->card();
        } else {
            now += r.below(4000);
            (void)b->runtime.tick(now);
            for (int i = 0; i < 8; ++i)
                (void)b->monitor.poll(now);
        }
        const std::optional<pager_monitor::Millis> at =
            r.below(8) ? std::optional<pager_monitor::Millis>{now} : std::nullopt;
        std::optional<AlertLifecycle> life;
        if (r.below(2)) {
            life.emplace();
            life->accepted = r.below(9);
            life->pending = r.below(3);
            life->active = r.below(2) != 0;
            life->blocked = r.below(5) == 0;
        }
        const auto failures = r.below(3), quiet = r.below(4);
        const auto* health = r.below(2) ? &b->runtime.receive_health() : nullptr;
        Frame first{}, second{};
        render_frame(first, b->shell, b->controls, at, failures, failures, quiet, health, life);
        render_frame(second, b->shell, b->controls, at, failures, failures, quiet, health, life);
        unsound += !frame_sound(first);
        changed += !same(first, second);
        ui::Page page;
        if (legible_shell(first, b->shell, b->controls, page)) {
            ++pages;
            ui::Screen shown{};
            ui::layout(page, 13, shown);
            crowded += shown.count > 13;
            for (std::size_t i = 0; i < shown.count; ++i)
                crowded += ui::visible(shown.rows[i].text.data()) > ui::page_cols;
        }
        screens.insert(static_cast<int>(b->shell.status().screen));
        overlays.insert(static_cast<int>(b->controls.overlay()));
    }
    CHECK(unsound == 0);
    CHECK(changed == 0);
    CHECK(crowded == 0);
    CHECK(pages > steps / 2);
    if (steps >= 200000 && !std::getenv("MESHABLE_MONKEY_SEED")) {
        CHECK(screens.size() == 19);
        CHECK(overlays.size() >= 12);
    }
    std::printf("pager monkey: %lu steps, %zu of 19 screens, %zu of 13 reviews; screens", steps,
                screens.size(), overlays.size());
    for (const int s : screens)
        std::printf(" %d", s);
    std::printf("; reviews");
    for (const int o : overlays)
        std::printf(" %d", o);
    std::printf("\n");
    return meshable_test::summary("pager_monkey");
}
