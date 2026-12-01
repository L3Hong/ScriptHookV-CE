#include "../Engine/GameBuildProfile3889.h"
#pragma once
#include <cstdint>
#include <cstddef>
namespace scripthookv_ce::runtime::registration3889 {
// Legacy 1.0.3889.0 only. The address is module-relative, never absolute.
inline constexpr std::uintptr_t TableRva = scripthookv_ce::game::legacy3889::RegistrationTable;
inline constexpr std::size_t NodeSize = scripthookv_ce::game::legacy3889::NodeSize;
using ReadFn = bool (*)(void *context, std::uintptr_t address, void *output, std::size_t bytes);
struct Reader {
    ReadFn read{};
    void *context{};
};
struct LookupResult {
    std::uintptr_t handler{};
    unsigned nodesVisited{};
    bool malformed{};
};
LookupResult Find(const Reader &reader, std::uintptr_t imageBase, std::uint64_t hash) noexcept;
LookupResult FindAtTable(const Reader &reader, std::uintptr_t table, std::uint64_t hash) noexcept;
} // namespace scripthookv_ce::runtime::registration3889
