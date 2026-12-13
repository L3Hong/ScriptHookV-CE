#include "scripthookv_ce/pools.h"
#include "EntityPoolBuildPolicy.h"
#include "EnhancedEntityPools.h"
#include "scripthookv_ce/runtime.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
#include "EntityPoolRuntime.h"
#endif

namespace scripthookv_ce::runtime {

GamePools &GamePools::Instance() noexcept {
    static GamePools instance;
    return instance;
}

void GamePools::Reset() noexcept {}

int GamePools::GetAll(PoolKind kind, int *output, int outputCount) const noexcept {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
    if (game::enhanced1158::Matches(Build())) {
        switch (kind) {
        case PoolKind::Peds:
            return enhanced_pools::Enumerate(enhanced_pools::Kind::Peds, output, outputCount);
        case PoolKind::Vehicles:
            return enhanced_pools::Enumerate(enhanced_pools::Kind::Vehicles, output, outputCount);
        case PoolKind::Objects:
            return enhanced_pools::Enumerate(enhanced_pools::Kind::Objects, output, outputCount);
        case PoolKind::Pickups:
            return enhanced_pools::Enumerate(enhanced_pools::Kind::Pickups, output, outputCount);
        default:
            return 0;
        }
    }

    if (auto *backend = DevelopmentEntityPools()) {
        switch (kind) {
        case PoolKind::Vehicles:
            return backend->worldGetAllVehicles(output, outputCount);
        case PoolKind::Peds:
            return backend->worldGetAllPeds(output, outputCount);
        case PoolKind::Objects:
            return backend->worldGetAllObjects(output, outputCount);
        case PoolKind::Pickups:
            return backend->worldGetAllPickups(output, outputCount);
        default:
            return 0;
        }
    }
#else
    (void)kind;
    (void)output;
    (void)outputCount;
#endif
    return 0;
}

std::uintptr_t GamePools::GetEntityAddress(int handle) const noexcept {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
    if (game::enhanced1158::Matches(Build()))
        return enhanced_pools::Address(handle);

    if (auto *backend = DevelopmentEntityPools())
        return backend->getScriptHandleBaseAddress(handle);
#else
    (void)handle;
#endif
    return 0;
}

} // namespace scripthookv_ce::runtime
