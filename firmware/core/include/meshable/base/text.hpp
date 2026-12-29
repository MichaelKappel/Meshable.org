#pragma once
// Plain text without the C library's locale (v0.1.262): what kind of character
// something is, numbers in words of others, and copies that always end.
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>

namespace meshable::base {

constexpr bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}
constexpr char lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
}
constexpr bool is_letter(char c) noexcept {
    return lower(c) >= 'a' && lower(c) <= 'z';
}
constexpr bool is_word(char c) noexcept {
    return is_letter(c) || is_digit(c);
}
// The value of a hexadecimal digit, or -1.
constexpr int hex_digit(char c) noexcept {
    const char l = lower(c);
    return is_digit(l) ? l - '0' : l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
}
// Reads `size` bytes from twice as many hexadecimal digits.
constexpr bool read_hex(const char* t, std::uint8_t* out, std::size_t size) noexcept {
    for (std::size_t i = 0; i < size; ++i) {
        const int high = hex_digit(t[2 * i]), low = high < 0 ? -1 : hex_digit(t[2 * i + 1]);
        if (low < 0) return false;
        out[i] = static_cast<std::uint8_t>(high << 4 | low);
    }
    return true;
}
// Whether two texts are the same but for large and small letters.
constexpr bool same_words(const char* a, const char* b) noexcept {
    for (; *a && lower(*a) == lower(*b); ++a, ++b) {
    }
    return !*a && !*b;
}
// Whether `query` stands somewhere in `text`, whatever its large and small letters.
constexpr bool holds(std::string_view text, std::string_view query) noexcept {
    for (std::size_t i = 0; i + query.size() <= text.size(); ++i) {
        std::size_t n = 0;
        while (n < query.size() && lower(text[i + n]) == lower(query[n]))
            ++n;
        if (n == query.size()) return true;
    }
    return false;
}

// The digits at `t`, which then stands behind them. More than 32 bits hold
// becomes `too_large`, however many digits there are.
inline constexpr std::uint64_t too_large = std::uint64_t{1} << 32;
template <class Char>
constexpr std::uint64_t read_number(Char*& t) noexcept {
    std::uint64_t v = 0;
    for (; is_digit(*t); ++t)
        if (v < too_large) v = v * 10 + static_cast<unsigned>(*t - '0');
    return v < too_large ? v : too_large;
}

// printf into a fixed buffer, clipping to fit and always terminating. Screen
// text is clipped on purpose, so this keeps format checking but not
// truncation warnings.
inline void fit(char* out, std::size_t size, const char* format, ...) noexcept
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;
inline void fit(char* out, std::size_t size, const char* format, ...) noexcept {
    if (!out || !size) return;
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(out, size, format, args);
    va_end(args);
    if (n < 0) out[0] = 0;
}
// As much of a text as there is room for.
template <std::size_t N>
constexpr void copy_text(char (&out)[N], const char* text) noexcept {
    std::size_t n = 0;
    for (; text[n] && n + 1 < N; ++n)
        out[n] = text[n];
    out[n] = 0;
}

}  // namespace meshable::base
