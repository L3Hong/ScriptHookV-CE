#pragma once
#include <cstdint>
#include <cstddef>
namespace scripthookv_ce::runtime {
// Original DLL export RVA 0x6f50: six-bit block, eighteen-bit qword index.
// This routine performs no writes and owns neither the block nor its lifetime.
template <class Read> std::uintptr_t GlobalAddress(std::uintptr_t table, std::int32_t id, Read &&read) noexcept {
    const auto bits = static_cast<std::uint32_t>(id);
    const std::uintptr_t block = (bits >> 18) & 63, offset = (bits & 0x3ffff) * std::uintptr_t{8};
    if (!table || table > UINTPTR_MAX - block * 8)
        return 0;
    std::uintptr_t base{};
    if (!read(table + block * 8, &base, sizeof base) || !base || base > UINTPTR_MAX - offset)
        return 0;
    const auto address = base + offset;
    std::uint64_t probe{};
    if (address > UINTPTR_MAX - sizeof probe || !read(address, &probe, sizeof probe))
        return 0;
    return address;
}
} // namespace scripthookv_ce::runtime
