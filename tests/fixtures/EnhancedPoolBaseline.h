// Frozen ed6c6cffbb61d2a401351bb9554e0a992a929a7f; namespace/include adjusted only for side-by-side tests.
#pragma once
#include "Engine/Enhanced1158PoolProfile.h"
#include <thread>
#include <array>
#include <cstring>
#include <vector>

namespace scripthookv_ce::runtime::enhanced_pools_baseline {
namespace profile = game::enhanced1158::pools;
using Kind = profile::Kind;
// A synchronous SDK call, not a lifetime lock. Returned addresses are borrowed
// under the game's handle ABI; no pointer or allocation proof survives a yield.
class Access {
  public:
    virtual ~Access() = default;
    virtual bool Current() noexcept = 0;
    virtual bool Code() noexcept = 0;
    virtual bool Read(std::uintptr_t, void *, std::size_t) noexcept = 0;
    virtual bool Heap(std::uintptr_t, std::size_t) noexcept = 0;
    virtual bool ImageCode(std::uintptr_t, std::size_t) noexcept = 0;
    virtual bool Writable(int *, std::size_t) noexcept = 0;
    virtual bool Write(int *, int) noexcept = 0;
    virtual bool Create(std::uintptr_t, int &) noexcept = 0;
    virtual void Fault() noexcept = 0;
};
class Backend final {
    Access &access_;
    const std::uintptr_t base_;
    const std::thread::id owner_ = std::this_thread::get_id();
    bool active_{}, faulted_{};
    static constexpr unsigned Limit = 1u << 20;
    struct Pool {
        std::uintptr_t address{}, storage{}, flags{};
        std::uint32_t capacity{}, stride{};
        bool vehicles{};
        profile::Header header{};
        bool operator==(const Pool &) const = default;
    };
    struct Entity {
        std::uintptr_t address{};
        std::uint8_t flag{};
        bool operator==(const Entity &) const = default;
    };
    template <class T> bool Read(std::uintptr_t address, T &out) noexcept {
        return address >= 0x10000 && address <= UINTPTR_MAX - sizeof(T) && access_.Read(address, &out, sizeof out);
    }
    static bool Span(std::uintptr_t address, std::size_t size) noexcept {
        return address >= 0x10000 && size && size <= UINTPTR_MAX - address;
    }
    static bool Overlap(std::uintptr_t a, std::size_t an, std::uintptr_t b, std::size_t bn) noexcept {
        return Span(a, an) && Span(b, bn) && a < b + bn && b < a + an;
    }
    bool Root(std::uintptr_t rva, profile::Encoding encoding, std::uintptr_t &out) noexcept {
        profile::EncodedRoot root{}, after{};
        if (!Read(base_ + rva, root) || !Read(base_ + rva, after) || root != after)
            return false;
        out = profile::Decode(root, encoding);
        return out && out % 8 == 0 && access_.Heap(out, 0x30);
    }
    bool Header(std::uintptr_t address, profile::Header &h) noexcept {
        if (!Read(address, h) || !h.capacity || h.capacity > Limit || h.stride < 8 || h.stride > 0x10000 ||
            h.stride % 8 || (h.used & 0x3fffffff) > h.capacity ||
            !access_.Heap(h.storage, std::size_t(h.capacity) * h.stride) || !access_.Heap(h.flags, h.capacity) ||
            Overlap(h.storage, std::size_t(h.capacity) * h.stride, h.flags, h.capacity))
            return false;
        const auto index = [&](int i) { return i == -1 || (i >= 0 && unsigned(i) < h.capacity); };
        return index(h.head) && index(h.tail);
    }
    bool Guid(std::uintptr_t &address, profile::Header &header) noexcept {
        return Root(profile::Guid, profile::Encoding::GuidOrPed, address) && Header(address, header) &&
               header.stride == 0x10;
    }
    bool Category(Kind kind, Pool &p) noexcept {
        if (kind == Kind::Vehicles) {
            std::uintptr_t outer{}, address{};
            if (!Read(base_ + profile::Vehicles, outer) || !Read(outer, address) || !access_.Heap(address, 0x40))
                return false;
            std::uint64_t capacity{};
            if (!Read(address + 8, p.storage) || !Read(address + 0x10, capacity) || !Read(address + 0x38, p.flags) ||
                !capacity || capacity > Limit || !access_.Heap(p.storage, std::size_t(capacity) * 8) ||
                !access_.Heap(p.flags, std::size_t((capacity + 31) / 32) * 4))
                return false;
            p.address = address;
            p.capacity = static_cast<std::uint32_t>(capacity);
            p.stride = 8;
            p.vehicles = true;
            return true;
        }
        const auto rva = kind == Kind::Peds      ? profile::Peds
                         : kind == Kind::Objects ? profile::Objects
                                                 : profile::Pickups;
        const auto encoding = kind == Kind::Peds      ? profile::Encoding::GuidOrPed
                              : kind == Kind::Objects ? profile::Encoding::Object
                                                      : profile::Encoding::Pickup;
        if (!Root(rva, encoding, p.address) || !Header(p.address, p.header))
            return false;
        p.storage = p.header.storage;
        p.flags = p.header.flags;
        p.capacity = p.header.capacity;
        p.stride = p.header.stride;
        return true;
    }
    bool At(const Pool &pool, unsigned index, Entity &out) noexcept {
        out = {};
        if (index >= pool.capacity)
            return false;
        if (pool.vehicles) {
            std::uint32_t word{};
            if (!Read(pool.flags + (index / 32) * 4, word))
                return false;
            if (!(word & (1u << (index % 32))))
                return true;
            if (!Read(pool.storage + index * 8, out.address))
                return false;
            if (!out.address) {
                out = {};
                return true;
            }
            out.flag = 1;
        } else {
            if (!Read(pool.flags + index, out.flag))
                return false;
            if (out.flag & 0x80) {
                out = {};
                return true;
            }
            out.address = pool.storage + std::size_t(index) * pool.stride;
        }
        return out.address >= 0x10000 && out.address % 8 == 0 && access_.Heap(out.address, 0x30);
    }
    bool Same(Kind kind, const Pool &pool, unsigned index, const Entity &entity) noexcept {
        Pool current{};
        Entity now{};
        return access_.Current() && Category(kind, current) && current == pool && At(current, index, now) &&
               now == entity;
    }
    enum class Component {
        Found,
        Absent,
        Unknown
    };
    Component Find(std::uintptr_t entity, std::uintptr_t &guid) noexcept {
        std::uint32_t type{};
        std::uintptr_t node{};
        if (!Read(base_ + profile::ComponentType, type) || !Read(entity + 0x10, node))
            return Component::Unknown;
        std::array<std::uintptr_t, 4096> visited{};
        unsigned count{};
        while (node) {
            if (count == visited.size())
                return Component::Unknown;
            for (unsigned i = 0; i < count; ++i)
                if (visited[i] == node)
                    return Component::Unknown;
            visited[count++] = node;
            struct Node {
                std::uintptr_t component, next;
            };
            Node entry{};
            std::uintptr_t vtable{};
            if (!access_.Heap(node, 16) || !Read(node, entry) || !Read(entry.component, vtable))
                return Component::Unknown;
            if (vtable == base_ + profile::GuidVtable) {
                guid = entry.component;
                return Component::Found;
            }
            std::uintptr_t getter{};
            std::array<unsigned char, 8> code{};
            std::uint32_t actual{};
            if (!Read(vtable + 0x18, getter) || !access_.ImageCode(getter, code.size()) || !Read(getter, code))
                return Component::Unknown;
            if (code[0] == 0xb8 && code[5] == 0xc3)
                std::memcpy(&actual, code.data() + 1, 4);
            else if (code[0] == 0x8b && code[1] == 0x05 && code[6] == 0xc3) {
                std::int32_t displacement{};
                std::memcpy(&displacement, code.data() + 2, 4);
                const auto target = static_cast<std::int64_t>(getter) + 6 + displacement;
                if (target < static_cast<std::int64_t>(base_) ||
                    static_cast<std::uint64_t>(target) - base_ >= game::enhanced1158::ImageSize ||
                    !Read(static_cast<std::uintptr_t>(target), actual))
                    return Component::Unknown;
            } else
                return Component::Unknown;
            // A different implementation with the same type is not a GUID
            // component whose layout this backend has established.
            if (actual == type)
                return Component::Unknown;
            node = entry.next;
        }
        return Component::Absent;
    }
    bool Existing(std::uintptr_t component, std::uintptr_t entity, const profile::Header &h, int &handle) noexcept {
        if (component < h.storage || (component - h.storage) % h.stride ||
            (component - h.storage) / h.stride >= h.capacity)
            return false;
        const auto index = static_cast<std::uint32_t>((component - h.storage) / h.stride);
        std::uint8_t flag{};
        std::uintptr_t vtable{}, owner{};
        if (!Read(h.flags + index, flag) || (flag & 0x80) || !Read(component, vtable) ||
            vtable != base_ + profile::GuidVtable || !Read(component + 8, owner) || owner != entity || index > 0x7fffff)
            return false;
        handle = static_cast<int>((index << 8) | flag);
        return true;
    }
    bool FreeChain(const profile::Header &h) noexcept {
        try {
            std::vector<std::uint8_t> flags(h.capacity);
            std::vector<unsigned char> storage(std::size_t(h.capacity) * h.stride);
            if (!access_.Read(h.flags, flags.data(), flags.size()) ||
                !access_.Read(h.storage, storage.data(), storage.size()))
                return false;
            const auto free = h.capacity - (h.used & 0x3fffffff);
            int index = h.head, last = -1;
            unsigned count{}, vacant{};
            while (index != -1) {
                if (index < 0 || unsigned(index) >= h.capacity || count >= free)
                    return false;
                const auto flag = flags[unsigned(index)];
                int next{};
                if (!(flag & 0x80))
                    return false;
                std::memcpy(&next, storage.data() + std::size_t(unsigned(index)) * h.stride, 4);
                last = index;
                index = next;
                ++count;
            }
            if (count != free || last != h.tail)
                return false;
            for (auto flag : flags)
                vacant += (flag & 0x80) != 0;
            return vacant == free;
        } catch (...) {
            return false;
        }
    }
    struct Call {
        Backend &backend;
        bool valid{};
        explicit Call(Backend &b) : backend(b) {
            if (b.active_ || b.faulted_ || std::this_thread::get_id() != b.owner_ || !b.access_.Current() ||
                !b.access_.Code())
                return;
            b.active_ = true;
            valid = true;
        }
        ~Call() {
            if (valid)
                backend.active_ = false;
        }
    };
    void Fault() noexcept {
        faulted_ = true;
        access_.Fault();
    }
    std::uintptr_t Lookup(int handle) noexcept {
        if (handle < 0)
            return 0;
        std::uintptr_t pool{}, entity{}, vtable{};
        profile::Header h{}, after{};
        std::uint8_t flag{}, flagAfter{};
        const auto index = static_cast<unsigned>(handle) >> 8;
        if (!Guid(pool, h) || index >= h.capacity || !Read(h.flags + index, flag) || (flag & 0x80) ||
            flag != static_cast<std::uint8_t>(handle))
            return 0;
        const auto component = h.storage + std::size_t(index) * h.stride;
        if (!Read(component, vtable) || vtable != base_ + profile::GuidVtable || !Read(component + 8, entity) ||
            !access_.Heap(entity, 0x30))
            return 0;
        std::uintptr_t root{}, again{};
        if (!Guid(root, after) || root != pool || h != after || !Read(h.flags + index, flagAfter) ||
            flagAfter != flag || !Read(component + 8, again) || again != entity || !access_.Current())
            return 0;
        return entity;
    }

  public:
    Backend(Access &access, std::uintptr_t base) : access_(access), base_(base) {}
    std::uintptr_t Address(int handle) noexcept {
        Call call(*this);
        const auto entity = call.valid ? Lookup(handle) : 0;
        if (!entity)
            return 0;
        for (auto kind : {Kind::Peds, Kind::Vehicles, Kind::Objects, Kind::Pickups}) {
            Pool pool{};
            if (!Category(kind, pool))
                return 0;
            if (!pool.vehicles) {
                if (entity < pool.storage || (entity - pool.storage) % pool.stride ||
                    (entity - pool.storage) / pool.stride >= pool.capacity)
                    continue;
                const auto index = static_cast<unsigned>((entity - pool.storage) / pool.stride);
                Entity member{};
                if (At(pool, index, member) && member.address == entity && Same(kind, pool, index, member) &&
                    Lookup(handle) == entity)
                    return entity;
            } else
                for (unsigned i = 0; i < pool.capacity; ++i) {
                    Entity member{};
                    if (!At(pool, i, member))
                        return 0;
                    if (member.address == entity && Same(kind, pool, i, member) && Lookup(handle) == entity)
                        return entity;
                }
        }
        return 0;
    }
    int Enumerate(Kind kind, int *output, int maximum) noexcept {
        Call call(*this);
        if (!call.valid || !output || maximum <= 0 || maximum > static_cast<int>(Limit) ||
            !access_.Writable(output, std::size_t(maximum) * 4))
            return 0;
        Pool pool{};
        if (!Category(kind, pool))
            return 0;
        const auto outputAddress = reinterpret_cast<std::uintptr_t>(output), outputSize = std::size_t(maximum) * 4;
        // Validate against every category, not just the enumerated source.
        for (auto k : {Kind::Peds, Kind::Vehicles, Kind::Objects, Kind::Pickups}) {
            Pool p{};
            if (!Category(k, p) || Overlap(outputAddress, outputSize, p.address, p.vehicles ? 0x40 : 0x30) ||
                Overlap(outputAddress, outputSize, p.storage, std::size_t(p.capacity) * p.stride) ||
                Overlap(outputAddress, outputSize, p.flags,
                        p.vehicles ? std::size_t((p.capacity + 31) / 32) * 4 : p.capacity))
                return 0;
        }
        std::uintptr_t guidAddress{};
        profile::Header initial{};
        if (!Guid(guidAddress, initial) || Overlap(outputAddress, outputSize, guidAddress, sizeof initial) ||
            Overlap(outputAddress, outputSize, initial.storage, std::size_t(initial.capacity) * initial.stride) ||
            Overlap(outputAddress, outputSize, initial.flags, initial.capacity) ||
            Overlap(outputAddress, outputSize, base_, game::enhanced1158::ImageSize))
            return 0;
        int written{};
        bool audited{};
        profile::Header expectedGuid{};
        for (unsigned i = 0; i < pool.capacity && written < maximum; ++i) {
            Entity entity{};
            if (!access_.Current() || !At(pool, i, entity))
                break;
            if (!entity.address)
                continue;
            std::uintptr_t root{}, component{};
            profile::Header guid{};
            if (!Guid(root, guid) || root != guidAddress || guid.storage != initial.storage ||
                guid.flags != initial.flags || guid.capacity != initial.capacity)
                break;
            const auto found = Find(entity.address, component);
            if (found == Component::Unknown)
                continue;
            int handle{};
            if (found == Component::Found) {
                if (!Existing(component, entity.address, guid, handle))
                    continue;
            } else {
                if (guid.capacity - (guid.used & 0x3fffffff) <= 256)
                    continue;
                if ((!audited || guid != expectedGuid) && !FreeChain(guid))
                    break;
                std::uintptr_t currentRoot{};
                profile::Header before{};
                int next{};
                std::uint8_t oldFlag{};
                if (guid.head < 0 || !Read(guid.storage + std::size_t(unsigned(guid.head)) * guid.stride, next) ||
                    !Read(guid.flags + unsigned(guid.head), oldFlag) || !Same(kind, pool, i, entity) ||
                    !access_.Code() || !Guid(currentRoot, before) || currentRoot != root || before != guid)
                    break;
                // This is the only mutating operation. A fault or uncertain
                // result stops admission; it is never retried.
                if (!access_.Create(entity.address, handle)) {
                    Fault();
                    break;
                }
                profile::Header after{};
                std::uintptr_t afterRoot{};
                auto predicted = guid;
                predicted.head = next;
                if (next == -1)
                    predicted.tail = -1;
                predicted.used = (guid.used & 0xc0000000u) | ((guid.used + 1) & 0x3fffffffu);
                const auto generation = static_cast<unsigned>((oldFlag + 1) & 0x7f);
                const auto expectedHandle = (unsigned(guid.head) << 8) | (generation ? generation : 1);
                if (!Guid(afterRoot, after) || afterRoot != root || after != predicted ||
                    static_cast<unsigned>(handle) != expectedHandle) {
                    Fault();
                    break;
                }
                // Only the independently attested single-pop allocator can
                // advance this call-local audit; unrelated metadata changes
                // force a new complete audit. Nothing is cached across yields.
                expectedGuid = after;
                audited = true;
            }
            if (!Same(kind, pool, i, entity) || Lookup(handle) != entity.address) {
                Fault();
                break;
            }
            if (!access_.Current() || !access_.Writable(output + written, 4) ||
                !access_.Write(output + written, handle))
                break;
            ++written;
        }
        return written;
    }
};
// Windows binding; callers are the unchanged SDK pool exports.
using Validator = bool (*)() noexcept;
bool Configure(std::uintptr_t, Validator) noexcept;
int Enumerate(Kind, int *, int) noexcept;
std::uintptr_t Address(int) noexcept;
} // namespace scripthookv_ce::runtime::enhanced_pools_baseline
