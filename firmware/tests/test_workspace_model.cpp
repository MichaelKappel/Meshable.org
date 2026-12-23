// Independent host-only value model. No radio, hardware, or disk I/O.
#include "storage/sd_workspace.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::pager_app;
using namespace meshable::pager_storage;
static std::uint32_t rng{}, seed{};
static unsigned step{};
static std::uint32_t next() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
struct Entry {
    Network net;
    std::string peer, body;
};
struct History {
    HistoryKind kind;
    Entry entry;
};
static bool equal(const Entry& a, const Entry& b) {
    return a.net == b.net && a.peer == b.peer && a.body == b.body;
}
int main() {
    for (auto s : {1u, 0x31415926u, 0xdeadbeefu, 0xffffffffu}) {
        rng = seed = s;
        Workspace w;
        std::vector<Entry> contacts;
        std::vector<History> history;
        std::optional<Entry> draft;
        bool recording = false;
        std::uint32_t dropped = 0;
        auto check_values = [&](const Workspace& value, bool decoded) {
            CHECK(value.recording() == recording && value.history_size() == history.size() &&
                  value.contact_size() == contacts.size() &&
                  value.draft().has_value() == draft.has_value());
            CHECK(value.dropped() == (decoded ? 0 : dropped));
            for (std::size_t i = 0; i < contacts.size(); ++i) {
                const auto& c = *value.contact(i);
                CHECK(c.network == contacts[i].net && c.peer.view() == contacts[i].peer &&
                      c.label.view() == contacts[i].body);
            }
            for (std::size_t i = 0; i < history.size(); ++i) {
                const auto& h = *value.history(i);
                CHECK(h.kind == history[i].kind && h.network == history[i].entry.net &&
                      h.peer.view() == history[i].entry.peer &&
                      h.body.view() == history[i].entry.body);
            }
            CHECK(!value.history(history.size()) && !value.contact(contacts.size()));
            if (draft) {
                const auto& d = *value.draft();
                CHECK(d.network == draft->net && d.peer.view() == draft->peer &&
                      d.body.view() == draft->body);
            }
        };
        for (step = 0; step < 5000; ++step) {
            const auto op = next() % 23;
            const auto n = next() % 2 ? Network::meshtastic : Network::meshcore;
            Entry e{n, "p" + std::to_string(next() % 8), "v" + std::to_string(next() % 5)};
            const auto before = w.revision();
            bool changed = false;
            auto found = std::find_if(contacts.begin(), contacts.end(), [&](const Entry& c) {
                return c.net == e.net && c.peer == e.peer;
            });
            if (op < 5) {
                const bool allowed = found != contacts.end() || contacts.size() < contact_capacity;
                CHECK(w.put_contact(n, e.peer, e.body) == allowed);
                if (found != contacts.end()) {
                    changed = !equal(*found, e);
                    *found = e;
                } else if (allowed) {
                    contacts.push_back(e);
                    changed = true;
                }
            } else if (op < 8) {
                CHECK(w.remove_contact(n, e.peer) == (found != contacts.end()));
                if (found != contacts.end()) {
                    contacts.erase(found);
                    changed = true;
                }
            } else if (op < 10) {
                if (next() % 2) e.peer.clear();
                if (next() % 2) e.body.clear();
                CHECK(w.save_draft(n, e.peer, e.body));
                changed = !draft || !equal(*draft, e);
                draft = e;
            } else if (op == 10) {
                changed = draft.has_value();
                draft.reset();
                w.clear_draft();
            } else if (op < 15) {
                const auto k = op % 2 ? HistoryKind::received : HistoryKind::queued;
                const bool append = op == 14;
                const bool enabled = append || recording;
                const bool room = history.size() < history_capacity;
                CHECK((append ? w.append_history(k, n, e.peer, e.body)
                              : w.add_history(k, n, e.peer, e.body)) == (!enabled || room));
                if (enabled && room) {
                    history.push_back({k, e});
                    changed = true;
                } else if (enabled && !append)
                    ++dropped;
            } else if (op == 15) {
                changed = !history.empty();
                history.clear();
                dropped = 0;
                w.clear_history();
            } else if (op == 16) {
                const bool enabled = next() % 2;
                changed = enabled != recording;
                recording = enabled;
                w.set_recording(enabled);
            } else if (op == 17) {
                CHECK(!w.put_contact(n, e.peer, "\n") &&
                      !w.remove_contact(static_cast<Network>(99), e.peer) &&
                      !w.save_draft(n, e.peer, "\n"));
            } else if (op == 18) {
                const Workspace copy = w;
                w = copy;
                changed = true;
            } else if (op == 19) {
                w.reset();
                contacts.clear();
                history.clear();
                draft.reset();
                recording = false;
                dropped = 0;
                changed = true;
            } else {
                const auto index = next() % (history_capacity + 2);
                const bool exists = index < history.size();
                const auto prior_history = w.history_revision();
                const auto prior_contacts = w.contact_revision();
                const auto prior_draft = w.draft_revision();
                CHECK(w.remove_history(index) == exists);
                if (exists) {
                    history.erase(history.begin() + index);
                    changed = true;
                }
                CHECK(w.matches_history(prior_history) == !exists &&
                      w.matches_contacts(prior_contacts) && w.matches_draft(prior_draft));
            }
            CHECK(w.revision() >= before && w.matches_revision(before) == !changed);
            check_values(w, false);
            if (step % 32 == 0) {
                WorkspaceRecord bytes{}, roundtrip{};
                Workspace decoded;
                CHECK(encode_workspace(w, 1, bytes) && decode_workspace(bytes, decoded));
                check_values(decoded, true);
                CHECK(encode_workspace(decoded, 1, roundtrip) && bytes == roundtrip);
            }
        }
    }
    std::cout
        << "20000 deterministic workspace model steps with 628 canonical roundtrip checks passed\n";
    return meshable_test::summary("workspace_model");
}
