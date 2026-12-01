#pragma once

#include <cstdint>
#include "scripthookv_ce/common.h"

namespace scripthookv_ce::engine {

// Read-only, best-effort startup diagnostics. Does not cache a game context or
// consume the resolver's one initialization attempt before Story Mode is ready.
void LogStartupSignatureAudit(std::uintptr_t base, const BuildInfo &build) noexcept;

} // namespace scripthookv_ce::engine
