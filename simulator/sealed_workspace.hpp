#pragma once
#include "storage/sealed_workspace.hpp"
namespace meshable::simulator::sealed_workspace {
using namespace meshable::pager_storage::sealed_workspace;
// Host-only OpenSSL provider; no production data or target linkage.
const Provider& openssl_provider() noexcept;
}  // namespace meshable::simulator::sealed_workspace
