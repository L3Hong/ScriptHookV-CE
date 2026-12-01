#pragma once
#include <cstdint>
#include <limits>

namespace scripthookv_ce::runtime::pool {
// Blade 3889: worldGetAllPeds/Objects/Pickups, RVAs 71a0/71b0/71c0;
// vehicles (7190) use an indirect pool, pointer array and bitmap instead.
enum class Layout {
    Slots,
    Vehicles
};
inline bool Add(std::uintptr_t base, std::uintptr_t offset, std::uintptr_t &out) noexcept {
    if (!base || offset > (std::numeric_limits<std::uintptr_t>::max)() - base)
        return false;
    out = base + offset;
    return true;
}
template <class Read, class Reserve, class Create, class Write>
int Enumerate(std::uintptr_t address, Layout layout, int maximum, Read &&read, Reserve &&reserve, Create &&create,
              Write &&write) {
    if (maximum <= 0)
        return 0;
    std::uintptr_t storage{}, flags{}, field{};
    std::uint32_t capacity{}, stride{};
    const auto load = [&](std::uintptr_t offset, auto &value) {
        return Add(address, offset, field) && read(field, &value, sizeof value);
    };
    if (!load(0, storage) || !storage)
        return 0;
    if (layout == Layout::Vehicles) {
        if (!load(8, capacity) || !load(0x30, flags))
            return 0;
        stride = sizeof(std::uintptr_t);
    } else if (!load(8, flags) || !load(0x10, capacity) || !load(0x14, stride))
        return 0;
    if (!flags || !stride || !capacity || capacity >= 0x100000)
        return 0;
    int written{};
    // Output capacity is a count of live entities, not a bound on slot indices.
    for (std::uint32_t index = 0; index < capacity && written < maximum; ++index) {
        if (!reserve())
            break; // Blade retains 256 free script GUID entries.
        bool live{};
        std::uintptr_t location{}, entity{};
        if (layout == Layout::Vehicles) {
            std::uint32_t bits{};
            if (!Add(flags, (index / 32) * sizeof bits, location) || !read(location, &bits, sizeof bits))
                break;
            live = (bits & (1u << (index % 32))) != 0;
        } else {
            std::uint8_t flag{};
            if (!Add(flags, index, location) || !read(location, &flag, sizeof flag))
                break;
            live = (flag & 0x80u) == 0;
        }
        if (!live)
            continue;
        if (!Add(storage, static_cast<std::uintptr_t>(index) * stride, entity))
            break;
        if (layout == Layout::Vehicles && (!read(entity, &entity, sizeof entity) || !entity))
            continue;
        int handle{};
        if (!create(entity, handle) || !write(written, handle))
            break;
        ++written; // Zero is transported just as in the original enumeration.
    }
    return written;
}
} // namespace scripthookv_ce::runtime::pool
