#pragma once
// What the map needs from the card (v0.1.255). Paths start at its top, without
// a slash in front. One file is open at a time.
#include <cstddef>
#include <cstdint>

namespace meshable::map {

inline constexpr std::size_t path_max = 96, file_name_max = 64;

class Files {
public:
    // The entry `index` of a folder ("" is the top one). False: no more.
    virtual bool entry(const char* folder, unsigned index, char* name, std::size_t size,
                       bool& is_folder) noexcept = 0;
    virtual bool open(const char* path) noexcept = 0;
    virtual std::uint32_t size() noexcept = 0;
    virtual bool read(std::uint32_t at, void* out, std::size_t n) noexcept = 0;
    virtual void close() noexcept = 0;

protected:
    ~Files() = default;
};

}  // namespace meshable::map
