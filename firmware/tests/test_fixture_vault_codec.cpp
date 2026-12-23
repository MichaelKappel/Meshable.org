#include "fixture_vault.hpp"
#include "vault_fixture_vector.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::simulator::vault;
int main() {
    static_assert(sizeof(vault_fixture_vector) == record_size);
    Record r{};
    std::copy_n(vault_fixture_vector, r.size(), r.begin());
    Decoded good{};
    CHECK(open(r, fixture_phrase, good) && good.generation == 7 && good.profile.mt == 123 &&
          good.profile.mc == 456 && good.id.front() == 1 && good.id.back() == 16);
    for (std::size_t i = 0; i < r.size(); ++i) {
        Record bad = r;
        bad[i] ^= 1;
        Decoded out = good;
        CHECK(!open(bad, fixture_phrase, out) && out.generation == good.generation &&
              out.profile == good.profile && out.id == good.id);
    }
    Decoded out = good;
    CHECK(!open(r, "", out) && !open(r, "WRONG PUBLIC FIXTURE", out) && out.id == good.id);
    Record output = r;
    CHECK(!seal({7, {123, 456}, {}}, fixture_phrase, output) && output == r);
    CHECK(!seal(good, "", output) && output == r);
    CHECK(!seal(good, std::string(65, 'p'), output) && output == r);
    VaultId a{}, b{};
    CHECK(new_id(a) && new_id(b) && a != b);
    std::cout << "Public cross-API vault vector, 140 one-bit region mutations and unchanged "
                 "failure outputs passed\n";
    return meshable_test::summary("fixture_vault_codec");
}
