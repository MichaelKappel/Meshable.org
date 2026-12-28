// A real continent from the website (v0.1.258) as the map page draws it: every
// zoom step at places all over the world has a picture, and no tile takes long
// to find. Given a second argument it writes what the screen shows, for people.
//     test_continent FILE [FOLDER]
#include "check.hpp"
#include "meshable/map/viewer.hpp"
#include "../../tools/ui_gallery/png.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace meshable;
namespace {
struct Disk final : map::Files {
    std::string file;
    std::FILE* at{};
    std::uint32_t bytes{};
    std::size_t reads{};
    bool named{true};  // as the website names it
    bool entry(const char* folder, unsigned index, char* name, std::size_t size,
               bool& is_folder) noexcept override {
        if (std::strcmp(folder, map::maps_folder) != 0 || index) return false;
        (void)std::snprintf(name, size, "%s", named ? "oceania.pmtiles" : "Other.pmtiles");
        is_folder = false;
        return true;
    }
    bool open(const char*) noexcept override {
        close();
        at = std::fopen(file.c_str(), "rb");
        if (!at) return false;
        (void)std::fseek(at, 0, SEEK_END);
        bytes = static_cast<std::uint32_t>(std::ftell(at));
        return true;
    }
    std::uint32_t size() noexcept override { return bytes; }
    bool read(std::uint32_t from, void* out, std::size_t n) noexcept override {
        ++reads;
        return std::fseek(at, static_cast<long>(from), SEEK_SET) == 0 &&
               std::fread(out, 1, n, at) == n;
    }
    void close() noexcept override {
        if (at) (void)std::fclose(at);
        at = nullptr;
    }
};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    Disk disk;
    disk.file = argv[1];
    map::Viewer v;
    v.card_in();
    constexpr std::uint16_t wide = 480, high = 162;
    v.open(wide, high);
    const struct {
        const char* name;
        double lat, lon;
    } towns[] = {{"chicago", 41.88, -87.63}, {"lima", -12.05, -77.04},    {"berlin", 52.52, 13.4},
                 {"nairobi", -1.29, 36.82},  {"tokyo", 35.68, 139.69},    {"sydney", -33.87, 151.2},
                 {"suva", -18.12, 178.45},   {"mcmurdo", -77.85, 166.67}, {"origin", 0.01, 0.01}};
    for (const auto& p : towns)
        for (unsigned zoom = 0; zoom <= 8; ++zoom) {
            const auto view = map::view_of(places::Point{static_cast<std::int32_t>(p.lat * 1e7),
                                                         static_cast<std::int32_t>(p.lon * 1e7)},
                                           zoom);
            v.show(view);
            disk.reads = 0;
            unsigned jobs = 0;
            while (v.take() && jobs < 200) {
                v.work(disk);
                v.done();
                ++jobs;
            }
            CHECK(v.maps() == map::Viewer::Maps::some && v.base() && v.shown() == view);
            CHECK(v.credit() &&
                  !std::strcmp(v.credit(), disk.named ? "Natural Earth" : "(c) OpenStreetMap"));
            // At most eight tiles, each with the ones above it that are tried first.
            CHECK(jobs < 60 && disk.reads < 160);
            if (!v.base()) continue;
            bool drawn = false;
            for (std::size_t i = 1; i < std::size_t{wide} * high; ++i)
                drawn = drawn || !(v.base()[i] == v.base()[0]);
            CHECK(drawn || zoom > 4);  // the open sea is one colour
            if (argc > 2)
                gallery::write_png(
                    std::string(argv[2]) + "/" + p.name + "-" + std::to_string(zoom) + ".png",
                    v.base(), wide, high, 1);
        }
    // Every single tile that is in the file can be found and drawn.
    if (!disk.open("")) return 2;
    map::Archive archive;
    if (!archive.begin(disk)) return 2;
    std::vector<ui::Pixel> pixels(std::size_t{map::tile_px} * map::tile_px);
    std::vector<std::uint8_t> packed, work(map::png_work);
    unsigned there = 0, bad = 0;
    for (unsigned z = 0; z <= 8; ++z)
        for (std::uint32_t x = 0; x < 1u << z; ++x)
            for (std::uint32_t y = 0; y < 1u << z; ++y) {
                map::Archive::Tile t{};
                if (!archive.find(disk, z, x, y, t) || !t.size) continue;
                ++there;
                packed.resize(t.size);
                if (!disk.read(t.at, packed.data(), t.size) ||
                    !map::Png::tile(packed.data(), t.size, work.data(), pixels.data()))
                    ++bad;
            }
    std::printf("%u tiles, %u of them bad\n", there, bad);
    CHECK(there > 1500 && !bad);
    map::Shelf shelf;
    v.shelf(shelf);
    CHECK(shelf.size == 1 && shelf.at[0].bytes == disk.bytes && shelf.at[0].about.most <= 8 &&
          shelf.at[0].about.least == 0);
    disk.close();
    // The same file under another name: whose it is, is not known.
    disk.named = false;
    v.changed();
    v.show({3, 1024, 1024});
    while (v.take()) {
        v.work(disk);
        v.done();
    }
    CHECK(v.credit() && !std::strcmp(v.credit(), "(c) OpenStreetMap"));
    v.close();
    CHECK(!v.credit());
    return meshable_test::summary("test_continent");
}
