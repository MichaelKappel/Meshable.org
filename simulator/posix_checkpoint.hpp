#pragma once
#include "storage/sealed_workspace.hpp"
#include <sys/types.h>
#include <limits.h>
namespace meshable::simulator::sealed_workspace {
using namespace meshable::pager_storage::sealed_workspace;
// Host research only. The caller supplies an independently controlled private
// directory on a reviewed filesystem, never on the removable-media domain.
// Cooperating processes take an exclusive lifetime lock. This is not a secure
// element, nor protection against rollback of the host directory itself.
class PosixCheckpoint final : public CheckpointOwner {
public:
    explicit PosixCheckpoint(const char* directory, const VaultId&) noexcept;
    ~PosixCheckpoint() override;
    PosixCheckpoint(const PosixCheckpoint&) = delete;
    PosixCheckpoint& operator=(const PosixCheckpoint&) = delete;
    bool ready() const noexcept;
    // Explicit host-fixture provisioning only, never called by the journal.
    bool provision_empty() noexcept;
    bool read(const VaultId&, Checkpoint&) noexcept override;
    bool advance(const VaultId&, const Checkpoint&, const Checkpoint&) noexcept override;

private:
    bool clean_stage() const noexcept;
    bool persist(const Checkpoint&, bool create) noexcept;
    bool current_directory() const noexcept;
    std::array<char, PATH_MAX> path_{};
    int directory_{-1};
    pid_t process_{};
    const VaultId vault_;
    mutable bool fault_{true};
    bool established_{};
};
}  // namespace meshable::simulator::sealed_workspace
