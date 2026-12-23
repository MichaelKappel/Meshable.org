#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#define FILE_READ "r"
#define FILE_WRITE "w"
namespace fs {
class File {
public:
    File() = default;
    explicit File(std::vector<std::uint8_t>* p) : p_(p) {}
    explicit operator bool() const { return p_ != nullptr; }
    bool isDirectory() const { return false; }
    std::size_t size() const { return p_ ? p_->size() : 0; }
    std::size_t read(std::uint8_t* b, std::size_t n) {
        if (!p_ || n > p_->size()) return 0;
        for (std::size_t i = 0; i < n; ++i)
            b[i] = (*p_)[i];
        return n;
    }
    std::size_t write(const std::uint8_t* b, std::size_t n) {
        if (!p_) return 0;
        p_->assign(b, b + n);
        return n;
    }
    void flush() {}
    void close() { p_ = nullptr; }

private:
    std::vector<std::uint8_t>* p_{};
};
class FS {
public:
    std::map<std::string, std::vector<std::uint8_t>> files;
    unsigned opens{};
    bool failed{};
    File open(const char* path, const char* mode) {
        ++opens;
        if (failed) return {};
        if (mode[0] == 'w') {
            files[path].clear();
            return File(&files[path]);
        }
        auto i = files.find(path);
        return i == files.end() ? File{} : File(&i->second);
    }
    bool exists(const char* path) { return files.count(path) != 0; }
};
}  // namespace fs
