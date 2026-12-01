#include "../Engine/GameBuildProfile3889.h"
#pragma once
#include "Registration3889.h"
#include <span>
#include <array>
namespace scripthookv_ce::runtime::threads3889 {
// Verified in 3889 dump: pool allocation at 0x16770D0, enumeration at 0xA5AB5C.
inline constexpr std::uintptr_t PoolRva = scripthookv_ce::game::legacy3889::Pool;
struct Thread {
    std::uintptr_t address{};
    std::uint32_t id{}, hash{}, state{};
};
struct Enumeration {
    std::size_t written{};
    bool malformed{};
    bool truncated{};
};
inline Enumeration Enumerate(const registration3889::Reader &reader, std::uintptr_t base,
                             std::span<Thread> output) noexcept {

    Enumeration result{};
    scripthookv_ce::game::legacy3889::ScriptPoolHeader pool{};
    if (!reader.read || !base || base > UINTPTR_MAX - PoolRva - sizeof pool ||
        !reader.read(reader.context, base + PoolRva, &pool, sizeof pool) || pool.count > pool.capacity ||
        pool.capacity > 4096 ||
        (pool.count && (!pool.values || pool.values > UINTPTR_MAX - pool.count * sizeof(void *)))) {
        result.malformed = true;
        return result;
    }
    // Snapshot only the bounded pointer array in one checked read. Every header,
    // vtable/state/id and truncation rule below is still checked on every walk.
    std::array<std::uintptr_t, 4096> addresses;
    if (pool.count &&
        !reader.read(reader.context, pool.values, addresses.data(), pool.count * sizeof(std::uintptr_t))) {
        result.malformed = true;
        return result;
    }
    for (unsigned index = 0; index < pool.count; ++index) {
        const auto address = addresses[index];
        if (address < 0x10000 || address > UINTPTR_MAX - 24) {
            result.malformed = true;
            return result;
        }
        scripthookv_ce::game::legacy3889::ScriptThreadHeader header{};
        if (!reader.read(reader.context, address, &header, sizeof header) ||
            (header.vtable != base + scripthookv_ce::game::legacy3889::DerivedVtable &&
             header.vtable != base + scripthookv_ce::game::legacy3889::BaseVtable) ||
            header.state > 3) {
            result.malformed = true;
            return result;
        }
        if (!header.id || header.state >= 2)
            continue;
        if (result.written == output.size()) {
            result.truncated = true;
            continue;
        }
        output[result.written++] = {address, header.id, header.hash, header.state};
    }
    return result;
}
// Selection returns a snapshot, not permission to impersonate or run the thread.
// Lifetime must be revalidated on the game's scheduler owner thread.
inline const Thread *FindByHash(std::span<const Thread> threads, std::uint32_t hash) noexcept {
    for (const auto &thread : threads)
        if (thread.hash == hash)
            return &thread;
    return nullptr;
}
} // namespace scripthookv_ce::runtime::threads3889
