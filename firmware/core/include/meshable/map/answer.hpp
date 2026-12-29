#pragma once
// What a web server says (v0.1.259), as it comes in, piece by piece: the few
// lines of its head that matter, then the body, of a length that is known or in
// chunks. Behind one answer the next may begin on the same connection.
#include "shelf.hpp"

namespace meshable::map {

class Answer {
public:
    enum class At : std::uint8_t { head, length, chunk, chunk_end, trailer, whole, bad };

    void begin() noexcept { *this = {}; }
    // Takes from what came in what belongs to this answer, and gives the bytes
    // of the body to `body(data, n)`. How many were taken; all, unless it is
    // whole, or bad.
    template <class Body>
    std::size_t take(const char* in, std::size_t n, Body&& body) noexcept {
        std::size_t at = 0;
        while (at < n && at_ != At::whole && at_ != At::bad) {
            if (at_ == At::length && in_body()) {
                const auto part = std::min<std::size_t>(left_, n - at);
                body(in + at, part);
                at += part;
                left_ -= static_cast<std::uint32_t>(part);
                if (!left_) at_ = chunked_ ? At::chunk_end : At::whole;
                continue;
            }
            const char c = in[at++];
            if (c == '\n') {
                if (size_ && line_[size_ - 1] == '\r') --size_;
                line_[size_] = 0;
                line();
                size_ = 0;
            } else if (size_ + 1 < sizeof line_) {
                line_[size_++] = c;
            }
        }
        return at;
    }
    At at() const noexcept { return at_; }
    bool whole() const noexcept { return at_ == At::whole; }
    // The head has been read.
    bool begun() const noexcept { return at_ != At::head && at_ != At::bad; }
    unsigned status() const noexcept { return status_; }
    // The length of the body, 0 while it is not known.
    std::uint32_t length() const noexcept { return length_; }
    // Nothing more comes on this connection.
    bool last() const noexcept { return last_; }
    // Seconds to wait before asking again; 0: it does not say.
    unsigned wait() const noexcept { return wait_; }

private:
    bool in_body() const noexcept { return left_ != 0; }
    static std::uint32_t number(const char* t) noexcept {
        std::uint64_t v = 0;
        for (; *t >= '0' && *t <= '9' && v < 0xffffffffu; ++t)
            v = v * 10 + static_cast<unsigned>(*t - '0');
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(v, 0xffffffffu));
    }
    // The value of the line if it is this one, or null.
    const char* is(const char* name) const noexcept {
        const char* t = line_;
        for (; *name; ++name, ++t)
            if (lower(*t) != *name) return nullptr;
        if (*t++ != ':') return nullptr;
        while (*t == ' ' || *t == '\t')
            ++t;
        return t;
    }
    static bool has(const char* text, const char* word) noexcept {
        for (; *text; ++text) {
            const char *a = text, *b = word;
            while (*b && lower(*a) == *b)
                ++a, ++b;
            if (!*b) return true;
        }
        return false;
    }
    void line() noexcept {
        switch (at_) {
            case At::head:
                if (!status_) {
                    // "HTTP/1.1 200 OK"
                    if (std::strncmp(line_, "HTTP/1.", 7) != 0 || line_[8] != ' ')
                        at_ = At::bad;
                    else
                        status_ = number(line_ + 9);
                    last_ = line_[7] == '0';
                    if (status_ < 100 || status_ > 599) at_ = At::bad;
                } else if (size_) {
                    if (const char* v = is("content-length")) {
                        length_ = left_ = number(v);
                        known_ = true;
                    } else if (const char* t = is("transfer-encoding")) {
                        chunked_ = has(t, "chunked");
                    } else if (const char* c = is("connection")) {
                        last_ = has(c, "close") || (last_ && !has(c, "keep-alive"));
                    } else if (const char* w = is("retry-after")) {
                        wait_ = number(w);
                    }
                } else {
                    head_done();
                }
                break;
            case At::chunk: {
                std::uint32_t v = 0;
                const char* t = line_;
                for (;; ++t) {
                    const char c = lower(*t);
                    const int d = c >= '0' && c <= '9'   ? c - '0'
                                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                         : -1;
                    if (d < 0 || v >> 27) break;
                    v = v << 4 | static_cast<unsigned>(d);
                }
                if (t == line_ || (*t && *t != ';' && *t != ' ')) {
                    at_ = At::bad;
                } else {
                    left_ = v;
                    at_ = v ? At::length : At::trailer;
                }
                break;
            }
            case At::chunk_end:
                at_ = size_ ? At::bad : At::chunk;
                break;
            case At::trailer:
                if (!size_) at_ = At::whole;
                break;
            default:
                at_ = At::bad;
        }
    }
    void head_done() noexcept {
        if (status_ < 200) {  // "continue": the real one follows
            begin();
            return;
        }
        const bool none = status_ == 204 || status_ == 304;
        if (chunked_ && !none) {
            length_ = left_ = 0;
            at_ = At::chunk;
        } else if (none || (known_ && !left_)) {
            left_ = 0;
            at_ = At::whole;
        } else if (known_) {
            at_ = At::length;
        } else {
            at_ = At::bad;  // ends with the connection: never told from a break
        }
    }

    At at_{At::head};
    bool known_{}, chunked_{}, last_{};
    unsigned status_{}, wait_{};
    std::uint32_t length_{}, left_{};
    std::size_t size_{};
    char line_[200]{};
};

}  // namespace meshable::map
