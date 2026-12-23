#include "../boards/lilygo/tlora-pager-lr1121/storage/sd_initialize.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_storage;
int main() {
    InitializeOffer flow;
    for (auto kind : {MediaKind::absent, MediaKind::unknown, MediaKind::io_error,
                      MediaKind::supported, MediaKind::corrupt_state}) {
        flow.observe({kind, 1});
        CHECK(!flow.offered());
        CHECK(!flow.review());
        CHECK(!flow.confirm("ERASE SD", {kind, 1}, true, true));
    }
    for (auto kind : {MediaKind::unformatted, MediaKind::unsupported}) {
        MediaObservation m{kind, 42};
        flow.observe({kind, 0});
        CHECK(!flow.offered());
        flow.observe(m);
        CHECK(flow.offered());
        CHECK(!flow.confirm("ERASE SD", m, true, true));
        CHECK(flow.review());
        CHECK(!flow.confirm("yes", m, true, true));
        CHECK(!flow.armed());
        CHECK(flow.review());
        CHECK(!flow.confirm("ERASE SD", m, false, true));
        CHECK(flow.review());
        CHECK(!flow.confirm("ERASE SD", m, true, false));
        CHECK(flow.review());
        flow.cancel();
        CHECK(!flow.confirm("ERASE SD", m, true, true));
        CHECK(flow.review());
        CHECK(!flow.confirm("ERASE SD", {kind, 43}, true, true));
        flow.observe(m);
        CHECK(flow.review());
        flow.observe({MediaKind::absent, 0});
        flow.observe(m);
        CHECK(!flow.confirm("ERASE SD", m, true, true));
        CHECK(flow.review());
        CHECK(!flow.confirm("ERASE SD", {MediaKind::supported, 42}, true, true));
        flow.observe(m);
        CHECK(flow.review());
        CHECK(flow.confirm("ERASE SD", m, true, true) == 42);
        CHECK(!flow.confirm("ERASE SD", m, true, true));
    }
    return meshable_test::summary("sd_initialize");
}
