// The NVS contacts store (v0.1.241) against the NVS stub: bring-up and the
// standard recovery, the contacts record, the key secret and the named blobs,
// and every way a read can come back (empty, corrupt, wrong length, error).
#include "check.hpp"
#include "../native-idf/main/idf_contact_store.hpp"

using namespace meshable;
using native_bt::IdfContactStore;
using contacts::StoreRead;
namespace nvs = sdk_nvs_stub;

namespace {
void reset() {
    for (auto* b : nvs::all())
        *b = nvs::Default{};
    nvs::init_result = ESP_OK;
    nvs::erases = 0;
}
contacts::Saved sample() {
    contacts::Saved s{};
    s.has_identity = true;
    for (std::size_t i = 0; i < s.id.size(); ++i)
        s.id[i] = static_cast<std::uint8_t>(i + 1);
    s.name.assign("Owner");
    s.setup_done = true;
    contacts::Card c{};
    c.id = s.id;
    c.id[0] = 0x77;
    c.name.assign("Friend");
    contacts::Address a{};
    a.bytes[0] = 9;
    s.book.put(a, c);
    return s;
}
}  // namespace

int main() {
    {
        // Not opened: nothing reads or writes.
        reset();
        IdfContactStore store;
        contacts::Saved s{};
        std::array<std::uint8_t, 32> key{};
        std::uint8_t buf[8];
        std::size_t n = sizeof buf;
        CHECK(!store.ready() && store.load(s) == StoreRead::error && !store.save(sample()));
        CHECK(!store.load_secret(key) && !store.save_secret(key));
        CHECK(!store.load_blob("corepeers", buf, n) && !store.save_blob("corepeers", buf, 1));
    }
    {
        // A fresh partition: empty, then the record round-trips through a commit.
        reset();
        IdfContactStore store;
        CHECK(store.open() && store.ready() && store.open());
        contacts::Saved s{};
        CHECK(store.load(s) == StoreRead::empty);  // namespace not created yet
        CHECK(store.save(sample()) && nvs::contacts.present && nvs::contacts.commits == 1);
        CHECK(store.load(s) == StoreRead::ok && s.name == sample().name && s.book.size() == 1);
        // The secret and blobs live beside the record, never inside it.
        std::array<std::uint8_t, 32> key{}, back{};
        for (std::size_t i = 0; i < key.size(); ++i)
            key[i] = static_cast<std::uint8_t>(0xA0 + i);
        CHECK(!store.load_secret(back));
        CHECK(store.save_secret(key) && store.load_secret(back) && back == key);
        CHECK(nvs::meshkey.length == 32 && nvs::contacts.length != 32);
        const std::uint8_t blob[5] = {1, 2, 3, 4, 5};
        std::uint8_t out[16]{};
        std::size_t n = sizeof out;
        CHECK(!store.load_blob("corechans", out, n));
        CHECK(store.save_blob("corechans", blob, sizeof blob));
        n = sizeof out;
        CHECK(store.load_blob("corechans", out, n) && n == 5 && out[4] == 5);
        n = 2;  // too small for what is stored
        CHECK(!store.load_blob("corechans", out, n));
        CHECK(!store.load_blob(nullptr, out, n) && !store.save_blob("corechans", nullptr, 1));
    }
    {
        // Damaged or odd records are corrupt, not errors: the app starts over
        // and keeps the device usable.
        reset();
        IdfContactStore store;
        CHECK(store.open() && store.save(sample()));
        contacts::Saved s{};
        nvs::contacts.bytes[0] ^= 0xFF;
        CHECK(store.load(s) == StoreRead::corrupt);
        nvs::contacts.length = contacts::saved_max + 1;  // larger than the buffer
        CHECK(store.load(s) == StoreRead::corrupt);
        // A short secret is no secret.
        nvs::meshkey.present = true;
        nvs::meshkey.length = 16;
        std::array<std::uint8_t, 32> key{};
        CHECK(!store.load_secret(key));
    }
    {
        // Write failures report false; an open failure on read is an error.
        reset();
        IdfContactStore store;
        CHECK(store.open() && store.save(sample()));
        nvs::contacts.commit_fail = true;
        std::array<std::uint8_t, 32> key{};
        const std::uint8_t one[1] = {1};
        CHECK(!store.save(sample()) && !store.save_secret(key) &&
              !store.save_blob("corepeers", one, 1));
        nvs::contacts.commit_fail = false;
        nvs::contacts.open_fail = true;
        contacts::Saved s{};
        CHECK(store.load(s) == StoreRead::error && !store.save(sample()) &&
              !store.load_secret(key));
        nvs::contacts.open_fail = false;
        CHECK(store.load(s) == StoreRead::ok);
        // An unknown key name is refused by NVS: an error, not empty.
        std::uint8_t out[4];
        std::size_t n = sizeof out;
        CHECK(!store.load_blob("nosuchkey", out, n) && !store.save_blob("nosuchkey", one, 1));
    }
    {
        // Standard ESP-IDF recovery: full or newer-format partitions are erased
        // and initialized again; any other init error leaves the store closed.
        for (const esp_err_t e : {ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND}) {
            reset();
            nvs::init_result = e;
            IdfContactStore store;
            CHECK(store.open() && nvs::erases == 1);
        }
        reset();
        nvs::init_result = ESP_ERR_INVALID_STATE;
        IdfContactStore store;
        CHECK(!store.open() && nvs::erases == 0 && !store.ready());
        contacts::Saved s{};
        CHECK(store.load(s) == StoreRead::error);
    }
    return meshable_test::summary("idf_contact_store");
}
