#pragma once
#include "Enhanced1158NativeResolver.h"
#include "../Engine/Enhanced1158RuntimeProfile.h"
#include "StoryState.h"
#include <array>
#include <algorithm>
#include <cstring>

namespace scripthookv_ce::runtime::enhanced1158 {
using Reader = Enhanced1158NativeResolver::Reader;
namespace profile = game::enhanced1158;
template <class T> bool Read(const Reader &reader, std::uintptr_t address, T &out) noexcept {
    return reader.read && address >= 0x10000 && address <= UINTPTR_MAX - sizeof(T) &&
           reader.read(reader.context, address, &out, sizeof out);
}
struct Pool {
    std::uintptr_t data{};
    std::uint16_t count{}, capacity{};
};
struct Thread {
    std::uintptr_t address{};
    std::uint32_t id{}, hash{};
    std::uintptr_t poolSlot{};
    Pool pool{};
};
inline bool Identity(const Reader &reader, std::uintptr_t thread, std::uint32_t &id, std::uint32_t &hash) noexcept {
    std::array<std::uint32_t, 3> fields{}; // +8 id, +c context padding, +10 program hash
    if (!Read(reader, thread + 8, fields)) return false;
    id = fields[0]; hash = fields[2]; return true;
}
inline bool Persistent(const Reader &reader, std::uintptr_t base, Thread &out) noexcept {
    Pool pool{}, after{};
    if (!Read(reader, base + profile::ScriptPool, pool) || !pool.count || pool.count > pool.capacity ||
        pool.capacity > 4096 || pool.data < 0x10000 || pool.data % 8 || pool.data > UINTPTR_MAX - pool.count * 8ull)
        return false;
    std::array<std::uintptr_t, 4096> members{}, finalMembers{};
    const auto bytes = std::size_t(pool.count) * sizeof(std::uintptr_t);
    if (!reader.read || !reader.read(reader.context, pool.data, members.data(), bytes)) return false;
    Thread selected{};
    for (unsigned i = 0; i < pool.count; ++i) {
        const auto thread = members[i];
        std::uint32_t id{}, hash{};
        if (thread < 0x10000 || thread % 8 || thread > UINTPTR_MAX - 0x198 || !Identity(reader, thread, id, hash))
            return false;
        if (id && hash == profile::PersistentHash) {
            if (selected.address)
                return false;
            selected = {thread, id, hash, pool.data + i * 8, pool};
        }
    }
    if (!selected.address || !Read(reader, base + profile::ScriptPool, after) || pool.data != after.data ||
        pool.count != after.count || pool.capacity != after.capacity ||
        !reader.read(reader.context, pool.data, finalMembers.data(), bytes) ||
        !std::equal(members.begin(), members.begin() + pool.count, finalMembers.begin()))
        return false;
    out = selected;
    return true;
}
// Reproduce the wrapper's bounded bucket/chain lookup without calling into GTA
// or taking its lock on a worker. Double reads detect mutation; every use is fresh.
inline std::uintptr_t Program(const Reader &reader, std::uintptr_t base) noexcept {
    std::array<std::uint8_t, 0xd8> chains{}, after{};
    const auto table = base + profile::ProgramTable;
    if (!Read(reader, table, chains))
        return 0;
    auto index = chains[1 + (profile::PersistentHash & 31)];
    std::array<bool, 256> visited{};
    std::uintptr_t found{};
    while (index) {
        if (index >= 176 || visited[index])
            return 0;
        visited[index] = true;
        std::uintptr_t program{};
        std::uint32_t hash{};
        if (!Read(reader, table + 0xd8 + index * 8, program) || program < 0x10000 || program % 8 ||
            program > UINTPTR_MAX - 0x80 || !Read(reader, program + 0x58, hash))
            return 0;
        if (hash == profile::PersistentHash) {
            found = program;
            break;
        }
        index = chains[0x21 + index];
    }
    if (!found || !Read(reader, table, after) || chains != after)
        return 0;
    return found;
}
// WAIT-scoped lookup witness, not a borrowed-program lifetime assumption. The
// Enhanced table's independently established 0xd8 chain bytes + 176 pointers
// are copied in two bounded reads. Warm use compares CURRENT table bytes and
// CURRENT prefix hashes. A table change discards the witness and requires the
// original bounded lookup plus a new capture of the SAME owner program.
// Replacement, a new earlier hash match or an unreadable node cannot inherit it.
class ProgramBinding {
    struct Table {
        std::array<std::uint8_t, 0xd8> chains{};
        std::array<std::uintptr_t, 176> programs{};
        bool operator==(const Table &) const = default;
    } table_{};
    static_assert(offsetof(Table, programs) == 0xd8);
    struct Node { std::uintptr_t address{}; std::uint32_t hash{}; };
    std::array<Node, 176> nodes_{};
    unsigned count_{};
    std::uintptr_t base_{}, program_{};
  public:
    bool Capture(const Reader &reader, std::uintptr_t base, std::uintptr_t expected) noexcept {
        *this = {};
        Table table{}, after{};
        if (!expected || !Read(reader, base + profile::ProgramTable, table))
            return false;
        auto index = table.chains[1 + (profile::PersistentHash & 31)];
        std::array<bool, 176> visited{};
        unsigned count{};
        while (index) {
            if (index >= visited.size() || visited[index]) return false;
            visited[index] = true;
            const auto address = table.programs[index];
            std::uint32_t hash{};
            if (address < 0x10000 || address % 8 || address > UINTPTR_MAX - 0x80 || !Read(reader, address + 0x58, hash))
                return false;
            nodes_[count++] = {address, hash};
            if (hash == profile::PersistentHash) {
                if (address != expected || !Read(reader, base + profile::ProgramTable, after) || table != after)
                    return false;
                table_ = table; count_ = count; base_ = base; program_ = expected;
                return true;
            }
            index = table.chains[0x21 + index];
        }
        return false;
    }
    bool Current(const Reader &reader, std::uintptr_t base, std::uintptr_t expected) noexcept {
        Table before{}, after{};
        if (!count_ || base != base_ || expected != program_)
            return false;
        if (!Read(reader, base + profile::ProgramTable, before)) {
            *this = {};
            return false;
        }
        // Streaming can change another bucket or an unrelated program slot.
        // A stale witness is not an execution-context failure: discard it and
        // reproduce the original fresh bounded lookup, then capture a new proof.
        // The expected owner program must remain the lookup's exact result.
        if (before != table_) {
            *this = {};
            return Program(reader, base) == expected && Capture(reader, base, expected);
        }
        for (unsigned i = 0; i < count_; ++i) {
            std::uint32_t hash{};
            if (!Read(reader, nodes_[i].address + 0x58, hash) || hash != nodes_[i].hash) {
                *this = {};
                return false;
            }
        }
        if (!Read(reader, base + profile::ProgramTable, after) || after != before) {
            *this = {};
            return false;
        }
        return true;
    }
};
inline story::Result Flags(const Reader &reader, std::uintptr_t base) noexcept {
    story::Result result{};
    auto &s = result.snapshot;
    if (!base || base > UINTPTR_MAX - profile::ImageSize || !Read(reader, base + profile::Loading, s.gameState) ||
        !Read(reader, base + profile::NetworkProgress, s.networkInProgress) ||
        !Read(reader, base + profile::NetworkObject, s.networkObject))
        return result;
    if (s.gameState) {
        result.reason = story::Reason::Loading;
        return result;
    }
    if (s.networkInProgress > 1)
        return result;
    if (s.networkInProgress) {
        result.reason = story::Reason::NetworkActive;
        return result;
    }
    if (s.networkObject < 0x10000 || s.networkObject > UINTPTR_MAX - profile::SessionState - sizeof(s.sessionState) ||
        !Read(reader, s.networkObject + profile::SessionState, s.sessionState))
        return result;
    if (s.sessionState) {
        result.reason = story::Reason::NetworkActive;
        return result;
    }
    result.reason = story::Reason::Allowed;
    return result;
}
inline story::Result Once(const Reader &reader, std::uintptr_t base, Thread *selected = nullptr) noexcept {
    auto result = Flags(reader, base);
    if (!result.Allowed())
        return result;
    auto &s = result.snapshot;
    Thread thread{};
    if (!Persistent(reader, base, thread)) {
        result.reason = story::Reason::MissingPersistent;
        return result;
    }
    s.persistent = thread.address;
    s.persistentId = thread.id;
    if (selected) *selected = thread;
    result.reason = story::Reason::Allowed;
    return result;
}
inline story::Result Inspect(const Reader &reader, std::uintptr_t base, Thread *selected = nullptr) noexcept {
    if (selected) *selected = {};
    auto first = Once(reader, base);
    if (!first.Allowed())
        return first;
    Thread fresh{};
    auto second = Once(reader, base, &fresh);
    if (second.Allowed() && first.snapshot != second.snapshot)
        second.reason = story::Reason::Changing;
    if (selected && second.Allowed()) *selected = fresh;
    return second;
}
struct NativeArray {
    std::uintptr_t data{};
    std::uint32_t count{};
};
inline bool Natives(const Reader &reader, std::uintptr_t program, NativeArray &out) noexcept {
    std::array<unsigned char, 0x1c> fields{}; // count at +2c, pointer at +40
    if (!program || program > UINTPTR_MAX - 0x80 || !Read(reader, program + 0x2c, fields)) return false;
    std::memcpy(&out.count, fields.data(), 4);
    std::memcpy(&out.data, fields.data() + 0x14, 8);
    if (!out.count || out.count > 65536 || out.data < 0x10000 ||
        out.data % 8 || out.data > UINTPTR_MAX - out.count * 8ull)
        return false;
    return true;
}
// Called only inside DispatchBootstrap's validated WAIT extent. Pool membership
// was established by the full scan at that boundary; re-read that exact slot,
// pool descriptor and object identities before each native instead of rescanning.
inline bool Current(const Reader &reader, std::uintptr_t base, const Thread &thread, std::uintptr_t program,
                    std::uintptr_t slot, const NativeArray &expected, ProgramBinding *binding = nullptr) noexcept {
    Pool pool{};
    std::uintptr_t member{};
    std::uint32_t id{}, hash{};
    NativeArray array{};
    return thread.address && thread.poolSlot && Read(reader, base + profile::ScriptPool, pool) &&
           pool.data == thread.pool.data && pool.count == thread.pool.count && pool.capacity == thread.pool.capacity &&
           Read(reader, thread.poolSlot, member) && member == thread.address && Identity(reader, member, id, hash) &&
           id == thread.id && hash == profile::PersistentHash &&
           (binding ? binding->Current(reader, base, program) : Program(reader, base) == program) &&
           Natives(reader, program, array) && array.data == expected.data &&
           array.count == expected.count && slot >= array.data && (slot - array.data) % 8 == 0 &&
           (slot - array.data) / 8 < array.count;
}
inline std::uintptr_t UniqueSlot(const Reader &reader, std::uintptr_t program, std::uintptr_t handler) noexcept {
    NativeArray array{}, after{};
    if (!handler || !Natives(reader, program, array))
        return 0;
    std::uintptr_t selected{};
    for (std::uint32_t i = 0; i < array.count; ++i) {
        std::uintptr_t entry{};
        if (!Read(reader, array.data + i * 8, entry))
            return 0;
        if (entry == handler) {
            if (selected)
                return 0;
            selected = array.data + i * 8;
        }
    }
    return Natives(reader, program, after) && array.data == after.data && array.count == after.count ? selected : 0;
}
inline bool Alive(const Reader &reader, std::uintptr_t base, std::uintptr_t thread, std::uint32_t id,
                  std::uintptr_t program, std::uintptr_t slot) noexcept {
    Thread current{};
    NativeArray array{};
    return Persistent(reader, base, current) && current.address == thread && current.id == id && id &&
           Program(reader, base) == program && Natives(reader, program, array) && slot >= array.data &&
           (slot - array.data) % 8 == 0 && (slot - array.data) / 8 < array.count;
}
} // namespace scripthookv_ce::runtime::enhanced1158
