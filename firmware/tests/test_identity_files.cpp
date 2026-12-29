// SD card identities on real files (v0.1.243). The card service and SdFiles
// from idf_portable.hpp run as on the device, with "/card" mapped to a
// directory per card and every file call able to fail. A card's identity
// (contacts, keys, settings) has to survive anything that can happen to it:
//  - a failure at every single file call of a save, and power lost after any
//    number of bytes: the card then holds the old or the new identity;
//  - momentary read errors at insertion never bring back the older copy;
//  - damaged files: no crash, and a card that cannot be read is not written;
//  - removal, swaps and a second card, with the real task on its own thread.
// The conversations beside it (v0.1.252) go through the same, and whatever
// happens to their files, the identity stays what it was.
#include "meshable/base/bytes.hpp"
#include "check.hpp"
#include "map_vectors.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

namespace card {
std::string root;                 // the inserted card's directory
std::atomic<int> calls{0};        // file calls so far
std::atomic<int> fail_at{-1};     // this call fails
std::atomic<int> fail_from{-1};   // this one and all after it
std::atomic<int> read_errors{0};  // the next reads fail with EIO
std::atomic<long> power{-1};      // bytes that still reach the card; then all fails
bool fails() {
    const int n = calls++;
    return n == fail_at || (fail_from >= 0 && n >= fail_from) || power == 0;
}
std::string path(const char* p) {
    return root + (std::strncmp(p, "/card", 5) == 0 ? p + 5 : p);
}
}  // namespace card
int card_open(const char* p, int flags, int mode = 0) {
    if (card::fails()) return errno = EIO, -1;
    return ::open(card::path(p).c_str(), flags, mode);
}
int card_mkdir(const char* p, unsigned mode) {
    if (card::fails()) return errno = EIO, -1;
    return ::mkdir(card::path(p).c_str(), mode);
}
ssize_t card_read(int fd, void* out, std::size_t n) {
    if (card::read_errors > 0) return --card::read_errors, errno = EIO, -1;
    if (card::fails()) return errno = EIO, -1;
    return ::read(fd, out, n);
}
ssize_t card_write(int fd, const void* d, std::size_t n) {
    if (card::fails()) return errno = EIO, -1;
    if (card::power > 0) {
        const auto part = std::min<long>(card::power, static_cast<long>(n));
        card::power -= part;
        return ::write(fd, d, static_cast<std::size_t>(part));
    }
    return ::write(fd, d, n);
}
int card_fsync(int) {
    if (card::fails()) return errno = EIO, -1;
    return 0;
}
int card_close(int fd) {
    const bool bad = card::fails();
    const int rc = ::close(fd);
    return bad ? (errno = EIO, -1) : rc;
}
DIR* card_opendir(const char* p) {
    if (card::fails()) return errno = EIO, nullptr;
    return ::opendir(card::path(p).c_str());
}
int card_stat(const char* p, struct stat* out) {
    if (card::fails()) return errno = EIO, -1;
    return ::stat(card::path(p).c_str(), out);
}
int card_rename(const char* a, const char* b) {
    if (card::fails()) return errno = EIO, -1;
    return ::rename(card::path(a).c_str(), card::path(b).c_str());
}
int card_unlink(const char* p) {
    if (card::fails()) return errno = EIO, -1;
    return ::unlink(card::path(p).c_str());
}
// The driver's POSIX calls go through the card above (members with the same
// names are renamed alike, which changes nothing).
#define open card_open
#define mkdir card_mkdir
#define read card_read
#define write card_write
#define fsync card_fsync
#define close card_close
#define opendir card_opendir
#define stat(path, out) card_stat(path, out)  // the calls, not the struct
#define rename(from, to) card_rename(from, to)
#define unlink(path) card_unlink(path)
#include "../native-idf/main/idf_portable.hpp"
#include "meshable/map/mover.hpp"
#include "walker.hpp"
extern "C" std::int64_t esp_timer_get_time() {
    static std::atomic<std::int64_t> us{0};
    return us += 700;
}
#undef open
#undef mkdir
#undef read
#undef write
#undef fsync
#undef close
#undef opendir
#undef stat
#undef rename
#undef unlink

namespace fs = std::filesystem;
namespace mc = meshable::contacts;
using mc::Identity;
using Bytes = std::vector<std::uint8_t>;

namespace {
sdmmc_card_t sdk;
fs::path base;

struct BaseStore final : mc::Store {
    bool touched{};
    mc::StoreRead load(mc::Saved&) noexcept override { return mc::StoreRead::empty; }
    bool save(const mc::Saved&) noexcept override { return touched = true; }
};

void insert(const std::string& name, std::uint8_t serial) {
    card::root = (base / name).string();
    fs::create_directories(card::root);
    sdk_sd_stub::wire_cid[12] = serial;
    sdk.cid.serial = 0x05060700 | serial;
    portable_stub::card = &sdk;
}
void remove_card() {
    portable_stub::card = nullptr;
    sdk_sd_stub::cid_result = ESP_ERR_TIMEOUT;
}
Bytes file(unsigned slot, const char* what = "IDENT") {
    std::ifstream in(fs::path(card::root) / "MESHABLE" / (what + std::to_string(slot) + ".DAT"),
                     std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void put_file(unsigned slot, const Bytes& b, const char* what = "IDENT") {
    const auto dir = fs::path(card::root) / "MESHABLE";
    fs::create_directories(dir);
    std::ofstream out(dir / (what + std::to_string(slot) + ".DAT"), std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
// The device: stepped by hand, or with the real task on its own thread.
struct Device {
    BaseStore nvs;
    mc::IdentityStore ids{nvs};
    meshable::portable::Service service;
    std::uint64_t now{};
    bool threaded;
    explicit Device(bool thread = false) : threaded(thread) {
        sdk_task_stub::spawn = thread;
        service.attach_identity(&ids);
        service.start(21);
        settle();
    }
    ~Device() {
        if (!threaded) return;
        service.stop();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    void settle() {
        if (ids.identity_waiting()) ids.switch_identity();
    }
    void run(unsigned ms) {
        for (unsigned t = 0; t < ms; t += 50) {
            now += 50;
            service.poll(now);
            if (threaded)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));  // a busy host too
            else
                service.run_one();
            settle();
        }
    }
    bool save(std::uint8_t value) {
        std::array<std::uint8_t, 32> key;
        key.fill(value);
        return ids.save_secret(key);
    }
    // The conversations: what a friend said, and what a restart finds of it.
    mc::Chat log{};
    void hear(const std::string& text) {
        mc::Frame f{};
        f.id = ++heard;
        CHECK(f.text.assign(text));
        CHECK(log.receive(friend_id, f, now) == mc::Chat::Arrival::added);
        ids.keep_chats(owner, log, false);
    }
    // -1: written anew, or not read. Else how many messages there are.
    int load() {
        if (!ids.keeps_chats() || !ids.load_chats(owner, log, now)) return -1;
        heard += log.size();
        return static_cast<int>(log.size());
    }
    static constexpr mc::DeviceId owner{1}, friend_id{2};
    std::uint64_t heard{100};
    int secret() {  // -1: none
        std::array<std::uint8_t, 32> key{};
        if (!ids.load_secret(key)) return -1;
        for (const auto b : key)
            if (b != key[0]) return -2;  // a mixture: must never happen
        return key[0];
    }
};
void healthy() {
    card::fail_at = card::fail_from = -1;
    card::power = -1;
    card::read_errors = 0;
    sdk_sd_stub::cid_result = ESP_OK;
}
// What a freshly started device reads from the inserted card.
int reread(Identity* where = nullptr) {
    healthy();
    Device d;
    if (where) *where = d.ids.identity();
    return d.secret();
}

void life_of_a_card(bool threaded) {
    healthy();
    insert(threaded ? "thread-a" : "a", 8);
    const auto a = card::root;
    Device d(threaded);
    CHECK(d.ids.identity() == Identity::card && d.secret() == -1);
    CHECK(file(0).empty() && file(1).empty());  // nothing is written until something changes
    CHECK(d.save(1));
    d.run(1500);
    CHECK(!file(1).empty() && file(0).empty());
    CHECK(d.save(2));
    d.run(1500);
    const auto first = file(1), second = file(0);
    CHECK(!second.empty() && first != second);
    CHECK(d.save(2));  // unchanged: no write
    d.run(1500);
    CHECK(file(0) == second && file(1) == first);
    remove_card();
    d.run(6000);
    CHECK(d.ids.identity() == Identity::device && !d.nvs.touched);
    healthy();
    insert(threaded ? "thread-b" : "b", 9);  // another card: another identity
    d.run(6000);
    CHECK(d.ids.identity() == Identity::card && d.secret() == -1);
    CHECK(d.save(7));
    d.run(1500);
    remove_card();
    d.run(6000);
    healthy();
    insert(threaded ? "thread-a" : "a", 8);
    CHECK(card::root == a);
    d.run(6000);
    CHECK(d.ids.identity() == Identity::card && d.secret() == 2);
}

void every_call_can_fail() {
    healthy();
    insert("calls", 10);
    {
        Device d;
        CHECK(d.save(1));
        d.run(1000);
        CHECK(d.save(2));
        d.run(1000);
    }
    const Bytes a = file(0), b = file(1);
    // How many file calls one save makes.
    card::calls = 0;
    {
        Device d;
        const int before = card::calls;
        CHECK(d.save(3));
        d.run(100);
        CHECK(card::calls - before >= 4 && card::calls - before < 12);
    }
    for (int k = 0; k < 12; ++k) {
        put_file(0, a), put_file(1, b);
        healthy();
        Device d;
        CHECK(d.secret() == 2 && d.save(3));
        card::calls = 0;
        card::fail_at = k;
        d.run(100);
        const auto now = reread();
        CHECK(now == 2 || now == 3);  // old or new, whole
        // The same device keeps trying and gets it saved.
        d.run(4000);
        CHECK(reread() == 3);
    }
    // Power lost after n bytes, at every length of the file.
    const auto size = a.size() + 16;
    unsigned olds = 0, news = 0;
    for (std::size_t n = 1; n <= size; ++n) {
        put_file(0, a), put_file(1, b);
        healthy();
        {
            Device d;
            CHECK(d.save(3));
            card::power = static_cast<long>(n);
            d.run(100);
        }
        const auto now = reread();
        olds += now == 2;
        news += now == 3;
    }
    CHECK(olds + news == size && olds > 20 && news > 0);
}

void read_errors_are_retried() {
    healthy();
    insert("reads", 11);
    {
        Device d;
        CHECK(d.save(1));
        d.run(1000);
        CHECK(d.save(2));  // the newer copy, in IDENT0
        d.run(1000);
    }
    for (int errors = 1; errors <= 2; ++errors) {
        healthy();
        // The profile files are read first; fail the first identity reads.
        Device probe;
        CHECK(probe.secret() == 2);
        meshable::portable::SdFiles files;
        CHECK(files.mount(21) == meshable::portable::Mount::connected);
        card::read_errors = errors;
        Device d;
        CHECK(d.ids.identity() == Identity::card && d.secret() == 2);
        CHECK(card::read_errors == 0);
    }
    // Every read fails: the identity is unreadable and the card stays as it is.
    const Bytes a = file(0), b = file(1);
    healthy();
    card::read_errors = 1000;
    Device d;
    CHECK(d.ids.identity() == Identity::card_unreadable);
    (void)d.save(9);  // goes to the device's own identity, not the card
    card::read_errors = 0;
    d.run(3000);
    CHECK(file(0) == a && file(1) == b && !d.nvs.touched);
}

void damaged_files() {
    healthy();
    insert("damage", 12);
    {
        Device d;
        CHECK(d.save(1));
        d.run(1000);
        CHECK(d.save(2));
        d.run(1000);
    }
    const Bytes a = file(0), b = file(1);
    std::uint64_t s = 0x9e3779b97f4a7c15ull;
    auto rnd = [&s](std::size_t n) {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<std::size_t>(s % n);
    };
    auto damage = [&](Bytes v) {
        switch (rnd(4)) {
            case 0:
                v[rnd(v.size())] ^= static_cast<std::uint8_t>(1u << rnd(8));
                break;
            case 1:
                v.resize(rnd(v.size()));
                break;
            case 2:
                v.insert(v.end(), 1 + rnd(9000), 0x55);
                break;
            default:
                std::fill(v.begin() + static_cast<std::ptrdiff_t>(rnd(v.size())), v.end(),
                          std::uint8_t{0xff});
                break;
        }
        return v;
    };
    unsigned both = 0;
    for (int i = 0; i < 400; ++i) {
        const Bytes da = damage(a), db = damage(b);
        // The newer copy damaged: the older one is used.
        put_file(0, da), put_file(1, b);
        Identity where{};
        auto got = reread(&where);
        CHECK(where == Identity::card && got == (da == a ? 2 : 1));
        // Both damaged: unreadable, and nothing on the card changes.
        put_file(1, db);
        if (da == a || db == b) continue;
        ++both;
        healthy();
        Device d;
        CHECK(d.ids.identity() == Identity::card_unreadable);
        (void)d.save(5);
        d.run(1000);
        CHECK(file(0) == da && file(1) == db);
    }
    CHECK(both > 300);
}

// ---- conversations (v0.1.252) --------------------------------------------------
Bytes chats(unsigned slot) {
    return file(slot, "CHATS");
}
void put_chats(unsigned slot, const Bytes& b) {
    put_file(slot, b, "CHATS");
}
// What a fresh start finds: how many messages, and that the identity is whole.
int messages(int secret, bool* usable = nullptr) {
    healthy();
    Device d;
    CHECK(d.ids.identity() == Identity::card && d.secret() == secret);
    if (usable) *usable = d.ids.keeps_chats();
    return d.load();
}
// A card with an identity and two conversations saved: one message, then two.
void talk(const char* name, std::uint8_t serial) {
    healthy();
    insert(name, serial);
    Device d;
    CHECK(d.save(9));  // the older copy: never to be seen again
    d.run(1000);
    CHECK(d.save(1));
    d.run(1000);
    CHECK(d.load() == 0 && chats(0).empty() && chats(1).empty());
    d.hear("first");
    d.run(2000);
    d.hear("second");
    d.run(2000);
    CHECK(!chats(1).empty() && chats(0).size() > chats(1).size());
}
void conversations_on_a_card() {
    talk("talk", 20);
    CHECK(messages(1) == 2);
    {
        // A burst is one write, and a write every second at most.
        Device d;
        CHECK(d.load() == 2 && d.log.at(1)->text.view() == "second");
        const auto before = chats(1);
        for (int i = 0; i < 20; ++i)
            d.hear("burst " + std::to_string(i));
        d.run(100);
        const auto once = chats(1);
        CHECK(once != before);
        d.hear("one more");
        d.run(500);
        CHECK(chats(1) == once && chats(0).size() < once.size() && d.ids.chats_dirty());
        d.run(1500);
        CHECK(!d.ids.chats_dirty() && chats(0).size() > once.size());
    }
    CHECK(messages(1) == 23);
    // Another person's device: not their messages. The files are written anew.
    healthy();
    Device other;
    CHECK(other.ids.keeps_chats() && !other.ids.load_chats({9}, other.log, 0) &&
          other.log.size() == 0);
}
void conversations_survive_a_failed_write() {
    talk("write", 21);
    const Bytes a = chats(0), b = chats(1);
    for (int k = 0; k < 12; ++k) {
        put_chats(0, a), put_chats(1, b);
        healthy();
        Device d;
        CHECK(d.load() == 2);
        d.hear("third");
        card::calls = 0;
        card::fail_at = k;
        d.run(100);
        const auto now = messages(1);
        CHECK(now == 2 || now == 3);
        d.run(5000);
        CHECK(messages(1) == 3);
    }
    unsigned olds = 0, news = 0;
    const auto size = a.size() + 60;
    for (std::size_t n = 1; n <= size; ++n) {
        put_chats(0, a), put_chats(1, b);
        healthy();
        {
            Device d;
            CHECK(d.load() == 2);
            d.hear("third");
            card::power = static_cast<long>(n);
            d.run(100);
        }
        const auto now = messages(1);
        olds += now == 2;
        news += now == 3;
    }
    CHECK(olds + news == size && olds > 50 && news > 0);
}
void conversation_files_gone_wrong() {
    talk("wrong", 22);
    const Bytes a = chats(0), b = chats(1), nothing;
    bool usable = false;
    auto bent = [](Bytes v) {
        v[v.size() / 2] ^= 1;
        return v;
    };
    auto long_one = [](Bytes v) {
        v.resize(meshable::contacts::chat_file::file_max + 1, 0x55);
        return v;
    };
    auto later = [](Bytes v) {
        v[4] = 3;
        meshable::base::put_little32(v.data() + v.size() - 4,
                                     meshable::contacts::crc32(v.data(), v.size() - 4));
        return v;
    };
    // The newer copy damaged: the older one. Both: a new start, and it works.
    for (const auto& bad : {bent(a), long_one(a), Bytes(3, 7), nothing}) {
        put_chats(0, bad), put_chats(1, b);
        CHECK(messages(1, &usable) == 1 && usable);
        put_chats(1, bent(b));
        CHECK(messages(1, &usable) == 0 && usable);
        healthy();
        Device d;
        CHECK(d.load() == 0);
        d.hear("again");
        d.run(2000);
        CHECK(messages(1) == 1);
    }
    // A later format, also a longer one, and files that cannot be read now:
    // no conversations, and nothing there is touched.
    const auto stays = [&](int fail_from) {
        healthy();
        const auto x = chats(0), y = chats(1);
        card::calls = 0;
        card::fail_from = fail_from;
        Device d;
        card::fail_from = -1;
        if (d.ids.identity() != Identity::card) return false;  // the identity comes first
        const bool kept = d.ids.keeps_chats();
        CHECK(d.secret() == 1 && d.load() == (kept ? 2 : -1));
        if (kept) return false;
        d.hear("not kept");
        d.run(3000);
        CHECK(chats(0) == x && chats(1) == y && d.log.size() == 1);
        return true;
    };
    put_chats(0, later(a)), put_chats(1, b);
    CHECK(stays(-1));
    put_chats(0, later(long_one(a)));
    CHECK(stays(-1));
    put_chats(0, a), put_chats(1, later(b));
    CHECK(stays(-1));
    put_chats(1, b);
    unsigned without = 0;
    int reads = 0;
    {
        healthy();
        card::calls = 0;
        Device d;
        reads = card::calls;
    }
    for (int from = 0; from < reads; ++from)
        without += stays(from);
    CHECK(without >= 8 && !stays(reads));
    // One bad read is tried again.
    for (int at = 0; at < reads; ++at) {
        healthy();
        card::calls = 0;
        card::fail_at = at;
        Device d;
        CHECK(d.ids.identity() == Identity::card && d.secret() == 1 && d.load() == 2);
    }
    healthy();
    {
        meshable::portable::SdFiles files;
        CHECK(files.mount(21) == meshable::portable::Mount::connected);
        std::array<std::uint8_t, 64> buffer{};
        std::size_t n = 0;
        using File = meshable::portable::SdFiles::File;
        CHECK(files.read_file(File::chats, 0, buffer.data(), buffer.size(), n) ==
                  meshable::portable::Read::torn &&
              n == 0);
    }
    CHECK(messages(1) == 2);
}

void swapped_during_a_save() {
    healthy();
    insert("mine", 13);
    Device d;
    CHECK(d.save(1));
    d.run(1000);
    CHECK(d.save(2));
    d.service.poll(d.now += 50);  // the save is handed to the task
    const Bytes before = file(1);
    insert("theirs", 14);  // and the card is swapped before it runs
    d.run(200);
    CHECK(file(0).empty() && file(1).empty());
    d.run(6000);
    CHECK(d.ids.identity() == Identity::card && d.secret() == -1);
    insert("mine", 13);
    CHECK(file(1) == before && reread() == 1);
    // A file where the folder should be: saving fails, nothing else breaks.
    insert("blocked", 15);
    std::ofstream(fs::path(card::root) / "MESHABLE") << "x";
    Device e;
    CHECK(e.save(4));
    e.run(5000);
    CHECK(e.ids.dirty() && e.secret() == 4);
}
std::vector<std::string> log_lines;
meshable::map::MapLog log([](const char* line) { log_lines.emplace_back(line); });
// Maps on the card (v0.1.255), read by the same task between its other work.
void maps_on_a_card() {
    namespace v = map_vectors;
    using Maps = meshable::map::Viewer::Maps;
    const auto put = [](const char* path, const unsigned char* data, std::size_t n) {
        const auto file = fs::path(card::root) / path;
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary)
            .write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(n));
    };
    static meshable::map::Viewer maps;
    const auto view = meshable::map::View{9, 131 * 256 + 128, 190 * 256 + 128};
    healthy();
    put("MESHABLE/MAPS/town.pmtiles", v::archive_split, sizeof v::archive_split);
    put("maps/osm/9/131/190.png", v::tile_4bit, sizeof v::tile_4bit);
    put("holiday/photo.txt", v::text, sizeof v::text);
    maps.card_open(320, 176);  // (the calls are renamed above, members with them)
    maps.show(view);
    Device d;
    d.service.attach_viewer(&maps);
    static meshable::map::Passing pass;
    d.service.attach_maps(&pass, &log);
    // Attached after the card was found, so it is told by the next one.
    CHECK(maps.maps() == Maps::no_card);
    maps.card_in();
    d.run(8000);
    REQUIRE(maps.maps() == Maps::some && maps.base());
    CHECK(maps.shown() == view && d.secret() == 1);
    // How long that took is in the boot log.
    CHECK(log_lines.size() == 1 && log_lines[0].rfind("Map: a picture in ", 0) == 0);
    // What is saved meanwhile is saved, and no map file is ever changed.
    const auto town = fs::path(card::root) / "MESHABLE/MAPS/town.pmtiles";
    const auto written = fs::last_write_time(town);
    for (int i = 0; i < 6; ++i) {
        maps.show({9, 125 * 256 + i * 300, 185 * 256});
        CHECK(d.save(static_cast<std::uint8_t>(2 + i)));
        d.run(1500);
        CHECK(d.load() == 2 + i || d.secret() == 2 + i);
    }
    d.run(5000);
    CHECK(!d.ids.dirty() && fs::last_write_time(town) == written &&
          fs::file_size(town) == sizeof v::archive_split);
    // Out while it is being read: the pictures go with the card, and with
    // another one comes what is on that.
    maps.show({9, 140 * 256, 195 * 256});
    d.service.poll(d.now += 20);
    insert("bare", 23);
    d.run(8000);
    CHECK(maps.maps() == Maps::none && !maps.base());
    // Every call on the way to a picture can fail once.
    healthy();
    put("MESHABLE/MAPS/town.pmtiles", v::archive_split, sizeof v::archive_split);
    for (int at = 1; at < 60; ++at) {
        meshable::portable::SdFiles files;
        REQUIRE(files.mount(21) == meshable::portable::Mount::connected);
        maps.card_in();
        maps.show(view);
        card::calls = 0;
        card::fail_at = at;
        unsigned steps = 0;
        for (; steps < 80 && maps.take(); ++steps) {
            maps.work(files);
            maps.done();
        }
        card::fail_at = -1;
        CHECK(steps < 80);
        CHECK(maps.maps() == Maps::none || (maps.base() && maps.shown() == view));
    }
    maps.card_out();
    maps.card_close();
}
// ---- a map for another card (v0.1.258) -------------------------------------------
struct Copier {
    meshable::map::Viewer maps;
    meshable::map::Passing pass;
    Device d;
    Copier() {
        d.service.attach_viewer(&maps);
        d.service.attach_maps(&pass, &log);
        maps.card_in();
        pass.share.card_in();
        maps.look();
        d.run(2000);
    }
    meshable::map::Copy& copy() { return pass.copy; }
    using Step = meshable::map::Copy::Step;
    bool until(Step step, unsigned ms = 20000) {
        for (unsigned t = 0; t < ms && copy().step() != step; t += 100)
            d.run(100);
        return copy().step() == step;
    }
    void begin() {
        meshable::map::Shelf s{};
        maps.shelf(s);
        REQUIRE(s.size == 1);
        copy().begin(s.at[0]);
    }
};
void put_map(const char* path) {
    namespace v = map_vectors;
    const auto file = fs::path(card::root) / path;
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary)
        .write(reinterpret_cast<const char*>(v::archive_split), sizeof v::archive_split);
}
// Two cards with an identity each; the first has a map and is in.
std::pair<std::string, std::string> two_cards(const char* name, std::uint8_t serial) {
    const std::string other = std::string(name) + "-other", own = name;
    healthy();
    for (const auto& [card, number, key] :
         {std::tuple{other, serial + 1, 9}, std::tuple{own, serial + 0, 5}}) {
        insert(card, static_cast<std::uint8_t>(number));
        Device d;
        CHECK(d.save(static_cast<std::uint8_t>(key)));
        d.run(3000);
        CHECK(!d.ids.dirty());
    }
    put_map("MESHABLE/MAPS/Old town.pmtiles");
    return {own, other};
}
std::map<std::string, Bytes> everything(const std::string& name) {
    std::map<std::string, Bytes> out;
    for (const auto& f : fs::recursive_directory_iterator(base / name))
        if (f.is_regular_file()) {
            std::ifstream in(f.path(), std::ios::binary);
            out[fs::relative(f.path(), base / name).string()] =
                Bytes{std::istreambuf_iterator<char>(in), {}};
        }
    return out;
}
void a_map_for_another_card() {
    using Step = Copier::Step;
    const auto [own, other] = two_cards("copy", 40);
    const auto guest_before = everything(other);
    Copier c;
    REQUIRE(c.maps.maps() == meshable::map::Viewer::Maps::some);
    c.begin();
    REQUIRE(c.until(Step::to_other));
    remove_card();
    c.d.run(4000);
    // The device stays who it is, and what is saved now waits.
    CHECK(c.d.secret() == 5 && c.d.ids.identity() == Identity::card && c.copy().guests());
    CHECK(c.maps.maps() == meshable::map::Viewer::Maps::no_card);
    CHECK(c.d.save(6));
    c.d.run(1000);
    healthy();
    insert(other, 41);
    REQUIRE(c.until(Step::to_own));
    CHECK(c.d.secret() == 6 && c.d.ids.dirty());
    c.d.run(4000);
    auto guest = everything(other);
    CHECK(guest.count("MESHABLE/MAPS/Old town.pmtiles") == 1 &&
          guest["MESHABLE/MAPS/Old town.pmtiles"] ==
              everything(own)["MESHABLE/MAPS/Old town.pmtiles"]);
    guest.erase("MESHABLE/MAPS/Old town.pmtiles");
    CHECK(guest == guest_before);  // nothing else was touched
    remove_card();
    c.d.run(3000);
    CHECK(c.copy().step() == Step::to_own && c.d.secret() == 6);
    healthy();
    insert(own, 40);
    REQUIRE(c.until(Step::done));
    CHECK(!c.copy().guests());
    c.copy().stop();
    c.d.run(5000);
    CHECK(c.d.secret() == 6 && !c.d.ids.dirty() && c.d.ids.identity() == Identity::card);
    CHECK(c.maps.maps() == meshable::map::Viewer::Maps::some ||
          c.maps.maps() == meshable::map::Viewer::Maps::looking);
    CHECK(reread() == 6);
    insert(other, 41);
    CHECK(reread() == 9);
}
// The own card comes back from another device that has used it: what it says
// now counts, and nothing older is written over it.
void own_card_used_elsewhere() {
    using Step = Copier::Step;
    const auto [own, other] = two_cards("lent", 44);
    Copier c;
    c.begin();
    REQUIRE(c.until(Step::to_other));
    remove_card();
    c.d.run(3000);
    CHECK(c.d.save(7));  // here, too
    healthy();
    insert(own, 44);
    {
        Device elsewhere;
        CHECK(elsewhere.secret() == 5 && elsewhere.save(8));
        elsewhere.run(3000);
    }
    c.d.run(5000);
    CHECK(c.d.secret() == 8 && c.d.ids.identity() == Identity::card);
    c.d.run(5000);
    CHECK(reread() == 8);
}
// Given up with the other card in: it is a card like any other then, with the
// identity that is on it. And with none in: the device's own.
void copying_given_up() {
    using Step = Copier::Step;
    const auto [own, other] = two_cards("stop", 48);
    {
        Copier c;
        c.begin();
        REQUIRE(c.until(Step::to_other));
        remove_card();
        c.d.run(3000);
        healthy();
        insert(other, 49);
        REQUIRE(c.until(Step::to_own));
        c.copy().stop();
        c.d.run(8000);
        CHECK(c.d.secret() == 9 && c.d.ids.identity() == Identity::card);
    }
    healthy();
    insert(own, 48);
    {
        Copier c;
        c.begin();
        REQUIRE(c.until(Step::to_other));
        remove_card();
        c.d.run(3000);
        c.copy().stop();
        c.d.run(8000);
        CHECK(c.d.ids.identity() == Identity::device);
        healthy();
        insert(own, 48);
        c.d.run(8000);
        CHECK(c.d.secret() == 5 && c.d.ids.identity() == Identity::card);
    }
}
// Every call to either card fails once, and the power of the other one fails
// after any number of bytes: both identities stay whole, and what is on the
// other card is the whole map or none.
void copying_with_failures() {
    using Step = Copier::Step;
    const auto cards = two_cards("fail", 52);
    const auto& own = cards.first;
    const auto& other = cards.second;
    const auto before = everything(other);
    const auto whole = everything(own)["MESHABLE/MAPS/Old town.pmtiles"];
    const auto round = [&](auto trouble) {
        healthy();
        fs::remove(base / other / "MESHABLE/MAPS/Old town.pmtiles");
        insert(own, 52);
        Copier c;
        if (c.maps.maps() != meshable::map::Viewer::Maps::some) return;
        c.begin();
        (void)c.until(Step::to_other, 3000);
        remove_card();
        c.d.run(3000);
        healthy();
        insert(other, 53);
        trouble();
        for (int i = 0; i < 60 && c.copy().step() != Step::to_own; ++i)
            c.d.run(100);
        healthy();
        remove_card();
        c.d.run(3000);
        healthy();
        insert(own, 52);
        c.d.run(4000);
        CHECK(c.d.secret() == 5);
        c.copy().stop();
        auto now = everything(other);
        const auto map = now.find("MESHABLE/MAPS/Old town.pmtiles");
        CHECK(map == now.end() || map->second == whole);
        if (map != now.end()) now.erase(map);
        now.erase("MESHABLE/MAPS/COMING.PRT");  // the next one that copies takes it away
        CHECK(now == before);
    };
    for (int at = 0; at < 40; ++at)
        round([at] {
            card::calls = 0;
            card::fail_at = at;
        });
    for (long bytes = 1; bytes < static_cast<long>(whole.size()); bytes += 997)
        round([bytes] { card::power = bytes; });
    healthy();
}
// ---- the way its owner walks (v0.1.260) --------------------------------------------
struct Hiker {
    meshable::places::Way way;
    meshable::places::WayKeeper keeper;
    sim::Walker who;
    std::uint32_t when{1798491600};
    Hiker() {
        keeper.attach(&way);
        who.way = {{0, 0}, {300, 0}, {300, 400}, {800, 400}};
    }
    void walk(Device& d, int seconds) {
        for (int i = 0; i < seconds; ++i) {
            d.run(1000);
            (void)way.take(who.step(), d.now, ++when);
        }
    }
};
std::string route(const std::string& name, const char* file = "NOW.gpx") {
    std::ifstream in(base / name / "MESHABLE/ROUTES" / file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
bool is_whole(const std::string& gpx) {
    return gpx.size() > 14 && gpx.compare(gpx.size() - 7, 7, "</gpx>\n") == 0;
}
void a_route_on_the_card() {
    using State = meshable::places::Way::State;
    const auto h = std::make_unique<Hiker>();
    healthy();
    insert("route", 60);
    std::size_t steps = 0;
    {
        Device d;
        d.service.attach_ways(&h->keeper);
        CHECK(d.save(6));
        h->keeper.card_in();  // attached after the card was found
        h->way.start(1, d.now);
        h->walk(d, 200);
        CHECK(is_whole(route("route")));
        // Out and in again while walking: nothing of the way is lost.
        remove_card();
        h->walk(d, 60);
        CHECK(h->keeper.card() == meshable::places::WayKeeper::Card::none);
        healthy();
        insert("route", 60);
        h->walk(d, 60);
        d.run(25000);
        CHECK(h->keeper.card() == meshable::places::WayKeeper::Card::kept);
        steps = h->way.size();
        CHECK(steps > 5 && h->way.state() == State::recording);
        CHECK(is_whole(route("route")) && !fs::exists(base / "route/MESHABLE/ROUTES/NEXT.gpx"));
    }
    {  // Switched off and on: the same way, and it goes on.
        const auto again = std::make_unique<Hiker>();
        Device d;
        CHECK(d.secret() == 6);
        d.service.attach_ways(&again->keeper);
        again->keeper.card_in();
        d.run(5000);
        CHECK(again->way.size() == steps && again->way.state() == State::recording);
        CHECK(again->way.id() == h->way.id());
        // Another one: the old one keeps its name.
        again->way.start(2, d.now);
        again->walk(d, 100);
        d.run(25000);
        unsigned kept = 0;
        for (const auto& f : fs::directory_iterator(base / "route/MESHABLE/ROUTES"))
            kept += is_whole(route("route", f.path().filename().c_str()));
        CHECK(kept == 2 && d.secret() == 6 && !d.ids.dirty());
        again->keeper.forget();
        d.run(5000);
        CHECK(route("route").empty());
    }
}
// A map is copied to another card meanwhile: the way never gets onto that one,
// and is on the own one, whole, once it is back.
void a_route_and_another_card() {
    using Step = Copier::Step;
    const auto [own, other] = two_cards("routes", 62);
    const auto before = everything(other);
    const auto h = std::make_unique<Hiker>();
    Copier c;
    c.d.service.attach_ways(&h->keeper);
    h->keeper.card_in();
    h->way.start(1, c.d.now);
    h->walk(c.d, 60);
    c.begin();
    REQUIRE(c.until(Step::to_other));
    remove_card();
    h->walk(c.d, 20);
    healthy();
    insert(other, 63);
    h->walk(c.d, 20);
    REQUIRE(c.until(Step::to_own));
    h->walk(c.d, 10);
    auto now = everything(other);
    now.erase("MESHABLE/MAPS/Old town.pmtiles");
    CHECK(now == before);
    remove_card();
    c.d.run(3000);
    healthy();
    insert(own, 62);
    h->walk(c.d, 20);
    c.d.run(25000);
    CHECK(h->keeper.card() == meshable::places::WayKeeper::Card::kept);
    CHECK(is_whole(route(own)) && c.d.secret() == 5);
}
// Each call fails once while a way is written: it is tried again, and in the end
// all of it is there. What was there before is never lost.
void a_route_with_failures() {
    for (int at = 0; at < 90; ++at) {
        healthy();
        fs::remove_all(base / "routefail");
        insert("routefail", 64);
        {
            const auto old = std::make_unique<Hiker>();
            Device d;
            d.service.attach_ways(&old->keeper);
            old->keeper.card_in();
            old->way.start(1, d.now);
            old->walk(d, 40);
            old->way.stop();
            d.run(3000);
        }
        const auto was = route("routefail");
        REQUIRE(is_whole(was));
        const auto h = std::make_unique<Hiker>();
        Device d;
        d.service.attach_ways(&h->keeper);
        h->keeper.card_in();
        h->way.start(2, d.now);
        card::calls = 0;
        card::fail_at = at;
        h->walk(d, 40);
        d.run(3000);
        card::fail_at = -1;
        d.run(30000);
        CHECK(h->keeper.card() == meshable::places::WayKeeper::Card::kept);
        CHECK(is_whole(route("routefail")));
        bool old_there = false;
        for (const auto& f : fs::directory_iterator(base / "routefail/MESHABLE/ROUTES"))
            old_there = old_there || route("routefail", f.path().filename().c_str()) == was;
        CHECK(old_there);
    }
    healthy();
}
}  // namespace

int main() {
    char name[] = "/tmp/meshable-cards-XXXXXX";
    const char* made = mkdtemp(name);
    CHECK(made != nullptr);
    if (!made) return meshable_test::summary("identity_files");
    base = made;
    sdk_task_stub::accept_worker = true;
    life_of_a_card(false);
    every_call_can_fail();
    read_errors_are_retried();
    damaged_files();
    swapped_during_a_save();
    conversations_on_a_card();
    conversations_survive_a_failed_write();
    conversation_files_gone_wrong();
    maps_on_a_card();
    a_map_for_another_card();
    own_card_used_elsewhere();
    copying_given_up();
    copying_with_failures();
    a_route_on_the_card();
    a_route_and_another_card();
    a_route_with_failures();
    life_of_a_card(true);
    fs::remove_all(base);
    return meshable_test::summary("identity_files");
}
