#include "scripthookv_ce/pools.h"
#include "EntityPoolBuildPolicy.h"
#include <windows.h>
#include <algorithm>
#include "PoolEnumeration.h"
#include "NativeFaultBoundary.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
#include "EntityPoolRuntime.h"
#endif

namespace scripthookv_ce::runtime {

namespace {
#pragma pack(push, 1)
struct FwBasePoolView {
    std::uintptr_t storage;
    std::uintptr_t flags;
    std::uint32_t size;
    std::uint32_t itemSize;
    std::int32_t freeHead;
    std::int32_t freeTail;
    std::uint32_t packedUsed;
    std::uint32_t reserved;
};
#pragma pack(pop)

bool ReadPool(std::uintptr_t address, FwBasePoolView &out) noexcept {
    if (!address)
        return false;
    __try {
        out = *reinterpret_cast<const FwBasePoolView *>(address);
    } __except (NativeFaultFilter(GetExceptionCode())) {
        return false;
    }
    return out.storage != 0 && out.flags != 0 && out.size > 0 && out.size < 0x100000;
}

std::uintptr_t ResolvePointer(std::uintptr_t pointerAddress) noexcept {
    if (!pointerAddress)
        return 0;
    __try {
        return *reinterpret_cast<const std::uintptr_t *>(pointerAddress);
    } __except (NativeFaultFilter(GetExceptionCode())) {
        return 0;
    }
}
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
// Keep RAII outside GetEntityAddress's legacy SEH function (MSVC C2712).
std::uintptr_t MeasuredBackendLookup(int handle, bool &handled) noexcept {

    if (auto *backend = DevelopmentEntityPools()) {
        handled = true;
        const auto address = backend->getScriptHandleBaseAddress(handle);
        return address;
    }

    return 0;
}
#endif

} // namespace

GamePools &GamePools::Instance() noexcept {
    static GamePools instance;
    return instance;
}

void GamePools::Bind(std::uintptr_t pedPoolPointer, std::uintptr_t vehiclePoolPointer, std::uintptr_t objectPoolPointer,
                     std::uintptr_t pickupPoolPointer, std::uintptr_t buildingPoolPointer,
                     std::uintptr_t animatedBuildingPoolPointer, std::uintptr_t interiorInstancePoolPointer,
                     std::uintptr_t interiorProxyPoolPointer, std::uintptr_t projectilePoolPointer,
                     std::uintptr_t projectileCountPointer, std::uintptr_t scriptGuidPoolPointer,
                     std::uintptr_t createGuidFunction, std::uintptr_t scriptEntityFunction) noexcept {
    // The legacy model is retained solely for the original-DLL differential.
    // Never let address binding bypass the new lifetime/provenance requirements
    // in either production or development runtime DLLs.
    (void)pedPoolPointer;
    (void)vehiclePoolPointer;
    (void)objectPoolPointer;
    (void)pickupPoolPointer;
    (void)buildingPoolPointer;
    (void)animatedBuildingPoolPointer;
    (void)interiorInstancePoolPointer;
    (void)interiorProxyPoolPointer;
    (void)projectilePoolPointer;
    (void)projectileCountPointer;
    (void)scriptGuidPoolPointer;
    (void)createGuidFunction;
    (void)scriptEntityFunction;
    Reset();
    return;
}

void GamePools::Reset() noexcept {
    m_peds = {};
    m_vehicles = {};
    m_objects = {};
    m_pickups = {};
    m_buildings = {};
    m_animatedBuildings = {};
    m_interiorInstances = {};
    m_interiorProxies = {};
    m_projectiles = {};
    m_projectileCount = 0;
    m_scriptGuidPool = 0;
    m_createGuid = 0;
    m_scriptEntity = 0;
    m_ready = false;
}

bool GamePools::Ready() const noexcept {
    return m_ready;
}

GamePools::Binding const &GamePools::SelectBinding(PoolKind kind) const noexcept {
    switch (kind) {
    case PoolKind::Peds:
        return m_peds;
    case PoolKind::Vehicles:
        return m_vehicles;
    case PoolKind::Objects:
        return m_objects;
    case PoolKind::Pickups:
        return m_pickups;
    case PoolKind::Buildings:
        return m_buildings;
    case PoolKind::AnimatedBuildings:
        return m_animatedBuildings;
    case PoolKind::InteriorInstances:
        return m_interiorInstances;
    case PoolKind::InteriorProxies:
        return m_interiorProxies;
    case PoolKind::Projectiles:
        return m_projectiles;
    }
    return m_peds;
}

PoolStats GamePools::Stats(PoolKind kind) const noexcept {
    // No recovered vehicle occupancy counter or internal-category layout.
    if (!m_ready || (kind != PoolKind::Peds && kind != PoolKind::Objects && kind != PoolKind::Pickups))
        return {};
    const auto &binding = SelectBinding(kind);
    const auto poolAddress = ResolvePointer(binding.pointerAddress);
    FwBasePoolView pool{};
    if (!ReadPool(poolAddress, pool))
        return {};

    PoolStats result{};
    result.capacity = pool.size;
    result.used = pool.packedUsed & 0x3fffffffu;
    if (result.used > result.capacity)
        return {};
    result.resolved = true;
    return result;
}

int GamePools::GetAll(PoolKind kind, int *output, int outputCount) const noexcept {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)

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
#endif
    if (!output || outputCount <= 0 || !m_ready)
        return 0;
    // Only the four SDK categories have recovered layouts. Internal categories
    // remain unavailable rather than interpreting an unverified structure.
    if (kind != PoolKind::Peds && kind != PoolKind::Vehicles && kind != PoolKind::Objects && kind != PoolKind::Pickups)
        return 0;
    auto address = ResolvePointer(SelectBinding(kind).pointerAddress);
    const bool vehicles = kind == PoolKind::Vehicles;
    if (vehicles)
        address = ResolvePointer(address);
    const auto read = [](std::uintptr_t at, void *out, std::size_t size) {
        SIZE_T done{};
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(at), out, size, &done) && done == size;
    };
    const auto reserve = [&] {
        const auto guid = ResolvePointer(m_scriptGuidPool);
        std::uintptr_t at{};
        std::uint32_t capacity{}, used{};
        return pool::Add(guid, 0x10, at) && read(at, &capacity, sizeof capacity) && pool::Add(guid, 0x20, at) &&
               read(at, &used, sizeof used) && capacity > (used & 0x3fffffffu) && capacity - (used & 0x3fffffffu) > 256;
    };
    const auto create = [&](std::uintptr_t entity, int &result) {
        using Fn = int(__fastcall *)(std::uintptr_t);
        __try {
            result = reinterpret_cast<Fn>(m_createGuid)(entity);
            return true;
        } __except (NativeFaultFilter(GetExceptionCode())) {
            return false;
        }
    };
    const auto write = [&](int index, int handle) {
        __try {
            output[index] = handle;
            return true;
        } __except (NativeFaultFilter(GetExceptionCode())) {
            return false;
        }
    };
    return pool::Enumerate(address, vehicles ? pool::Layout::Vehicles : pool::Layout::Slots, outputCount, read, reserve,
                           create, write);
}

std::uintptr_t GamePools::GetEntityAddress(int handle) const noexcept {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND) && defined(SCRIPTHOOKV_CE_RUNTIME_DLL)
    // This function also contains the legacy differential's SEH block below;
    // do not introduce a C++ destructor here (MSVC C2712).
    bool handled{};
    const auto backendAddress = MeasuredBackendLookup(handle, handled);
    if (handled)
        return backendAddress;
#endif
    // Original 71d0 reads the GUID pool directly, not an arbitrary native bridge.
    // Negative indices fail closed instead of reading before the flag array.
    if (!m_ready || handle < 0)
        return 0;
    const auto address = ResolvePointer(m_scriptGuidPool);
    FwBasePoolView guid{};
    if (!ReadPool(address, guid) || !guid.itemSize)
        return 0;
    const auto index = static_cast<std::uint32_t>(handle) >> 8;
    if (index >= guid.size)
        return 0;
    std::uintptr_t flagAt{}, slot{}, entityAt{};
    if (!pool::Add(guid.flags, index, flagAt) ||
        !pool::Add(guid.storage, static_cast<std::uintptr_t>(index) * guid.itemSize, slot) ||
        !pool::Add(slot, 8, entityAt))
        return 0;
    __try {
        if ((*reinterpret_cast<const std::uint8_t *>(flagAt) & 0x80u) != 0)
            return 0;
        return *reinterpret_cast<const std::uintptr_t *>(entityAt);
    } __except (NativeFaultFilter(GetExceptionCode())) {
        return 0;
    }
}

} // namespace scripthookv_ce::runtime
