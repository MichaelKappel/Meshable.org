#pragma once
// An SD card and its slot for contacts tests: the identity store over the
// device's own, and what the card service does for it (idf_portable.hpp,
// tested on real files in test_identity_files.cpp): the newest whole copy is
// read when a card goes in, and what changed is written to the other one.
#include "meshable/contacts/identity_store.hpp"
#include <vector>

namespace sim {
using namespace meshable::contacts;

struct CardFiles {
    using Bytes = std::vector<std::uint8_t>;
    Bytes identity[2], chats[2];
    unsigned identity_writes{}, chat_writes{};
    static card_file::File newest(const card_file::Kind& kind, const Bytes (&copies)[2]) {
        card_file::File best{};
        for (const auto& b : copies) {
            const auto f = card_file::read(kind, b.data(), b.size());
            if (f.state == card_file::Check::ok &&
                (best.state != card_file::Check::ok || f.generation > best.generation))
                best = f;
        }
        return best;
    }
    card_file::File chat_file() const { return newest(chat_file::kind, chats); }
    // Whether a copy still has these words in it.
    bool holds(std::string_view words) const {
        for (const auto& b : chats)
            if (std::string_view(reinterpret_cast<const char*>(b.data()), b.size()).find(words) !=
                std::string_view::npos)
                return true;
        return false;
    }
};

// Made anew at every start of the device, like the store on it.
struct CardSlot {
    IdentityStore ids;
    CardFiles* card{};
    explicit CardSlot(Store& device, CardFiles* inside = nullptr) : ids(device) {
        if (inside) insert(*inside);
    }
    void insert(CardFiles& c) {
        card = &c;
        in_ = CardFiles::newest(identity_file::kind, c.identity);
        chats_ = c.chats[c.chat_file().generation & 1u];  // the service's own buffer
        const bool any = !c.identity[0].empty() || !c.identity[1].empty();
        ids.card_in(in_.payload ? IdentityStore::CardRead::ok
                    : any       ? IdentityStore::CardRead::unreadable
                                : IdentityStore::CardRead::empty,
                    in_.payload, in_.length, in_.generation, true,
                    card_file::read(chat_file::kind, chats_.data(), chats_.size()));
    }
    void remove() {
        card = nullptr;
        ids.card_out();
    }
    void step() {
        if (!card) return;
        std::size_t n = 0;
        std::uint32_t serial = 0, generation = 0;
        CardFiles::Bytes out(identity_file::file_max);
        if (ids.take_write(out.data(), out.size(), n, serial, generation)) {
            out.resize(n);
            card->identity[generation & 1u] = out;
            ++card->identity_writes;
            ids.written(serial, generation, true);
        }
        out.assign(chat_file::file_max, 0);
        if (ids.take_chats(out.data(), out.size(), n, serial, generation)) {
            out.resize(n);
            card->chats[generation & 1u] = out;
            ++card->chat_writes;
            ids.chats_written(serial, generation, true);
        }
    }

private:
    card_file::File in_{};
    CardFiles::Bytes chats_{};
};

}  // namespace sim
