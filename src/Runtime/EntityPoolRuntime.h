#pragma once
#include "EntityPoolBuildPolicy.h"
#include "CheckedEntityPools.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
#include "DevelopmentEntityPools3889.h"
#include "WindowsWaitEntityPools3889.h"
#endif
namespace scripthookv_ce::runtime {
// No SDK activation API. Production requires the explicit build flag and real owner admission.
checked_pools::State EntityPoolProductionState() noexcept;
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
// Internal owner-thread bindings, never SDK activation exports.
development_pools3889::Backend *DevelopmentEntityPools() noexcept;
bool ConfigureWindowsDevelopmentPools(const game::GameBuildContext *, development_pools3889::WaitOperations) noexcept;
void DisableWindowsDevelopmentPools() noexcept;
#endif
} // namespace scripthookv_ce::runtime
