// Asking a contact for a map (v0.1.260): the message, who gets offered what, and
// the whole way from "something is missing" to the map on the card.
#include "check.hpp"
#include "maps_sim.hpp"
#include "town_map.hpp"

using namespace meshable;
using contacts::Key;
using map::Request;
using sim::Pair;
using Stage = map::Mover::Stage;

namespace {
constexpr const char *america = "MESHABLE/MAPS/North America.pmtiles",
                     *europe = "MESHABLE/MAPS/Europe.pmtiles",
                     *town_path = "MESHABLE/MAPS/Ferrybank.pmtiles";
const town::Bytes& picture() {
    static const auto b = town_map::bytes(town_map::dark);
    return b;
}

void the_line() {
    char line[contacts::text_max + 1];
    const auto words = [&](const char* continent, bool streets) {
        Request r{};
        if (*continent) r.continent = map::harmless(continent);
        r.streets = streets;
        map::write_request(r, line, sizeof line);
        Request back{};
        CHECK(map::read_request(line, back) && back.continent == r.continent &&
              back.streets == streets);
        CHECK(std::strlen(line) < Request::line_max);
        return std::string(line);
    };
    CHECK(words("", false) == "Can you give me a map?");
    CHECK(words("Europe", false) == "Can you give me a map? Missing: Europe");
    CHECK(words("", true) == "Can you give me a map? Missing: streets");
    CHECK(words("North America", true) == "Can you give me a map? Missing: North America, streets");
    (void)words(std::string(200, 'x').c_str(), true);
    Request r{};
    for (const char* bad :
         {"", "Can you give me a map", "can you give me a map?", "Can you give me a map? ",
          "Can you give me a map? Missing: ", "Can you give me a map? Missing: , streets",
          "Can you give me a map?Missing: Europe"})
        CHECK(!map::read_request(bad, r));
    CHECK(!map::read_request(
        (std::string(Request::words) + Request::missing + std::string(map::title_max + 1, 'a'))
            .c_str(),
        r));
    // Whatever comes in, what is shown is harmless.
    std::mt19937 any(3);
    for (int n = 0; n < 20000; ++n) {
        std::string t = "Can you give me a map? Missing: North America, streets";
        for (auto k = 1 + any() % 6; k; --k)
            t[any() % t.size()] = static_cast<char>(any() % 255 + 1);
        Request b{};
        if (!map::read_request(t.c_str(), b)) continue;
        for (const char c : b.continent)
            CHECK(!c || (c >= ' ' && c <= '~' && c != '/'));
    }
}

struct Two : Pair {
    explicit Two(bool lora = false) {
        CHECK(sim::pair(a, b));
        for (auto* d : {&a, &b}) {
            d->provision(false);
            sim::home(*d);  // the radio is set for the United States
        }
        da.attach();
        db.attach();
        go(3000);
        if (lora) a.link.in_range = b.link.in_range = false;
    }
    static const char* friend_of(sim::Phone& p) {
        return p.app->state().book.at(0)->card.name.chars.data();
    }
    // From "something is missing" on the second device.
    void ask(const char* page = "Load missing maps") {
        sim::home(b);
        REQUIRE(b.choose("Places"));
        go(500);
        REQUIRE(b.choose(page));
        REQUIRE(b.choose("Ask a contact"));
        CHECK(b.shows("Ask for a map") && b.shows("not where you are"));
        REQUIRE(b.choose(friend_of(b)));
        CHECK(b.shows("They are asked"));
    }
    void open_chat(sim::Phone& p) {
        sim::home(p);
        REQUIRE(p.choose(friend_of(p)));
        if (p.app->view() == contacts::App::View::contact) REQUIRE(p.choose("Message"));
    }
    std::string last(sim::Phone& p) const {
        const auto& chat = p.app->chat();
        return chat.size() ? chat.at(chat.size() - 1)->text.chars.data() : "";
    }
};

// The whole way with one press in each chat, over either radio.
void in_the_chat(bool lora) {
    Two t(lora);
    t.da.maps.card.files[town_path] = picture();
    t.da.maps.card.files[europe] = picture();
    t.da.maps.card.files[america] = picture();
    t.ask();
    REQUIRE(t.until([&] { return t.last(t.a).rfind(Request::words, 0) == 0; }));
    CHECK(t.last(t.a) == "Can you give me a map? Missing: North America");
    t.open_chat(t.a);
    CHECK(t.a.shows("Can you give me a map?") && t.a.shows("give them a map"));
    t.a.key(Key::select);
    t.go(1000);
    char title[64];
    std::snprintf(title, sizeof title, "A map for %s", Two::friend_of(t.a));
    CHECK(t.a.shows(title) && t.a.shows("Missing there: North America"));
    // The one they miss is the first: one more press gives it.
    t.a.key(Key::select);
    auto& giver = t.da.maps.pass.mover;
    auto& taker = t.db.maps.pass.mover;
    REQUIRE(t.until([&] { return giver.stage() == Stage::open; }));
    REQUIRE(t.until([&] { return t.last(t.b).rfind("Map to get: North America", 0) == 0; }));
    t.open_chat(t.b);
    CHECK(t.b.shows("get this map"));
    t.b.key(Key::select);
    CHECK(t.b.shows("Getting a map"));
    REQUIRE(t.until([&] { return taker.stage() == Stage::done; }));
    CHECK(t.db.maps.card.files.size() == 1 && t.db.maps.card.files[america] == picture());
    // Answered: nobody asks any more, and nothing is offered twice.
    t.go(500);
    t.b.key(Key::back);
    t.open_chat(t.b);
    CHECK(!t.b.shows("get this map"));
    t.open_chat(t.a);
    CHECK(!t.a.shows("give them a map"));
    contacts::ShelfHost::Asking who[3];
    CHECK(t.a.app->place_host().askings(who, 3) == 0);
}

// The same from the pages, and with what covers the place they have told us first.
void from_the_pages() {
    Two t;
    t.da.maps.card.files["MESHABLE/MAPS/A trip.pmtiles"] = picture();
    t.da.maps.card.files[europe] = picture();
    t.db.maps.card.files[america] = picture();
    t.at_b = town::middle;
    sim::home(t.b);
    REQUIRE(t.b.choose("Places"));
    t.go(5000);
    t.ask();
    REQUIRE(t.until([&] { return t.last(t.a).rfind(Request::words, 0) == 0; }));
    CHECK(t.last(t.a) == "Can you give me a map? Missing: streets");  // and not where
    sim::home(t.a);
    REQUIRE(t.a.choose("Places"));
    t.go(500);
    CHECK(t.a.shows("Maps on the card") && t.a.shows("new"));
    REQUIRE(t.a.choose("Maps on the card"));
    CHECK(t.a.shows("asks for a map"));
    REQUIRE(t.a.choose("asks for a map"));
    CHECK(t.a.shows("Missing there: streets") && t.a.shows("Europe") && t.a.shows("A trip"));
    t.a.key(Key::back);
    CHECK(t.a.shows("asks for a map"));
    // Asked twice, it is one question; after an hour it is over.
    t.ask();
    t.go(3000);
    contacts::ShelfHost::Asking who[3];
    CHECK(t.a.app->place_host().askings(who, 3) == 1);
    CHECK(who[0].what.streets && !*who[0].what.continent.data());
    for (int i = 0; i < 61; ++i)
        t.go(60000);
    CHECK(t.a.app->place_host().askings(who, 3) == 0);
}

// With nothing missing one can ask, too; and there may be no map to give.
void nothing_to_give() {
    Two t;
    t.db.maps.card.files[america] = picture();
    sim::home(t.b);
    REQUIRE(t.b.choose("Places"));
    t.go(500);
    REQUIRE(t.b.choose("Maps on the card") && t.b.choose("Get a map") &&
            t.b.choose("Ask a contact"));
    t.b.key(Key::back);
    CHECK(t.b.shows("Get a map from"));
    REQUIRE(t.b.choose("Ask a contact") && t.b.choose(Two::friend_of(t.b)));
    REQUIRE(t.until([&] { return t.last(t.a) == Request::words; }));
    t.open_chat(t.a);
    t.a.key(Key::select);
    t.go(1000);
    CHECK(t.a.shows("There is no map on your card.") && !t.a.shows("Missing there"));
    t.a.key(Key::select);  // nothing happens
    t.a.key(Key::back);
    CHECK(!t.da.maps.pass.mover.busy());
}
}  // namespace

int main() {
    the_line();
    in_the_chat(false);
    in_the_chat(true);
    from_the_pages();
    nothing_to_give();
    return meshable_test::summary("test_ask_for_map");
}
