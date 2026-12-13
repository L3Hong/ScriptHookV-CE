#include "Registration3889.h"
#include <array>
#include <cstring>
namespace scripthookv_ce::runtime::registration3889 {
namespace {
std::uint32_t word(const unsigned char *p) noexcept {
    std::uint32_t v{};
    std::memcpy(&v, p, 4);
    return v;
}
std::uint64_t qword(const unsigned char *p) noexcept {
    std::uint64_t v{};
    std::memcpy(&v, p, 8);
    return v;
}
std::uint64_t decode(const unsigned char *bytes, std::uintptr_t field, std::size_t offset, unsigned size) noexcept {
    const auto key = word(bytes + offset + size) ^ static_cast<std::uint32_t>(field);
    std::uint64_t result{};
    for (unsigned i = 0; i < size; i += 4)
        result |= std::uint64_t(word(bytes + offset + i) ^ key) << (i * 8);
    return result;
}
} // namespace
LookupResult Find(const Reader &r, std::uintptr_t base, std::uint64_t hash) noexcept {
    if (!base || base > UINTPTR_MAX - TableRva)
        return {0, 0, true};
    return FindAtTable(r, base + TableRva, hash);
}
LookupResult FindAtTable(const Reader &r, std::uintptr_t table, std::uint64_t hash) noexcept {
    LookupResult result{};
    if (!r.read || !table || table > UINTPTR_MAX - 2048) {
        result.malformed = true;
        return result;
    }
    std::uintptr_t node{};
    if (!r.read(r.context, table + (hash & scripthookv_ce::game::legacy3889::NativeBucketMask) * 8, &node,
                sizeof node)) {
        result.malformed = true;
        return result;
    }
    // Bounded traversal, with no allocations, suitable for a native resolver callback.
    for (unsigned hop = 0; node && hop < 4096; ++hop) {
        if (node < 0x10000 || node > UINTPTR_MAX - NodeSize) {
            result.malformed = true;
            return result;
        }
        std::array<unsigned char, NodeSize> bytes{};
        if (!r.read(r.context, node, bytes.data(), bytes.size())) {
            result.malformed = true;
            return result;
        }
        ++result.nodesVisited;
        const auto count = decode(bytes.data(), node + scripthookv_ce::game::legacy3889::NodeCount,
                                  scripthookv_ce::game::legacy3889::NodeCount, 4);
        if (count > scripthookv_ce::game::legacy3889::NativeEntries) {
            result.malformed = true;
            return result;
        }
        for (unsigned i = 0; i < count; ++i) {
            const auto native = decode(
                bytes.data(),
                node + scripthookv_ce::game::legacy3889::NodeHashes +
                    i * scripthookv_ce::game::legacy3889::NodeHashStride,
                scripthookv_ce::game::legacy3889::NodeHashes + i * scripthookv_ce::game::legacy3889::NodeHashStride, 8);
            if (native == hash) {
                result.handler = static_cast<std::uintptr_t>(
                    qword(bytes.data() + scripthookv_ce::game::legacy3889::NodeHandlers + i * 8));
                if (!result.handler)
                    result.malformed = true;
                return result;
            }
        }
        const auto next = static_cast<std::uintptr_t>(decode(bytes.data(), node, 0, 8));
        if (next == node) {
            result.malformed = true;
            return result;
        }
        node = next;
    }
    if (node)
        result.malformed = true;
    return result;
}
} // namespace scripthookv_ce::runtime::registration3889
