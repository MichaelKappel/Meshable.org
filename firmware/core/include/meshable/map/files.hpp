#pragma once
// What maps need from the card (v0.1.255). Paths start at its top, without a
// slash in front. One file is open for reading at a time, and one for writing.
#include <cstddef>
#include <cstdint>

namespace meshable::map {

inline constexpr std::size_t path_max = 96, file_name_max = 64;
// Where maps that arrive are put (v0.1.258), and what one is called until it
// is whole: a card pulled out in the middle holds no broken map.
inline constexpr const char *maps_folder = "MESHABLE/MAPS", *maps_end = ".pmtiles",
                            *part_file = "MESHABLE/MAPS/COMING.PRT";

class Files {
public:
    // The entry `index` of a folder ("" is the top one). False: no more.
    virtual bool entry(const char* folder, unsigned index, char* name, std::size_t size,
                       bool& is_folder) noexcept = 0;
    virtual bool open(const char* path) noexcept = 0;
    virtual std::uint32_t size() noexcept = 0;
    virtual bool read(std::uint32_t at, void* out, std::size_t n) noexcept = 0;
    virtual void close() noexcept = 0;

    // ---- writing (v0.1.258), only for maps. Nothing is ever written over.
    // `part_file`, new and empty, with its folders; what was there is gone.
    virtual bool begin_part() noexcept { return false; }
    // Goes on with it at this length, after another card was in.
    virtual bool resume_part(std::uint32_t size) noexcept {
        (void)size;
        return false;
    }
    virtual bool append(const void* data, std::size_t n) noexcept {
        (void)data;
        (void)n;
        return false;
    }
    virtual bool end_part() noexcept { return false; }  // written down, closed
    // The part gets its name. False: there is such a file, or no card.
    virtual bool name_part(const char* path) noexcept {
        (void)path;
        return false;
    }
    virtual void drop_part() noexcept {}
    virtual bool remove(const char* path) noexcept {
        (void)path;
        return false;
    }
    // Free bytes on the card; false: it does not say. May take seconds.
    virtual bool room(std::uint64_t& bytes) noexcept {
        (void)bytes;
        return false;
    }
    // Which card it is; 0: unknown.
    virtual std::uint64_t card() noexcept { return 0; }

protected:
    ~Files() = default;
};

}  // namespace meshable::map
