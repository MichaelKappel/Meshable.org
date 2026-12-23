#pragma once
// Linux host only; cooperative private directories. Unkeyed digest chain detects
// malformed records, not malicious editing, valid-prefix rollback or deletion.
#include "mounted_state.hpp"
#include "mt_pki_fixture.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <type_traits>
namespace meshable::simulator::pki {
template <MountedDirectory::IdentifierDomain Domain>
class IdentifierFile final
    : public std::conditional_t<Domain == MountedDirectory::IdentifierDomain::incoming, ReplayStore,
                                OutgoingIdStore> {
    static_assert(Domain == MountedDirectory::IdentifierDomain::incoming ||
                  Domain == MountedDirectory::IdentifierDomain::outgoing);
    static constexpr bool outgoing = Domain == MountedDirectory::IdentifierDomain::outgoing;
    static constexpr std::array<unsigned char, 8> magic_{
        {'M', 'P', 'K', 'I', outgoing ? 'T' : 'R', outgoing ? 'X' : 'P', '0', '1'}};
    static bool valid(const ReplayState& state) noexcept {
        return outgoing ? increasing_ids(state) : state.valid();
    }
    static constexpr std::size_t entry_size = 36,
                                 max_size = magic_.size() + replay_capacity * entry_size;
    using Bytes = std::array<unsigned char, max_size>;
    MountedDirectory& owner_;
    pager_storage::SessionAccess& session_;
    const std::uint64_t lease_;
    static bool regular(int fd, struct stat& st) noexcept {
        return ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
               st.st_size >= 0 && static_cast<std::uintmax_t>(st.st_size) <= max_size;
    }
    static bool digest(const Bytes& data, std::size_t prefix, unsigned char* out) noexcept {
        unsigned n = 0;
        return EVP_Digest(data.data(), prefix, out, &n, EVP_sha256(), nullptr) == 1 && n == 32;
    }
    static bool read_state(int fd, Bytes& data, ReplayState& out) noexcept {
        struct stat st {};
        if (!regular(fd, st)) return false;
        const auto n = static_cast<std::size_t>(st.st_size);
        if (n < magic_.size() || (n - magic_.size()) % entry_size ||
            ::pread(fd, data.data(), n, 0) != static_cast<ssize_t>(n) ||
            !std::equal(magic_.begin(), magic_.end(), data.begin()))
            return false;
        unsigned char extra{};
        if (::pread(fd, &extra, 1, static_cast<off_t>(n)) != 0) return false;
        ReplayState candidate{};
        for (std::size_t pos = magic_.size(); pos < n; pos += entry_size) {
            std::uint32_t id = 0;
            for (unsigned i = 0; i < 4; ++i)
                id |= std::uint32_t(data[pos + i]) << (8 * i);
            std::array<unsigned char, 32> hash{};
            if (!id ||
                std::find(candidate.ids.begin(), candidate.ids.begin() + candidate.count, id) !=
                    candidate.ids.begin() + candidate.count ||
                !digest(data, pos + 4, hash.data()) ||
                !std::equal(hash.begin(), hash.end(), data.begin() + pos + 4))
                return false;
            candidate.ids[candidate.count++] = id;
        }
        if (!valid(candidate)) return false;
        out = candidate;
        return true;
    }
    bool finish(bool ok, bool dispatched = false) noexcept {
        if (!ok && dispatched) session_.report_uncertain(lease_);
        const bool released = session_.release(lease_);
        return ok && released;
    }

public:
    IdentifierFile(MountedDirectory& owner, pager_storage::SessionAccess& session) noexcept
        : owner_(owner), session_(session), lease_(owner.identity().generation) {}
    IdentifierFile(const IdentifierFile&) = delete;
    IdentifierFile& operator=(const IdentifierFile&) = delete;
    StoreState load(ReplayState& out) noexcept override {
        if (!session_.acquire(lease_)) return StoreState::blocked;
        const int fd = owner_.open_replay(O_RDONLY, Domain);
        if (fd < 0) {
            const bool absent = errno == ENOENT && owner_.replay_missing(Domain);
            return finish(absent) ? StoreState::missing : StoreState::blocked;
        }
        ReplayState candidate{};
        Bytes bytes{};
        const bool valid = read_state(fd, bytes, candidate);
        const bool closed = ::close(fd) == 0;
        if (!finish(valid && closed)) return StoreState::blocked;
        out = candidate;
        return StoreState::ready;
    }
    bool initialize() noexcept override {
        if (!session_.acquire(lease_)) return false;
        if (!owner_.replay_missing(Domain)) return finish(false);
        const int fd = owner_.open_replay(O_RDWR | O_CREAT | O_EXCL, Domain);
        if (fd < 0) return finish(false);
        Bytes bytes{};
        ReplayState state{};
        const bool ok =
            ::write(fd, magic_.data(), magic_.size()) == static_cast<ssize_t>(magic_.size()) &&
            ::fsync(fd) == 0 && read_state(fd, bytes, state) && state.count == 0;
        const bool closed = ::close(fd) == 0;
        return finish(ok && closed && owner_.sync_directory(), true);
    }
    bool append(const ReplayState& expected, std::uint32_t id) noexcept override {
        if (!valid(expected) || !id || expected.count >= replay_capacity ||
            (outgoing && expected.count && id <= expected.ids[expected.count - 1]) ||
            std::find(expected.ids.begin(), expected.ids.begin() + expected.count, id) !=
                expected.ids.begin() + expected.count)
            return false;
        if (!session_.acquire(lease_)) return false;
        const int fd = owner_.open_replay(O_RDWR, Domain);
        if (fd < 0) return finish(false);
        Bytes bytes{};
        ReplayState actual{};
        bool dispatched = false, ok = false;
        if (read_state(fd, bytes, actual) && actual == expected && session_.valid(lease_)) {
            const auto pos = magic_.size() + actual.count * entry_size;
            for (unsigned i = 0; i < 4; ++i)
                bytes[pos + i] = static_cast<unsigned char>(id >> (8 * i));
            if (digest(bytes, pos + 4, bytes.data() + pos + 4)) {
                dispatched = true;
                if (::pwrite(fd, bytes.data() + pos, entry_size, static_cast<off_t>(pos)) ==
                        static_cast<ssize_t>(entry_size) &&
                    ::fsync(fd) == 0) {
                    Bytes readback{};
                    ReplayState verified{};
                    actual.ids[actual.count++] = id;
                    ok = read_state(fd, readback, verified) && actual == verified &&
                         bytes == readback;
                }
            }
        }
        const bool closed = ::close(fd) == 0;
        return finish(ok && closed, dispatched);
    }
};
using ReplayFile = IdentifierFile<MountedDirectory::IdentifierDomain::incoming>;
using OutgoingIdFile = IdentifierFile<MountedDirectory::IdentifierDomain::outgoing>;
}  // namespace meshable::simulator::pki
