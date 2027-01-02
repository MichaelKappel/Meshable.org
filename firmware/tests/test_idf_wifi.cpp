// The Wi-Fi adapter (native-idf/main/idf_wifi.hpp, v0.1.258) with real threads
// and real sockets: two devices pass a map on, a browser reads and writes, the
// website is asked, and Wi-Fi goes off at every moment. wifi_stub/wifi_world.hpp
// stands in for ESP-IDF. Also built with ThreadSanitizer (tools/check_project.py
// does not; the command is in docs/long-term-memory/architecture/passing-maps-on.md).
#define MESHABLE_MAPS_PORT 48080
#define MESHABLE_WIFI_SECOND 100
#include "../native-idf/main/idf_wifi.hpp"
#include "check.hpp"
#include "map_card.hpp"
#include "meshable/map/mover.hpp"
#include "meshable/map/viewer.hpp"
#include "town_map.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

using namespace meshable;
using map::Net;
using native_wifi::IdfWifi;
using Bytes = std::vector<std::uint8_t>;
using Stage = map::Mover::Stage;

namespace {
constexpr const char* town_path = "MESHABLE/MAPS/Old town.pmtiles";
const Bytes& town() {
    static const Bytes b = town_map::bytes(town_map::dark);
    return b;
}
void rest(unsigned ms = 1) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
std::size_t open_files() {
    std::size_t n = 0;
    for (const auto& f : std::filesystem::directory_iterator("/proc/self/fd")) {
        (void)f;
        ++n;
    }
    return n;
}

// A device: the main loop is the test's, the card has a task of its own.
struct Device {
    int id;
    IdfWifi wifi;
    sim::MapCard card;
    map::Viewer viewer;
    map::Passing pass;
    std::uint64_t now{1000};
    std::atomic<int> job{0};  // 0: none, 1: for the task, 2: done; -1: over
    std::thread task;
    explicit Device(int number) : id(number) {
        pass.mover.attach(&wifi, &pass.share);
        viewer.card_in();
        pass.share.card_in();
        task = std::thread([this] {
            for (int j; (j = job.load()) >= 0;) {
                if (j == 1) {
                    pass.share.work(card);
                    job = 2;
                } else {
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                }
            }
        });
    }
    ~Device() {
        settle([this] { return job != 1; });
        job = -1;
        task.join();
        wifi_world::device = id;
        wifi.off();
        // On a device it is there for good; here its tasks have to be over.
        settle([this] { return !wifi_world::tasks_of[static_cast<std::size_t>(id)]; });
    }
    template <class F>
    static bool settle(F done, unsigned ms = 8000) {
        for (unsigned t = 0; t < ms && !done(); ++t)
            rest();
        return done();
    }
    void step(std::uint64_t ms = 5) {
        wifi_world::device = id;
        now += ms;
        if (job == 2) {
            pass.share.done();
            job = 0;
        }
        if (job == 0 && pass.share.take(now)) job = 1;
        pass.mover.service(now, true);
    }
    map::Shelf shelf() {
        map::Shelf s;
        settle([this] { return job != 1; });  // the card has one user at a time
        viewer.changed();
        while (viewer.take()) {
            viewer.work(card);
            viewer.done();
        }
        viewer.shelf(s);
        return s;
    }
    // The files, for the test to look at: the card has one user at a time.
    auto& files() {
        settle([this] { return job != 1; });
        return card.files;
    }
    void give(bool page) {
        wifi_world::device = id;
        std::uint8_t dice[12];
        esp_fill_random(dice, sizeof dice);
        pass.mover.give(shelf(), page, dice);
    }
};
template <class F>
bool run(std::initializer_list<Device*> all, F done, unsigned ms = 20000) {
    for (unsigned t = 0; t < ms && !done(); ++t) {
        for (auto* d : all)
            d->step();
        rest();
    }
    return done();
}
const wifi_world::Radio& radio(int device) {
    return wifi_world::radios[device];
}

// A browser, or something that behaves like none.
struct Client {
    int fd;
    explicit Client(std::uint16_t port = MESHABLE_MAPS_PORT) {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0) {
            ::close(fd);
            fd = -1;
        }
        timeval t{5, 0};
        if (fd >= 0) (void)::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
    }
    ~Client() {
        if (fd >= 0) ::close(fd);
    }
    void say(const std::string& s) { (void)::send(fd, s.data(), s.size(), MSG_NOSIGNAL); }
    void send(const Bytes& b) {
        for (std::size_t at = 0; at < b.size();) {
            const auto n = ::send(fd, b.data() + at, b.size() - at, MSG_NOSIGNAL);
            if (n <= 0) return;
            at += static_cast<std::size_t>(n);
        }
    }
    std::string hear() {
        std::string all;
        char b[4096];
        for (ssize_t n; (n = ::recv(fd, b, sizeof b, 0)) > 0;)
            all.append(b, static_cast<std::size_t>(n));
        return all;
    }
};
std::string ask(const std::string& request) {
    Client c;
    c.say(request);
    return c.hear();
}
}  // namespace

static void device_to_device() {
    Device a(1), b(2);
    a.files()[town_path] = town();
    a.give(false);
    REQUIRE(run({&a, &b}, [&] { return a.pass.mover.stage() == Stage::open; }));
    {
        std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
        CHECK(radio(1).own && radio(1).started && !radio(1).nvs && radio(1).power == 44);
        CHECK(radio(1).name == a.pass.mover.network() && radio(1).key == a.pass.mover.key());
        CHECK((radio(1).mac[0] & 3) == 2 &&
              (radio(1).channel == 1 || radio(1).channel == 6 || radio(1).channel == 11));
    }
    const std::string name = a.pass.mover.network(), key = a.pass.mover.key();
    wifi_world::device = 2;
    b.pass.mover.look();
    REQUIRE(run({&a, &b}, [&] { return !b.pass.mover.looking(); }));
    std::array<Net::Found, 12> near{};
    CHECK(b.pass.mover.networks(near.data(), near.size()) == 1 && near[0].name.data() == name);
    b.pass.mover.get(name.c_str(), "wrongkey", false, nullptr);
    REQUIRE(run({&a, &b}, [&] { return b.pass.mover.stage() == Stage::failed; }));
    CHECK(b.pass.mover.why() == map::Mover::Why::key);
    b.pass.mover.get("Meshable ZZZZ", key.c_str(), false, nullptr);
    REQUIRE(run({&a, &b}, [&] { return b.pass.mover.stage() == Stage::failed; }));
    CHECK(b.pass.mover.why() == map::Mover::Why::not_there);
    const auto want = map::harmless("Old town");
    b.pass.mover.get(name.c_str(), key.c_str(), false, &want);
    REQUIRE(run({&a, &b}, [&] { return !b.pass.mover.busy(); }));
    CHECK(b.pass.mover.stage() == Stage::done && b.files()[town_path] == town());
    REQUIRE(run({&a, &b}, [&] { return b.wifi.state() == Net::State::off; }));
    CHECK(run({&a, &b}, [&] { return a.pass.mover.report().given == 1 && !a.wifi.guests(); }));
    // The one who gives goes away in the middle of it, and comes back.
    b.pass.mover.get(name.c_str(), key.c_str(), false, nullptr);
    REQUIRE(run({&a, &b}, [&] { return b.pass.mover.stage() == Stage::choosing; }));
    CHECK(a.wifi.guests() == 1);
    wifi_world::device = 2;
    b.pass.mover.choose(0);
    a.pass.mover.stop();
    REQUIRE(run({&a, &b}, [&] { return !b.pass.mover.busy(); }));
    CHECK(b.pass.mover.stage() == Stage::failed || b.pass.mover.stage() == Stage::done);
    CHECK(run({&a, &b}, [&] { return b.job != 1 && !b.card.writing(); }));
}

static void a_browser() {
    Device a(1);
    a.files()[town_path] = town();
    a.give(true);
    REQUIRE(run({&a}, [&] { return a.pass.mover.stage() == Stage::open; }));
    std::atomic<bool> over{false};
    std::thread browser([&] {
        const auto page = ask("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n");
        CHECK(page.rfind("HTTP/1.1 200 OK", 0) == 0 && page.find("</html>") != page.npos);
        const auto whole = ask("GET /map/0/Old%20town.pmtiles HTTP/1.1\r\n\r\n");
        CHECK(whole.size() > town().size() &&
              std::equal(town().rbegin(), town().rend(), whole.rbegin(),
                         [](std::uint8_t x, char y) { return static_cast<char>(x) == y; }));
        // Several at once, some of them quiet, one that leaves in the middle.
        std::vector<std::thread> many;
        std::atomic<int> parts{0};
        for (int i = 0; i < 8; ++i)
            many.emplace_back([i, &parts] {
                if (i % 4 == 3) {
                    Client quiet;
                    rest(50);
                    quiet.say("GET /map/0 HTTP/1.1\r\n\r\n");
                    return;  // and gone
                }
                const auto text = ask("GET /map/0 HTTP/1.1\r\nRange: bytes=100-60099\r\n\r\n");
                parts += text.size() > 60000 && text.rfind("HTTP/1.1 206", 0) == 0;
            });
        for (auto& t : many)
            t.join();
        CHECK(parts == 6);
        // A map comes in, and one that is refused is told why although its
        // bytes were not all read.
        {
            Client c;
            c.say("PUT /new/Harbour.pmtiles HTTP/1.1\r\nContent-Length: " +
                  std::to_string(town().size()) + "\r\n\r\n");
            c.send(town());
            const auto text = c.hear();
            CHECK(text.rfind("HTTP/1.1 201", 0) == 0);
        }
        {
            Client c;
            c.say("PUT /new/None.pmtiles HTTP/1.1\r\nContent-Length: 40\r\n\r\n");
            c.send(Bytes(40, 1));
            const auto text = c.hear();
            CHECK(text.rfind("HTTP/1.1 4", 0) == 0);
        }
        over = true;
    });
    CHECK(run({&a}, [&] { return over.load(); }, 60000));
    browser.join();
    CHECK(a.files()["MESHABLE/MAPS/Harbour.pmtiles"] == town() && a.files().size() == 2);
    bool changed = false;
    CHECK(run({&a}, [&] { return changed = changed || a.pass.share.take_change(); }));
}

static void the_website() {
    wifi_world::routers = {{"Home", "sesame99"}, {"Cafe", ""}, {"Dead", "sesame99", -50, false}};
    const int door = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t n = sizeof here;
    REQUIRE(::bind(door, reinterpret_cast<sockaddr*>(&here), n) == 0 && ::listen(door, 4) == 0 &&
            ::getsockname(door, reinterpret_cast<sockaddr*>(&here), &n) == 0);
    std::atomic<unsigned> visits{0}, wrong{0};
    std::thread server([&] {
        for (int fd; (fd = ::accept(door, nullptr, nullptr)) >= 0; ::close(fd)) {
            std::string in;
            char b[512];
            while (in.find("\r\n\r\n") == in.npos) {
                const auto got = ::recv(fd, b, sizeof b, 0);
                if (got <= 0) break;
                in.append(b, static_cast<std::size_t>(got));
            }
            ++visits;
            std::string head = "HTTP/1.1 200 OK\r\n", body;
            if (in.find("/list ") != in.npos) {
                body = "MESHABLE-MAPS 1\n3 " + std::to_string(town().size()) + " Europe\n";
            } else {
                wrong += in.rfind("GET /maps/world/map/3/Europe HTTP/1.1\r\n", 0) != 0;
                const auto from = std::strtoul(in.c_str() + in.find("bytes=") + 6, nullptr, 10);
                body.assign(town().begin() + static_cast<std::ptrdiff_t>(from), town().end());
                head = "HTTP/1.1 206 Partial Content\r\n";
            }
            head += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
            // Breaks in the middle of the map, now and then.
            if (visits % 3 == 2) body.resize(body.size() / 2);
            const auto all = head + body;
            (void)::send(fd, all.data(), all.size(), MSG_NOSIGNAL);
        }
    });
    {
        Device a(1);
        const auto want = map::harmless("Europe");
        wifi_world::site_port = ntohs(here.sin_port);
        a.pass.mover.get("Home", "sesame99", true, &want);
        REQUIRE(run({&a}, [&] { return !a.pass.mover.busy(); }));
        CHECK(a.pass.mover.stage() == Stage::done && visits >= 3 &&
              a.files()["MESHABLE/MAPS/Europe.pmtiles"] == town());
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
            CHECK(radio(1).power == -1);  // a router may be far away
        }
        // No way out of the network; none in it.
        wifi_world::site_port = 0;
        a.pass.mover.get("Cafe", "", true, &want);
        for (int i = 0; i < 4000 && a.pass.mover.busy(); ++i) {
            a.step(100);
            rest();
        }
        CHECK(a.pass.mover.why() == map::Mover::Why::lost);
        const auto fetch = [&](const char* name) {
            a.pass.mover.get(name, "sesame99", true, &want);
            return run({&a}, [&] { return !a.pass.mover.busy(); }, 30000);
        };
        REQUIRE(fetch("Dead"));
        CHECK(a.pass.mover.why() == map::Mover::Why::address);
        // The owner's log of v0.1.262: 79 dB below, put out twice, let in the third
        // time, and an address that comes after ten seconds and more.
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
            wifi_world::routers.push_back({"Far", "sesame99", -79, true, 1400, 2});
            wifi_world::routers.push_back({"Too far", "sesame99", -84, false, 0, 1});
            wifi_world::site_port = ntohs(here.sin_port);
        }
        REQUIRE(fetch("Far"));
        CHECK(a.pass.mover.stage() == Stage::done);
        const auto joins = [&] {
            std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
            return wifi_world::radios[1].joins;
        };
        // One that never answers is asked some more, and then it is said why.
        const auto before = joins();
        REQUIRE(fetch("Too far"));
        CHECK(a.pass.mover.why() == map::Mover::Why::weak && joins() >= before + 6);
    }
    ::shutdown(door, SHUT_RDWR);
    ::close(door);
    server.join();
    CHECK(!wifi_world::open_streams && !wrong);
    wifi_world::routers.clear();
}

static void nothing_starts() {
    Device a(1);
    for (const char* what : {"netif", "interface", "init", "start"}) {
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
            wifi_world::fail = what;
        }
        a.give(false);
        REQUIRE(run({&a}, [&] { return !a.pass.mover.busy(); }));
        CHECK(a.pass.mover.why() == map::Mover::Why::memory);
        CHECK(run({&a}, [&] { return a.wifi.state() == Net::State::off; }));
        std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
        wifi_world::fail.clear();
        CHECK(radio(1).netifs.empty() && radio(1).handlers.empty() && !radio(1).init);
    }
    CHECK(run({&a}, [] { return !wifi_world::tasks; }));
    wifi_world::no_task = 1;
    a.give(false);
    REQUIRE(run({&a}, [&] { return !a.pass.mover.busy(); }));
    CHECK(a.pass.mover.why() == map::Mover::Why::memory);
    wifi_world::no_task = 0;
    a.give(false);
    REQUIRE(run({&a}, [&] { return a.pass.mover.stage() == Stage::open; }));
}

// Wishes come faster than they can be fulfilled, and a map is on its way.
static void restless() {
    std::mt19937 dice(11);
    wifi_world::routers = {{"Home", "sesame99"}};
    {
        Device a(1), b(2);
        a.files()[town_path] = town();
        const auto want = map::harmless("Old town");
        for (int i = 0; i < 60; ++i) {
            if (dice() % 2) a.give(dice() % 2);
            (void)run({&a, &b}, [&] { return a.pass.mover.stage() == Stage::open; }, dice() % 60);
            wifi_world::device = 2;
            switch (dice() % 4) {
                case 0:
                    b.pass.mover.look();
                    break;
                case 1:
                    b.pass.mover.stop();
                    break;
                default:
                    b.pass.mover.get(a.pass.mover.network(), a.pass.mover.key(), false,
                                     dice() % 2 ? &want : nullptr);
            }
            (void)run({&a, &b}, [&] { return !b.pass.mover.busy(); }, dice() % 80);
        }
        a.give(false);
        REQUIRE(run({&a, &b}, [&] { return a.pass.mover.stage() == Stage::open; }));
        b.files().clear();
        wifi_world::device = 2;
        b.pass.mover.get(a.pass.mover.network(), a.pass.mover.key(), false, &want);
        REQUIRE(run({&a, &b}, [&] { return !b.pass.mover.busy(); }));
        CHECK(b.pass.mover.stage() == Stage::done && b.files()[town_path] == town());
    }
    wifi_world::routers.clear();
}

// Fetches one map from a website on this computer: tools/check_maps_site.py.
static int from_site(std::uint16_t port, const char* name, const char* to) {
    wifi_world::site_port = port;
    wifi_world::routers = {{"Home", "sesame99"}};
    Device a(1);
    const auto want = map::harmless(name);
    a.pass.mover.get("Home", "sesame99", true, &want);
    const bool done = run(
                          {&a}, [&] { return !a.pass.mover.busy(); }, 500000) &&
                      a.pass.mover.stage() == Stage::done;
    char path[map::path_max];
    map::place_for(want, 1, path);
    if (!done)
        std::printf("stage %u, why %u, at %lu of %lu\n",
                    static_cast<unsigned>(a.pass.mover.stage()),
                    static_cast<unsigned>(a.pass.mover.why()),
                    static_cast<unsigned long>(a.pass.mover.report().at),
                    static_cast<unsigned long>(a.pass.mover.report().of));
    const auto& got = a.files()[path];
    std::FILE* f = std::fopen(to, "wb");
    if (!f) return 1;
    const bool all = std::fwrite(got.data(), 1, got.size(), f) == got.size();
    return std::fclose(f) == 0 && all && done ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 5 && !std::strcmp(argv[1], "--site"))
        return from_site(static_cast<std::uint16_t>(std::atoi(argv[2])), argv[3], argv[4]);
    const auto files = open_files();
    device_to_device();
    a_browser();
    the_website();
    nothing_starts();
    restless();
    // Off means off: no task, no socket, no handler is left.
    CHECK(Device::settle([] { return !wifi_world::tasks; }));
    CHECK(open_files() == files && wifi_world::least_stack == 8192);
    for (const auto& [d, r] : wifi_world::radios) {
        (void)d;
        CHECK(!r.init && !r.started && r.handlers.empty() && r.netifs.empty());
    }
    return meshable_test::summary("idf_wifi");
}
