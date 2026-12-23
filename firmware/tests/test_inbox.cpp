#include "dualmesh/inbox.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
int main() {
    Inbox inbox;
    IncomingMessage message{};
    CHECK(!inbox.pop(message));
    CHECK(inbox.receive(static_cast<Network>(9), "a", "b") == Error::invalid);
    CHECK(inbox.receive(Network::meshcore, "", "b") == Error::invalid);
    CHECK(inbox.receive(Network::meshcore, "a", std::string(161, 'x')) == Error::invalid);
    CHECK(inbox.receive(Network::meshcore, "a", std::string("a\0b", 3)) == Error::invalid);
    CHECK(inbox.receive(Network::meshtastic, "sender", "first") == Error::none);
    for (std::size_t i = 1; i < inbox_capacity; ++i)
        CHECK(inbox.receive(Network::meshcore, "peer", std::to_string(i)) == Error::none);
    CHECK(inbox.pending() == inbox_capacity);
    CHECK(inbox.unread(Network::meshtastic) == 1 &&
          inbox.unread(Network::meshcore) == inbox_capacity - 1);
    CHECK(inbox.peek(message) && message.unread && inbox.set_unread(message.local_id, false));
    CHECK(inbox.unread(Network::meshtastic) == 0 && inbox.pending() == inbox_capacity);
    CHECK(inbox.peek(message) && !message.unread && inbox.set_unread(message.local_id, true));
    CHECK(!inbox.set_unread(0, false) && inbox.unread(Network::meshtastic) == 1);
    CHECK(inbox.receive(Network::meshcore, "peer", "overflow") == Error::full);
    CHECK(inbox.rejected() == 1);
    CHECK(inbox.receive(Network::meshcore, "", "invalid") == Error::invalid &&
          inbox.rejected() == 1);
    CHECK(inbox.pop(message) && message.network == Network::meshtastic &&
          message.text.view() == "first");
    CHECK(inbox.receive(Network::meshtastic, "peer", "wrap") == Error::none);
    for (std::size_t i = 1; i < inbox_capacity; ++i) {
        CHECK(inbox.pop(message));
        CHECK(message.network == Network::meshcore && message.sender.view() == "peer" &&
              message.text.view() == std::to_string(i));
    }
    CHECK(inbox.pop(message) && message.network == Network::meshtastic &&
          message.text.view() == "wrap");
    CHECK(!inbox.pop(message) && inbox.pending() == 0);
    // Remove a non-head entry in a wrapped ring without changing the other IDs.
    for (std::size_t i = 0; i < inbox_capacity; ++i)
        CHECK(inbox.receive(Network::meshcore, "p", std::to_string(i)) == Error::none);
    CHECK(inbox.pop(message) && message.text.view() == "0");
    CHECK(inbox.receive(Network::meshtastic, "p", "tail") == Error::none);
    IncomingMessage keep{}, target{};
    CHECK(inbox.at(0, keep) && inbox.at(5, target) && keep.local_id != target.local_id);
    CHECK(inbox.set_unread(target.local_id, false) &&
          inbox.unread(Network::meshcore) == inbox_capacity - 2);
    CHECK(inbox.remove(target.local_id, message) && message.text.view() == "6" && !message.unread);
    CHECK(!inbox.set_unread(target.local_id, true) &&
          inbox.unread(Network::meshcore) == inbox_capacity - 2);
    CHECK(!inbox.remove(target.local_id, message) && inbox.pending() == inbox_capacity - 1);
    CHECK(inbox.find(keep.local_id, message) && message.text.view() == "1");
    CHECK(!inbox.at(inbox.pending(), message) && !inbox.find(0, message));
    for (std::size_t i = 1; i < inbox_capacity; ++i) {
        if (i == 6) continue;
        CHECK(inbox.pop(message) && message.text.view() == std::to_string(i));
    }
    CHECK(inbox.pop(message) && message.text.view() == "tail" && inbox.pending() == 0);
    // Every physical ring head and every nonempty contiguous range of logical
    // IDs. Validate all first, preserve exact survivor order/flags and capacity.
    for (std::size_t head = 0; head < inbox_capacity; ++head)
        for (std::size_t first = 0; first < inbox_capacity; ++first)
            for (std::size_t last = first; last < inbox_capacity; ++last) {
                Inbox batch;
                IncomingMessage m{};
                for (std::size_t i = 0; i < head; ++i) {
                    CHECK(batch.receive(Network::meshcore, "p", "advance") == Error::none &&
                          batch.pop(m));
                }
                std::array<std::uint32_t, inbox_capacity> before{}, ids{};
                std::size_t n = 0;
                for (std::size_t i = 0; i < inbox_capacity; ++i) {
                    CHECK(batch.receive(i % 2 ? Network::meshtastic : Network::meshcore, "p",
                                        std::to_string(i)) == Error::none &&
                          batch.at(i, m));
                    before[i] = m.local_id;
                    if (i >= first && i <= last) {
                        ids[n++] = m.local_id;
                        CHECK(batch.set_unread(m.local_id, false));
                    }
                }
                CHECK(!batch.remove_read_batch(ids, 0) &&
                      !batch.remove_read_batch(ids, inbox_capacity + 1) &&
                      batch.pending() == inbox_capacity);
                auto bad = ids;
                bad[n - 1] = 0;
                CHECK(!batch.remove_read_batch(bad, n) && batch.pending() == inbox_capacity);
                if (n > 1) {
                    bad = ids;
                    bad[n - 1] = bad[0];
                    CHECK(!batch.remove_read_batch(bad, n) && batch.pending() == inbox_capacity);
                }
                CHECK(batch.set_unread(ids[n - 1], true) && !batch.remove_read_batch(ids, n) &&
                      batch.pending() == inbox_capacity);
                CHECK(batch.set_unread(ids[n - 1], false) && batch.remove_read_batch(ids, n) &&
                      batch.pending() == inbox_capacity - n);
                std::size_t pos = 0;
                for (std::size_t i = 0; i < inbox_capacity; ++i) {
                    if (i >= first && i <= last) {
                        CHECK(!batch.find(before[i], m));
                        continue;
                    }
                    CHECK(batch.at(pos++, m) && m.local_id == before[i] && m.unread &&
                          m.text.view() == std::to_string(i));
                }
                CHECK(!batch.remove_read_batch(ids, n) &&
                      batch.receive(Network::meshcore, "p", "new") == Error::none &&
                      batch.at(pos, m) && m.local_id > before.back() && m.unread);
            }
    // Noncontiguous removal and full-ring preservation of remaining read flags.
    {
        Inbox b;
        IncomingMessage m{};
        std::array<std::uint32_t, inbox_capacity> ids{};
        for (std::size_t i = 0; i < 5; ++i) {
            CHECK(b.receive(Network::meshcore, "p", std::to_string(i)) == Error::none &&
                  b.at(i, m));
            if (i % 2 == 0) CHECK(b.set_unread(m.local_id, false));
            if (i == 0) ids[0] = m.local_id;
            if (i == 4) ids[1] = m.local_id;
        }
        CHECK(b.remove_read_batch(ids, 2) && b.pending() == 3 && b.at(1, m) &&
              m.text.view() == "2" && !m.unread);
    }
    return meshable_test::summary("inbox");
}
