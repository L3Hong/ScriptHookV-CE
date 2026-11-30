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

struct PoolStats {
    std::uint32_t used{};
    std::uint32_t capacity{};
    bool resolved{};
};

class GamePools final {
    struct Binding {
        std::uintptr_t pointerAddress{};
        std::uintptr_t directAddress{};
    };

public:
    static GamePools& Instance() noexcept;

    // Installs the build-specific bindings after all signature validators pass.
    void Bind(
        std::uintptr_t pedPoolPointer,
        std::uintptr_t vehiclePoolPointer,
        std::uintptr_t objectPoolPointer,
        std::uintptr_t pickupPoolPointer,
        std::uintptr_t buildingPoolPointer,
        std::uintptr_t animatedBuildingPoolPointer,
        std::uintptr_t interiorInstancePoolPointer,
        std::uintptr_t interiorProxyPoolPointer,
        std::uintptr_t projectilePoolPointer,
        std::uintptr_t projectileCountPointer,
        std::uintptr_t scriptGuidPoolPointer,
        std::uintptr_t createGuidFunction,
        std::uintptr_t scriptEntityFunction) noexcept;

    void Reset() noexcept;
    bool Ready() const noexcept;

    int GetAll(PoolKind kind, int* output, int outputCount) const noexcept;
    PoolStats Stats(PoolKind kind) const noexcept;

    std::uintptr_t GetEntityAddress(int handle) const noexcept;

private:
    Binding const& SelectBinding(PoolKind kind) const noexcept;
    Binding m_peds{};
    Binding m_vehicles{};
    Binding m_objects{};
    Binding m_pickups{};
    Binding m_buildings{};
    Binding m_animatedBuildings{};
    Binding m_interiorInstances{};
    Binding m_interiorProxies{};
    Binding m_projectiles{};
    std::uintptr_t m_projectileCount{};
    std::uintptr_t m_scriptGuidPool{};
    std::uintptr_t m_createGuid{};
    std::uintptr_t m_scriptEntity{};
    bool m_ready{};
};

} // namespace scripthookv_ce::runtime
