// The small things everything else stands on (base/, v0.1.262).
#include "check.hpp"
#include "meshable/base/bytes.hpp"
#include "meshable/base/queue.hpp"
#include "meshable/base/text.hpp"
#include <cstring>
#include <string>
#include <vector>

using namespace meshable::base;

namespace {
void numbers_in_bytes() {
    const std::uint8_t b[] = {0x01, 0x02, 0x83, 0xf4, 0x05, 0x06, 0x07, 0xff};

    CHECK(little<std::uint16_t>(b) == 0x0201 && big<std::uint16_t>(b) == 0x0102);
    CHECK(little<std::uint32_t>(b) == 0xf4830201 && big<std::uint32_t>(b) == 0x010283f4);
    CHECK(little<std::uint64_t>(b) == 0xff070605f4830201 &&
          big<std::uint64_t>(b) == 0x010283f4050607ff);
    CHECK(little<std::int16_t>(b + 2) == static_cast<std::int16_t>(0xf483));
    CHECK(little<std::uint64_t>(b, 3) == 0x830201 && little<std::uint64_t>(b, 0) == 0);
    std::uint8_t out[8]{};
    put_little(out, std::uint64_t{0xff070605f4830201});
    CHECK(!std::memcmp(out, b, 8));
    put_big(out, std::uint64_t{0x010283f4050607ff});
    CHECK(!std::memcmp(out, b, 8));
    put_little32(out, 0x04030201);
    put_big(out + 4, std::int16_t{-2});
    const std::uint8_t mixed[] = {1, 2, 3, 4, 0xff, 0xfe, 7, 0xff};
    CHECK(!std::memcmp(out, mixed, 8) && little32(out) == 0x04030201);
    const std::string check = "123456789";  // the check value of this CRC
    CHECK(crc32(reinterpret_cast<const std::uint8_t*>(check.data()), 9) == 0xcbf43926u);
    CHECK(crc32(b, 0) == 0);
    CHECK(nonzero(b) && !nonzero(std::array<std::uint8_t, 4>{}));
}

void letters_and_numbers() {
    for (int c = 0; c < 128; ++c) {
        const char ch = static_cast<char>(c);
        const bool digit = c >= 48 && c <= 57, large = c >= 65 && c <= 90,
                   small = c >= 97 && c <= 122;
        CHECK(is_digit(ch) == digit && is_letter(ch) == (large || small) &&
              is_word(ch) == (digit || large || small));
        CHECK(lower(ch) == (large ? c + 32 : c));
        const int hex = digit                 ? c - 48
                        : c >= 65 && c <= 70  ? c - 55
                        : c >= 97 && c <= 102 ? c - 87
                                              : -1;
        CHECK(hex_digit(ch) == hex);
    }
    std::uint8_t key[3]{};
    CHECK(read_hex("0aF1ff", key, 3) && key[0] == 10 && key[1] == 0xf1 && key[2] == 255);
    CHECK(!read_hex("0aF", key, 2) && !read_hex("0g", key, 1) && !read_hex("", key, 1));
    CHECK(same_words("Maps", "mAPS") && !same_words("Map", "Maps") && !same_words("Maps", "Map"));
    CHECK(holds("A Trail Map", "trail") && holds("abc", "") && holds("abab", "bab") &&
          !holds("ab", "abc") && !holds("abc", "ca"));
    const auto number = [](const char* t, const char* rest) {
        const auto v = read_number(t);
        CHECK(!std::strcmp(t, rest));
        return v;
    };
    CHECK(number("0", "") == 0 && number("0042 m", " m") == 42 && number("x", "x") == 0);
    CHECK(number("4294967295.", ".") == 0xffffffffu && number("4294967296", "") == too_large);
    CHECK(number("99999999999999999999999999", "") == too_large);
    char out[6];
    fit(out, sizeof out, "%s", "too long");
    CHECK(std::string(out) == "too l");
    copy_text(out, "too long");
    CHECK(std::string(out) == "too l");
    copy_text(out, "hi");
    CHECK(std::string(out) == "hi");
}

void a_line_of_things() {
    Queue<std::string, 3> q;
    std::string s;
    CHECK(q.empty() && !q.take(s) && !q.take());
    CHECK(q.add("a") && q.add("b") && q.add("c") && !q.add("d") && q.full());
    q.push("d");  // the oldest gives way
    CHECK(q.size() == 3 && q[0] == "b" && q[2] == "d");
    q.remove(1);
    q.remove(7);
    CHECK(q.size() == 2 && q[1] == "d");
    CHECK(q.add_first().empty() && q.size() == 3);
    q[0] = "z";
    std::string all;
    for (const auto& t : q)
        all += t;
    CHECK(all == "zbd" && q.take(s) && s == "z" && *q.take() == "b" && q.size() == 1);
    CHECK(q.add().empty());  // new, whatever stood there before
    q.wipe();
    CHECK(q.empty() && q[0].empty() && q[1].empty() && q[2].empty());
}
}  // namespace

int main() {
    numbers_in_bytes();
    letters_and_numbers();
    a_line_of_things();
    return meshable_test::summary("base");
}
