#include "../Engine/GameBuildProfile3889.h"
#pragma once
#include "Registration3889.h"
#include <array>
#include <algorithm>
#include <cstring>
namespace scripthookv_ce::runtime::program3889 {
inline constexpr std::uintptr_t LookupRva = scripthookv_ce::game::legacy3889::ProgramLookup;
inline constexpr std::uintptr_t TableRva = scripthookv_ce::game::legacy3889::ProgramTable;
inline constexpr std::uint64_t WaitHash = 0x4EDE34FBADD967A6ull;
constexpr std::uint32_t Joaat(const char *name) noexcept {
    std::uint32_t hash{};
    for (; *name; ++name) {
        hash += static_cast<unsigned char>(*name);
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    hash += hash << 15;
    return hash;
}
inline constexpr auto MainPersistentHash = Joaat("main_persistent");
static_assert(MainPersistentHash == 0x5700179Cu);
// Requires full WAIT-entry validation, including the real locked GTA lookup.
// The interpreter retains its selected program until that dispatch returns.
// Re-read mutable identity/import fields on EVERY call; never cache them.
inline bool TurnBindingFields(const registration3889::Reader &reader, std::uintptr_t program,
                              std::uintptr_t slot) noexcept {
    using namespace scripthookv_ce::game::legacy3889;
    constexpr auto start = ProgramNativeCount, end = ProgramHash + 4;
    static_assert(ProgramNatives >= start && ProgramNatives + 8 <= end);
    std::array<unsigned char, end - start> fields{};
    if (!program || program > UINTPTR_MAX - end || !reader.read ||
        !reader.read(reader.context, program + start, fields.data(), fields.size()))
        return false;
    std::uint32_t count{}, hash{};
    std::uintptr_t array{};
    std::memcpy(&count, fields.data(), 4);
    std::memcpy(&array, fields.data() + ProgramNatives - start, 8);
    std::memcpy(&hash, fields.data() + ProgramHash - start, 4);
    return hash == MainPersistentHash && count && count <= 65536 && array && slot >= array && (slot - array) % 8 == 0 &&
           (slot - array) / 8 < count;
}
// Unrelated scripts never receive ASI execution permission. Read their identity
// first, so only main_persistent pays the full live Story gate.
enum class Candidate {
    Unavailable,
    Unrelated,
    Persistent
};
inline Candidate SelectPersistentCandidate(const registration3889::Reader &reader, std::uintptr_t thread,
                                           bool (*story)()) noexcept {
    if (!reader.read || !thread || thread > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ThreadHash - 4)
        return Candidate::Unavailable;
    std::uint32_t hash{};
    if (!reader.read(reader.context, thread + scripthookv_ce::game::legacy3889::ThreadHash, &hash, 4))
        return Candidate::Unavailable;
    if (hash != MainPersistentHash)
        return Candidate::Unrelated;
    return story && story() ? Candidate::Persistent : Candidate::Unavailable;
}
// Independent fields protect against stale/reused objects after lookup returns.
inline bool MatchesPersistentIdentity(const registration3889::Reader &reader, std::uintptr_t thread, std::uint32_t id,
                                      std::uintptr_t program) noexcept {
    if (!reader.read || !id || !thread || thread > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ThreadHash - 4 ||
        !program || program > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ProgramHash - 4)
        return false;
    std::uint32_t observedId{}, threadHash{}, programHash{};
    return reader.read(reader.context, thread + scripthookv_ce::game::legacy3889::ThreadId, &observedId, 4) &&
           observedId == id &&
           reader.read(reader.context, thread + scripthookv_ce::game::legacy3889::ThreadHash, &threadHash, 4) &&
           threadHash == MainPersistentHash &&
           reader.read(reader.context, program + scripthookv_ce::game::legacy3889::ProgramHash, &programHash, 4) &&
           programHash == MainPersistentHash;
}
// Read-only snapshot. Production uses the actual lookup function (which locks
// the table), only on the validated owner.
inline std::uintptr_t Find(const registration3889::Reader &reader, std::uintptr_t table, std::uint32_t hash) noexcept {
    if (!reader.read || !table || table > UINTPTR_MAX - scripthookv_ce::game::legacy3889::LookupExtent)
        return 0;
    std::uint8_t index{};
    if (!reader.read(reader.context, table + 1 + (hash & scripthookv_ce::game::legacy3889::ProgramBucketMask), &index,
                     1))
        return 0;
    bool visited[256]{};
    while (index) {
        if (visited[index])
            return 0;
        visited[index] = true;
        std::uintptr_t program{};
        std::uint32_t actual{};
        if (!reader.read(reader.context, table + scripthookv_ce::game::legacy3889::LookupEntries + index * 8, &program,
                         8) ||
            !program || program > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ProgramHash - 8 ||
            !reader.read(reader.context, program + scripthookv_ce::game::legacy3889::ProgramHash, &actual, 4))
            return 0;
        if (actual == hash)
            return program;
        if (!reader.read(reader.context, table + scripthookv_ce::game::legacy3889::LookupLinks + index, &index, 1))
            return 0;
    }
    return 0;
}
inline std::uintptr_t FindUniqueNativeSlot(const registration3889::Reader &reader, std::uintptr_t program,
                                           std::uintptr_t handler) noexcept {
    if (!reader.read || !handler || !program ||
        program > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ProgramHash - 8)
        return 0;
    std::uint32_t count{};
    std::uintptr_t array{};
    if (!reader.read(reader.context, program + scripthookv_ce::game::legacy3889::ProgramNativeCount, &count, 4) ||
        count == 0 || count > 65536 ||
        !reader.read(reader.context, program + scripthookv_ce::game::legacy3889::ProgramNatives, &array, 8) || !array ||
        (array & 7) || array > UINTPTR_MAX - count * 8ull)
        return 0;
    std::uintptr_t slot{};
    std::array<std::uintptr_t, 256> entries;
    for (unsigned offset = 0; offset < count; offset += static_cast<unsigned>(entries.size())) {
        const auto length = (std::min)(entries.size(), static_cast<std::size_t>(count - offset));
        if (!reader.read(reader.context, array + offset * 8ull, entries.data(), length * 8))
            return 0;
        for (unsigned i = 0; i < length; ++i)
            if (entries[i] == handler) {
                if (slot)
                    return 0;
                slot = array + (offset + i) * 8ull;
            }
    }
    return slot;
}
} // namespace scripthookv_ce::runtime::program3889
