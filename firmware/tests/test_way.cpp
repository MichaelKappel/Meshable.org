// The way back (place/way.hpp): what is kept of a walk, and where it leads.
#include "check.hpp"
#include "meshable/place/way.hpp"
#include "walker.hpp"
#include <memory>

using namespace meshable;
using namespace meshable::places;
using sim::Walker;
using State = Way::State;
using Event = Way::Event;

namespace {

struct Walk {
    std::unique_ptr<Way> way = std::make_unique<Way>();
    Walker who;
    std::uint64_t now{1000};
    std::uint32_t when{1798491600};
    std::vector<Event> events;
    double worst_off{};

    explicit Walk(Walker::Corners corners) { who.way = std::move(corners); }
    Event second(double moving = 1) {
        now += 1000;
        ++when;
        const auto e = way->take(who.step(moving), now, when);
        if (e != Event::none) events.push_back(e);
        return e;
    }
    void to_the_end() {
        while (!who.there())
            second();
    }
    void rest(int seconds) {
        for (int i = 0; i < seconds; ++i)
            second(0);
    }
    // How far a place is from what was kept.
    double beside(Point p) const {
        double best = 1e9;
        const Around here{p};
        for (std::size_t i = 1; i <= way->size(); ++i) {
            const auto* to = i < way->size() ? &(*way)[i] : way->tip();
            if (!to) break;
            const auto a = here((*way)[i - 1].at), b = here(to->at);
            const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
            const double t = l > 0 ? std::max(0.0, std::min(1.0, -(a.x * dx + a.y * dy) / l)) : 0;
            best = std::min(best, std::hypot(a.x + t * dx, a.y + t * dy));
        }
        return best;
    }
    // Every spot that was really walked is near what was kept.
    double farthest() {
        auto copy = who;
        copy.noise = 0;
        double worst = 0;
        for (copy.at_m = 0; !copy.there(); copy.at_m += 7)
            worst = std::max(worst, beside(copy.truth()));
        return worst;
    }
    unsigned count(Event e) const {
        return static_cast<unsigned>(std::count(events.begin(), events.end(), e));
    }
};

// Out along streets, and home the way one came.
const Walker::Corners streets = {{0, 0}, {300, 0}, {300, 220}, {520, 220}, {520, -90}, {900, -90}};

void out_and_back() {
    Walk w(streets);
    CHECK(w.way->state() == State::none && !w.way->running());
    w.way->start(5, w.now);
    CHECK(w.way->running() && w.way->id() == 5 && w.way->length() == 0);
    w.to_the_end();
    // 1,430 m; noise makes it a little longer, never much.
    CHECK(w.way->length() > 1390 && w.way->length() < 1560);
    CHECK(w.way->size() > 15 && w.way->size() < 160);
    CHECK(w.farthest() < 12);
    CHECK(w.way->seconds() > 1000 && w.way->seconds() < 1200);
    CHECK(metres((*w.way)[0].at, w.who.from) < 8);

    w.rest(600);  // a break: standing still adds nothing
    CHECK(w.way->length() < 1600);

    const float all = w.way->length();
    w.way->follow(false);
    CHECK(w.way->state() == State::following && !w.way->tip() && !w.way->guide().known);
    CHECK(std::abs(w.way->guide().left - all) < 1);
    w.who.turn_round();
    float before = all;
    unsigned wrong = 0, seconds = 0;
    while (!w.who.there() && !w.way->guide().arrived) {
        w.second();
        const auto& g = w.way->guide();
        ++seconds;
        CHECK(g.known && g.on && !g.turned && g.left <= before + 20);
        before = g.left;
        // It points where the walker really goes, but for corners.
        w.who.flat();
        const int by = (static_cast<int>(g.to) - static_cast<int>(w.who.course) + 900) % 360 - 180;
        wrong += by > 60 || by < -60;
    }
    CHECK(wrong < seconds / 10);
    CHECK(w.way->guide().arrived && w.events == std::vector<Event>{Event::arrived});
    CHECK(!w.way->running() && w.way->guide().left < 21);
    CHECK(metres(w.who.truth(), w.who.from) < 30);
}

// "In 80 m to the left": the corners, told in time and on the right side.
void corners() {
    Walk w({{0, 0}, {200, 0}, {200, 250}, {450, 250}});
    w.who.noise = 0.5;
    w.way->start(1, w.now);
    w.to_the_end();
    w.way->follow(false);
    w.who.turn_round();
    w.second();
    // Southwards; the first corner after 250 m leads west, to the right.
    auto g = w.way->guide();
    CHECK(g.to > 170 && g.to < 190 && g.turn == 1 && g.turn_in > 195 && g.turn_in < 260);
    while (w.who.at_m < 200)
        w.second();
    g = w.way->guide();
    CHECK(g.turn == 1 && g.turn_in > 10 && g.turn_in < 70);
    while (w.who.at_m < 300)
        w.second();
    g = w.way->guide();
    CHECK(g.to > 260 && g.to < 280 && g.turn == -1 && g.turn_in > 150 && g.turn_in < 210);
    while (w.who.at_m < 550)
        w.second();
    CHECK(w.way->guide().turn == 0);
}

void astray() {
    Walk w({{0, 0}, {1000, 0}});
    w.way->start(1, w.now);
    w.to_the_end();
    w.way->follow(false);
    // Half of the way back, then off to the east.
    w.who.way = {{1000, 0}, {600, 0}, {600, 300}};
    w.who.at_m = 0;
    w.to_the_end();
    CHECK(w.events == std::vector<Event>{Event::astray});
    auto g = w.way->guide();
    CHECK(!g.on && g.off > 280 && g.off < 320 && g.to > 260 && g.to < 280);
    CHECK(g.left > 570 && g.left < 640);
    // Back to it farther along: it goes on from there.
    w.who.way = {{600, 300}, {400, 0}, {0, 0}};
    w.who.at_m = 0;
    while (w.who.at_m < 420)
        w.second();
    g = w.way->guide();
    CHECK(g.on && g.left < 360 && w.count(Event::back_on) == 1);
    w.to_the_end();
    CHECK(w.events.back() == Event::arrived && w.events.size() == 3);

    // The wrong direction is told once, and forgotten after turning round.
    Walk t({{0, 0}, {800, 0}});
    t.way->start(1, t.now);
    t.to_the_end();
    t.way->follow(false);
    t.who.way = {{800, 0}, {500, 0}, {700, 0}, {0, 0}};
    t.who.at_m = 0;
    while (t.who.at_m < 480)
        t.second();
    CHECK(t.way->guide().turned && t.events == std::vector<Event>{Event::turned});
    while (t.who.at_m < 540)
        t.second();
    CHECK(!t.way->guide().turned);
    t.to_the_end();
    CHECK(t.count(Event::turned) == 1 && t.events.back() == Event::arrived);
}

// A path up a mountain: ten legs, 24 metres apart. It leads along every one of
// them and never across.
void hairpins() {
    Walker::Corners up;
    for (int i = 0; i < 10; ++i) {
        up.push_back({i * 24, i % 2 ? 200 : 0});
        up.push_back({i * 24, i % 2 ? 0 : 200});
    }
    Walk w(up);
    w.way->start(1, w.now);
    w.to_the_end();
    const float all = w.way->length();
    CHECK(all > 2100 && all < 2400);
    w.way->follow(false);
    w.who.turn_round();
    float before = all, jump = 0;
    while (!w.who.there() && !w.way->guide().arrived) {
        w.second();
        const auto& g = w.way->guide();
        jump = std::max(jump, before - g.left);
        CHECK(g.on);
        before = g.left;
    }
    CHECK(w.way->guide().arrived && jump < 45);
    // Who takes the short cut is led on from where he comes out.
    Walk c(up);
    c.way->start(1, c.now);
    c.to_the_end();
    c.way->follow(false);
    c.who.way = {{9 * 24, 0}, {9 * 24, 100}, {0, 100}, {0, 0}};
    c.who.at_m = 0;
    c.to_the_end();
    CHECK(c.way->guide().arrived);
}

// A walk that crosses itself and passes its own beginning.
void loops() {
    const Walker::Corners eight = {{0, 0},     {200, 0},    {200, 200},
                                   {100, 200}, {100, -200}, {300, -200}};
    Walk w(eight);
    w.way->start(1, w.now);
    w.to_the_end();
    w.way->follow(false);
    w.who.turn_round();
    float before = w.way->length();
    while (!w.who.there()) {
        w.second();
        CHECK(w.way->guide().on && before - w.way->guide().left < 45);
        before = w.way->guide().left;
    }
    CHECK(w.way->guide().arrived);

    // A round ends where it began, and is walked back all the same.
    Walk r({{0, 0}, {300, 0}, {300, 300}, {0, 300}, {0, 0}});
    r.way->start(1, r.now);
    r.to_the_end();
    r.way->follow(false);
    r.who.turn_round();
    r.second();
    CHECK(!r.way->guide().arrived && r.way->guide().left > 1100);
    r.to_the_end();
    CHECK(r.way->guide().arrived);

    // Stopped, and later asked from the crossing: the longer way, nothing left out.
    Walk s(eight);
    s.way->start(1, s.now);
    s.to_the_end();
    s.way->stop();
    CHECK(s.way->state() == State::stopped && !s.way->running());
    s.who.way = {{100, 0}, {100, 10}};
    s.who.at_m = 0;
    s.second();
    CHECK(s.way->length() < 1350);  // nothing is recorded now
    s.way->follow(false);
    s.second();
    CHECK(s.way->guide().on && s.way->guide().left > 600);
    // And on to the other end.
    s.way->follow(true);
    s.second();
    CHECK(s.way->guide().on && s.way->guide().left > 900 && s.way->forth());
}

// Silence, lies and standing still.
void a_bad_receiver() {
    Walk w({{0, 0}, {2000, 0}});
    w.way->start(1, w.now);
    auto bad = w.who.step();
    bad.about_m = 200;
    CHECK(w.way->take(bad, w.now += 1000, 0) == Event::none && w.way->size() == 0);
    bad.at = {};
    CHECK(w.way->take(bad, w.now += 1000, 0) == Event::none && w.way->size() == 0);
    for (int i = 0; i < 300; ++i) {
        w.second();
        if (i % 37 == 5) {  // one place 900 m away
            auto lie = w.who.step(0);
            lie.at = moved(lie.at, 0, 900);
            (void)w.way->take(lie, w.now += 1000, 0);
        }
    }
    CHECK(w.way->length() < 460 && w.farthest() < 2000);
    for (std::size_t i = 0; i < w.way->size(); ++i)
        CHECK(!(*w.way)[i].gap && metres((*w.way)[i].at, moved(w.who.from, 200, 0)) < 230);
    // Ten minutes in a tunnel.
    w.who.at_m += 700;
    w.now += 600000;
    w.when += 600;
    w.to_the_end();
    unsigned gaps = 0;
    for (std::size_t i = 0; i < w.way->size(); ++i)
        gaps += (*w.way)[i].gap;
    CHECK(gaps == 1 && w.way->length() > 1950 && w.way->length() < 2100);
    // On the way back that part is told, and not called astray.
    w.way->follow(false);
    w.who.way = {{2000, 0}, {1080, 0}, {1000, 150}, {380, 0}, {0, 0}};
    w.who.at_m = 0;
    bool told = false;
    while (!w.who.there() && !w.way->guide().arrived) {
        w.second();
        told = told || w.way->guide().gap;
    }
    CHECK(told && w.events == std::vector<Event>{Event::arrived});
}

// Going on after a part of the way back: what was walked twice is left out.
void on_from_here() {
    Walk w({{0, 0}, {1000, 0}});
    w.way->start(1, w.now);
    w.to_the_end();
    w.way->follow(false);
    w.who.way = {{1000, 0}, {400, 0}, {400, 500}};
    w.who.at_m = 0;
    while (w.who.at_m < 600)
        w.second();
    const auto shape = w.way->shape();
    w.way->go_on(9, w.now);
    CHECK(w.way->state() == State::recording && w.way->id() == 9 && w.way->shape() != shape);
    CHECK(w.way->length() > 380 && w.way->length() < 430);
    w.to_the_end();
    CHECK(w.way->length() > 860 && w.way->length() < 960);
    w.way->follow(false);
    w.who.way = {{400, 500}, {400, 0}, {0, 0}};
    w.who.at_m = 0;
    w.to_the_end();
    CHECK(w.way->guide().arrived);
    // Paused half way back and gone on much later, somewhere else: the piece
    // between was not heard.
    Walk p({{0, 0}, {1000, 0}});
    p.way->start(1, p.now);
    p.to_the_end();
    p.way->follow(false);
    p.who.turn_round();
    while (p.who.at_m < 500)
        p.second();
    p.way->stop();
    p.who.way = {{500, 300}, {500, 600}};
    p.who.at_m = 0;
    p.way->go_on(2, p.now += 1000);
    p.to_the_end();
    unsigned gaps = 0;
    for (std::size_t i = 0; i < p.way->size(); ++i)
        gaps += (*p.way)[i].gap;
    CHECK(gaps == 1 && p.way->length() > 1050 && p.way->length() < 1200);
    // Without having gone back nothing is left out, and it stays the same way.
    Walk q({{0, 0}, {300, 0}});
    q.way->start(3, q.now);
    q.to_the_end();
    q.way->stop();
    q.way->go_on(4, q.now);
    CHECK(q.way->id() == 3 && q.way->length() > 280);
}

// More bends than there is room for: the ends and the course stay.
void a_long_way() {
    Walker::Corners far{{0, 0}};
    std::mt19937 dice(3);
    double n = 0, e = 0;
    for (int i = 0; i < 9000; ++i) {
        n += 20 + static_cast<double>(dice() % 30);
        e += static_cast<double>(dice() % 81) - 40;
        far.push_back({n, e});
    }
    Walk w(far);
    w.who.speed = 9;
    w.who.noise = 1;
    w.way->start(1, w.now);
    w.to_the_end();
    CHECK(w.way->size() > Way::capacity / 2 && w.way->size() <= Way::capacity);
    CHECK(w.way->length() > w.who.all() * 0.9);
    CHECK(metres((*w.way)[0].at, w.who.from) < 15);
    CHECK(metres(w.way->tip() ? w.way->tip()->at : w.way->at(w.way->length()), w.who.truth()) < 25);
    double worst = 0;
    for (std::size_t i = 0; i < far.size(); i += 97)
        worst = std::max(worst, w.beside(moved(w.who.from, far[i].first, far[i].second)));
    CHECK(worst < 40);
    for (std::size_t i = 1; i < w.way->size(); ++i)
        CHECK((*w.way)[i].along >= (*w.way)[i - 1].along);
    w.way->follow(false);
    w.who.turn_round();
    for (int i = 0; i < 3000; ++i)
        w.second();
    CHECK(w.way->guide().on && w.count(Event::astray) <= 2);
}

// Over the edge of the map at 180 degrees, and near the pole.
void odd_places() {
    for (const Point from : {Point{-170000000, 1799990000}, Point{780000000, 150000000}}) {
        Walk w({{0, 0}, {0, 600}, {200, 600}});
        w.who.from = from;
        w.way->start(1, w.now);
        w.to_the_end();
        CHECK(w.way->length() > 780 && w.way->length() < 860);
        w.way->follow(false);
        w.who.turn_round();
        w.to_the_end();
        CHECK(w.way->guide().arrived && w.events.size() == 1);
    }
}

void nothing_to_follow() {
    Walk w({{0, 0}, {5, 0}});
    w.way->follow(false);
    CHECK(w.way->state() == State::none);
    w.way->stop();
    CHECK(w.way->state() == State::none);
    w.way->start(1, w.now);
    w.way->stop();
    CHECK(w.way->state() == State::none);
    w.way->start(0, w.now);
    CHECK(w.way->id() == 1);
    w.to_the_end();
    w.way->follow(false);
    CHECK(w.way->state() == State::recording);  // one place is no way
    w.way->forget();
    CHECK(w.way->state() == State::none && !w.way->size() && !w.way->at(3).valid());
    CHECK(w.way->seconds() == 0 && w.way->unkept() == 0);
}

}  // namespace

int main() {
    out_and_back();
    corners();
    astray();
    hairpins();
    loops();
    a_bad_receiver();
    on_from_here();
    a_long_way();
    odd_places();
    nothing_to_follow();
    return meshable_test::summary("test_way");
}
