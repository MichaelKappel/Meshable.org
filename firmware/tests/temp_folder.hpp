#pragma once
// A folder of the test's own, gone when the test is (v0.1.262).
#include "check.hpp"
#include <cstdlib>
#include <filesystem>
#include <string>

namespace meshable_test {

struct TempFolder {
    std::filesystem::path base;
    explicit TempFolder(const std::string& name) {
        std::string pattern = "/tmp/meshable-" + name + "-XXXXXX";
        CHECK(::mkdtemp(pattern.data()));
        base = pattern;
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(base, ignored);
    }
};

}  // namespace meshable_test
