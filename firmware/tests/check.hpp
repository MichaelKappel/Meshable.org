#pragma once
// Shared assertion helpers for host tests.
//
// CHECK records a failure with file, line and expression, then continues,
// so one run reports every broken expectation. REQUIRE stops the current
// test function. Finish main() with `return meshable_test::summary("name");`.
#include <cstdio>
#include <cstdlib>

namespace meshable_test {
inline unsigned checks = 0, failures = 0;
inline bool record(bool ok, const char* expr, const char* file, int line) noexcept {
    ++checks;
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", file, line, expr);
    }
    return ok;
}
// The exit status without a summary line, for modes whose output another
// tool parses (v0.1.239). Failures are still printed as they happen.
inline int status() noexcept {
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
inline int summary(const char* name) noexcept {
    if (failures) {
        std::fprintf(stderr, "%s: %u of %u checks failed\n", name, failures, checks);
        return EXIT_FAILURE;
    }
    std::printf("%s: %u checks passed\n", name, checks);
    return EXIT_SUCCESS;
}
}  // namespace meshable_test

#define CHECK(expr) \
    (void)::meshable_test::record(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define REQUIRE(expr)                                                                             \
    do {                                                                                          \
        if (!::meshable_test::record(static_cast<bool>(expr), #expr, __FILE__, __LINE__)) return; \
    } while (false)
