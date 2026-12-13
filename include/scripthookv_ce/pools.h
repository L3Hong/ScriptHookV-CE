#pragma once
#include "common.h"
#include <cstdint>

namespace scripthookv_ce::runtime {

enum class PoolKind : std::uint8_t {
    Peds,
    Vehicles,
    Objects,
    Pickups,
    Buildings,
    AnimatedBuildings,
    InteriorInstances,
    InteriorProxies,
    Projectiles
};

class GamePools final {
  public:
    static GamePools &Instance() noexcept;

    void Reset() noexcept;
    int GetAll(PoolKind kind, int *output, int outputCount) const noexcept;
    std::uintptr_t GetEntityAddress(int handle) const noexcept;
};

} // namespace scripthookv_ce::runtime
