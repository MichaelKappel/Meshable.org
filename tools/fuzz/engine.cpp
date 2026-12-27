// A search for input that breaks something, guided by which code each input
// reaches (v0.1.252). It keeps what reaches new code and changes that further,
// so it gets past checks that random changes to good input rarely pass. It
// needs only GCC or Clang: the compiler calls __sanitizer_cov_trace_pc() in
// every block of the targets (-fsanitize-coverage=trace-pc); this file itself
// is compiled without. tools/fuzz.py builds and runs it.
//
//     engine NAME --runs N [--seed S] [--keep FILE]
//     engine NAME --replay FILE
//
// The same seed and number of runs try the same input. What is being tried is
// always in FILE (four bytes that say how long it is, then the input), so it is
// there when a run ends the program.
#include "targets.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

namespace {
constexpr std::size_t map_size = 1u << 15;
std::array<std::uint8_t, map_size> hits{};
std::uintptr_t last = 0;
bool counting = false;

struct Rng {
    std::uint64_t s;
    std::uint64_t next() noexcept {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    }
    std::size_t below(std::size_t n) noexcept { return n ? next() % n : 0; }
};

// How often a step from one block to the next was taken, roughly.
std::uint8_t bucket(std::uint8_t n) noexcept {
    return n == 0    ? 0
           : n == 1  ? 1
           : n == 2  ? 2
           : n == 3  ? 4
           : n < 8   ? 8
           : n < 16  ? 16
           : n < 32  ? 32
           : n < 128 ? 64
                     : 128;
}

void change(Rng& r, fuzz::Bytes& b, const std::vector<fuzz::Bytes>& corpus, std::size_t most) {
    static constexpr std::uint8_t edge[] = {0, 1, 2, 0x7f, 0x80, 0xfe, 0xff, 0x10, 0x20, 0x40};
    const auto at = [&] { return static_cast<std::ptrdiff_t>(r.below(b.size() + 1)); };
    for (std::size_t n = 1 + r.below(1u << r.below(5)); n; --n) switch (r.below(9)) {
            case 0:
                if (!b.empty()) b[r.below(b.size())] ^= static_cast<std::uint8_t>(1u << r.below(8));
                break;
            case 1:
                if (!b.empty()) b[r.below(b.size())] = static_cast<std::uint8_t>(r.next());
                break;
            case 2:
                if (!b.empty()) b[r.below(b.size())] = edge[r.below(sizeof edge)];
                break;
            case 3:
                if (!b.empty()) {
                    auto& v = b[r.below(b.size())];
                    v = static_cast<std::uint8_t>(v + 1 + r.below(8) - 5);
                }
                break;
            case 4:
                b.insert(b.begin() + at(), 1 + r.below(8), static_cast<std::uint8_t>(r.next()));
                break;
            case 5:
                if (!b.empty()) {
                    const auto from = r.below(b.size()), len = 1 + r.below(8);
                    b.erase(b.begin() + static_cast<std::ptrdiff_t>(from),
                            b.begin() + static_cast<std::ptrdiff_t>(std::min(b.size(), from + len)));
                }
                break;
            case 6:
                b.resize(r.below(b.size() + 1));
                break;
            case 7: {  // a piece of another one
                const auto& o = corpus[r.below(corpus.size())];
                if (o.empty()) break;
                const auto from = r.below(o.size()), len = 1 + r.below(o.size() - from);
                const auto* p = o.data() + from;
                const fuzz::Bytes piece(p, p + len);
                b.insert(b.begin() + at(), piece.begin(), piece.end());
                break;
            }
            default: {  // a piece of itself, over another place
                if (b.size() < 2) break;
                const auto from = r.below(b.size()), to = r.below(b.size());
                const auto len = 1 + r.below(b.size() - std::max(from, to));
                std::memmove(b.data() + to, b.data() + from, len);
                break;
            }
        }
    if (b.size() > most) b.resize(most);
}

// Memory that is a file: what is in it stays when the program is ended.
class Kept {
public:
    Kept(const char* path, std::size_t most) : room_(most) {
        const int fd = path ? ::open(path, O_RDWR | O_CREAT | O_TRUNC, 0600) : -1;
        if (fd < 0) return;
        void* p = MAP_FAILED;
        if (::ftruncate(fd, static_cast<off_t>(4 + most)) == 0)
            p = ::mmap(nullptr, 4 + most, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p != MAP_FAILED) to_ = static_cast<std::uint8_t*>(p);
    }
    void put(const fuzz::Bytes& b) {
        if (!to_) return;
        const auto n = static_cast<std::uint32_t>(std::min(b.size(), room_));
        std::memcpy(to_, &n, 4);
        if (n) std::memcpy(to_ + 4, b.data(), n);
    }

private:
    std::uint8_t* to_{};
    std::size_t room_;
};

void run(const fuzz::Target& t, const fuzz::Bytes& b) {
    const fuzz::Bytes exact(b.begin(), b.end());  // a read past the end is seen
    last = 0;
    counting = true;
    t.run(exact.data(), exact.size());
    counting = false;
}

int replay(const fuzz::Target& t, const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return std::fprintf(stderr, "cannot read %s\n", path), 2;
    std::uint32_t n = 0;
    const bool whole = std::fread(&n, 4, 1, f) == 1 && n <= 1u << 20;
    fuzz::Bytes b(whole ? n : 0);
    const bool all = std::fread(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    if (!whole || !all) return std::fprintf(stderr, "%s is not such a file\n", path), 2;
    run(t, b);
    std::printf("%s: %zu bytes, nothing wrong\n", t.name, b.size());
    return 0;
}

int search(const fuzz::Target& t, std::uint64_t runs, std::uint64_t seed, const char* path) {
    Rng r{seed * 0x9e3779b97f4a7c15ull ^ 0xd1b54a32d192ed03ull};
    std::array<std::uint8_t, map_size> seen{};
    std::vector<fuzz::Bytes> corpus;
    std::size_t reached = 0, longest = t.most;
    for (const auto& s : t.seeds())
        longest = std::max(longest, s.size());
    Kept kept(path, longest);
    const auto look = [&](const fuzz::Bytes& b) {
        hits.fill(0);
        kept.put(b);
        run(t, b);
        bool fresh = false;
        for (std::size_t i = 0; i < map_size; ++i) {
            if (i % 8 == 0) {  // most of the map is empty
                std::uint64_t any;
                std::memcpy(&any, hits.data() + i, 8);
                if (!any) {
                    i += 7;
                    continue;
                }
            }
            const auto h = bucket(hits[i]);
            if (!h || (seen[i] & h) == h) continue;
            reached += !seen[i];
            seen[i] = static_cast<std::uint8_t>(seen[i] | h);
            fresh = true;
        }
        if (fresh) corpus.push_back(b);
    };
    look({});
    for (const auto& s : t.seeds())
        look(s);
    const auto first = corpus.size(), start = reached;
    if (first < 2) return std::fprintf(stderr, "%s: the good input reaches nothing\n", t.name), 2;
    for (std::uint64_t i = 0; i < runs; ++i) {
        // Mostly what was found last: that is where new code is.
        const auto back = r.below(2) ? r.below(std::min<std::size_t>(corpus.size(), 32))
                                     : r.below(corpus.size());
        auto b = corpus[corpus.size() - 1 - back];
        change(r, b, corpus, t.most);
        look(b);
    }
    std::printf("%s: %llu inputs, %zu kept, %zu ways through the code (%zu with good input)\n",
                t.name, static_cast<unsigned long long>(runs), corpus.size(), reached, start);
    return 0;
}
}  // namespace

extern "C" void __sanitizer_cov_trace_pc() {
    if (!counting) return;
    const auto here = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto mixed = (here ^ here >> 16) * 0x9e3779b1u;
    auto& h = hits[(mixed ^ last) % map_size];
    if (h < 255) ++h;
    last = mixed >> 1;
}

void fuzz::wrong(const char* what, const char* file, int line) {
    std::fprintf(stderr, "%s:%d: must hold for any input: %s\n", file, line, what);
    std::abort();
}

int main(int argc, char** argv) {
    const char *path = nullptr, *again = nullptr;
    std::uint64_t runs = 10000, seed = 1;
    if (argc < 2) {
        for (const auto& t : fuzz::targets())
            std::printf("%s\n", t.name);
        return 0;
    }
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string word = argv[i];
        if (word == "--runs")
            runs = std::strtoull(argv[i + 1], nullptr, 10);
        else if (word == "--seed")
            seed = std::strtoull(argv[i + 1], nullptr, 10);
        else if (word == "--keep")
            path = argv[i + 1];
        else if (word == "--replay")
            again = argv[i + 1];
        else
            return std::fprintf(stderr, "what is %s?\n", argv[i]), 2;
    }
    for (const auto& t : fuzz::targets())
        if (std::strcmp(t.name, argv[1]) == 0)
            return again ? replay(t, again) : search(t, runs, seed, path);
    return std::fprintf(stderr, "no target %s\n", argv[1]), 2;
}
