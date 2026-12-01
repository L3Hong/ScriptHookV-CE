#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>
#include "../Engine/GameBuildProfile3889Pools.h"

namespace scripthookv_ce::runtime::checked_pools {
namespace layout = scripthookv_ce::game::legacy3889::pools;
static_assert(sizeof(std::uintptr_t) == 8, "Checked GTA pools require the x64 ABI");
enum class Kind : unsigned {
    Peds,
    Vehicles,
    Objects,
    Pickups
};
enum class State {
    Disabled,
    ProfileRejected,
    ProfileVerified,
    BlockedLifetime,
    Ready,
    Invalidated,
    Stopped
};
enum class Result {
    Ok,
    Disabled,
    Profile,
    Owner,
    Context,
    Lifetime,
    Reentry,
    Metadata,
    MissingPool,
    Bounds,
    Generation,
    Provenance,
    Type,
    Changed,
    Reserve,
    Helper,
    Visitor,
    Vacant
};
struct Bindings {
    std::uintptr_t image{}, guid{}, vehicles{}, peds{}, objects{}, pickups{}, createGuid{}, guidVtable{};
    bool verified{};
};
// This is an internal identity, not an SDK handle ABI change. Serial numbers
// must come from an authoritative allocation-lifetime protocol, not from bytes,
// VirtualQuery, observation count, or the seven-bit game generation.
struct Identity {
    int handle{};
    std::uint64_t lifecycle{}, guidSerial{}, entitySerial{};
};
struct Lease {
    std::uint64_t token{}, lifecycle{};
};
enum class Region {
    ImageData,
    ImageCode,
    Heap
};
class Access {
  public:
    virtual ~Access() = default;
    // A successful lease must exclude pool destruction/remapping/allocation
    // reuse through End(), including during visitors and typed helper calls.
    // Context must freshly prove owner/TLS/Story/script/fiber/ASI admission.
    virtual bool Context() noexcept = 0;
    virtual bool Begin(Lease &) noexcept = 0;
    virtual bool Current(const Lease &) noexcept = 0;
    virtual void End(const Lease &) noexcept = 0;
    virtual bool Range(std::uintptr_t, std::size_t, Region) noexcept = 0;
    virtual bool Read(std::uintptr_t, void *, std::size_t) noexcept = 0;
    virtual std::uint64_t Serial(std::uintptr_t, const Lease &) noexcept = 0;
    virtual bool Type(std::uintptr_t, Kind, const Lease &) noexcept = 0;
    virtual std::uint32_t Stride(Kind) noexcept = 0; // independently verified layout, zero = unavailable
    virtual bool CreateGuid(std::uintptr_t function, std::uintptr_t entity, int &handle, const Lease &) noexcept = 0;
};
using Header = layout::SlotHeader;
using Visitor = bool (*)(void *, std::uintptr_t, const Identity &) noexcept;
using Sink = bool (*)(void *, const Identity &) noexcept;

class Resolver final {
    static constexpr std::uint64_t MaximumCapacity = 1u << 20; // conservative work/memory bound, not GTA capacity
    Bindings m_bindings;
    Access &m_access;
    const std::thread::id m_owner = std::this_thread::get_id();
    std::atomic<State> m_state;
    std::atomic<std::uint64_t> m_epoch{1};
    bool m_active{}; // owner only; never touched on foreign-thread rejection
    struct Session {
        Resolver &r;
        Lease lease{};
        std::uint64_t epoch{};
        bool begun{}, entered{};
        explicit Session(Resolver &value) : r(value) {}
        ~Session() {
            if (begun)
                r.m_access.End(lease);
            if (entered)
                r.m_active = false;
        }
    };
    static bool Span(std::uintptr_t at, std::size_t size) noexcept {
        return at && size && size <= UINTPTR_MAX - at;
    }
    static bool Overlap(std::uintptr_t a, std::size_t an, std::uintptr_t b, std::size_t bn) noexcept {
        return a < b + bn && b < a + an; // callers first establish nonoverflowing spans
    }
    bool Read(std::uintptr_t at, void *out, std::size_t size, Region role = Region::Heap) noexcept {
        return Span(at, size) && m_access.Range(at, size, role) && m_access.Read(at, out, size);
    }
    template <class T> bool Read(std::uintptr_t at, T &out, Region role = Region::Heap) noexcept {
        return Read(at, &out, sizeof out, role);
    }
    bool Live(const Session &s) noexcept {
        return s.epoch == m_epoch.load() && m_state.load() != State::Stopped && m_state.load() != State::Invalidated &&
               m_access.Context() && m_access.Current(s.lease);
    }
    Result Reject(Result reason) noexcept {
        if (reason == Result::Metadata || reason == Result::MissingPool || reason == Result::Changed ||
            reason == Result::Helper)
            Invalidate();
        return reason;
    }
    Result Open(Session &s) noexcept {
        if (std::this_thread::get_id() != m_owner)
            return Result::Owner;
        const auto state = m_state.load();
        if (state == State::Disabled)
            return Result::Disabled;
        if (state == State::ProfileRejected)
            return Result::Profile;
        if (state == State::Stopped || state == State::Invalidated)
            return Result::Changed;
        if (m_active)
            return Result::Reentry;
        m_active = true;
        s.entered = true;
        s.epoch = m_epoch.load();
        if (!m_access.Context()) {
            Invalidate();
            return Result::Context;
        }
        if (!m_access.Begin(s.lease)) {
            auto previous = m_state.load();
            while (previous != State::Stopped && previous != State::Invalidated &&
                   !m_state.compare_exchange_weak(previous, State::BlockedLifetime)) {
            }
            return Result::Lifetime;
        }
        s.begun = true;
        if (!s.lease.token || !s.lease.lifecycle || !Live(s)) {
            Invalidate();
            return Result::Lifetime;
        }
        return Result::Ok;
    }
    bool HeaderAt(std::uintptr_t at, Header &h, std::uint32_t stride) noexcept {
        if (!stride || !Read(at, h) || !h.storage || !h.flags || h.storage % 8 || !h.capacity ||
            h.capacity > MaximumCapacity || h.stride != stride || h.stride < 8 ||
            (h.used & layout::UsedMask) > h.capacity)
            return false;
        const auto validIndex = [&](int i) { return i == -1 || (i >= 0 && static_cast<unsigned>(i) < h.capacity); };
        if (!validIndex(h.head) || !validIndex(h.tail))
            return false;
        const auto used = h.used & layout::UsedMask;
        if ((used == h.capacity && (h.head != -1 || h.tail != -1)) || (used < h.capacity && (h.head < 0 || h.tail < 0)))
            return false;
        const auto bytes = static_cast<std::size_t>(h.capacity) * h.stride;
        if (!(Span(h.storage, bytes) && Span(h.flags, h.capacity) && !Overlap(h.storage, bytes, h.flags, h.capacity) &&
              !Overlap(at, sizeof h, h.storage, bytes) && !Overlap(at, sizeof h, h.flags, h.capacity) &&
              m_access.Range(h.storage, bytes, Region::Heap) && m_access.Range(h.flags, h.capacity, Region::Heap)))
            return false;
        if (used < h.capacity) {
            unsigned char head{}, tail{};
            if (!Read(h.flags + static_cast<unsigned>(h.head), head) ||
                !Read(h.flags + static_cast<unsigned>(h.tail), tail) || !(head & layout::VacancyMask) ||
                !(tail & layout::VacancyMask))
                return false;
        }
        return true;
    }
    bool AllocatorHealthy(const Header &h) noexcept {
        // Before a mutating helper, prove the entire bounded GUID free chain:
        // every node vacant, no cycles/duplicates, expected length/tail, and no
        // unreachable vacant slots. No allocation or speculative pointer chase.
        const auto free = h.capacity - (h.used & layout::UsedMask);
        std::uint32_t count{}, vacant{};
        int index = h.head, last = -1;
        while (index != -1) {
            if (index < 0 || static_cast<unsigned>(index) >= h.capacity || count >= free)
                return false;
            unsigned char flag{};
            int next{};
            if (!Read(h.flags + static_cast<unsigned>(index), flag) || !(flag & layout::VacancyMask) ||
                !Read(h.storage + static_cast<std::uintptr_t>(index) * h.stride, next))
                return false;
            ++count;
            last = index;
            index = next;
        }
        if (count != free || last != h.tail)
            return false;
        for (unsigned i = 0; i < h.capacity; ++i) {
            unsigned char flag{};
            if (!Read(h.flags + i, flag) || !(flag & layout::GenerationMask))
                return false;
            if (flag & layout::VacancyMask)
                ++vacant;
        }
        return vacant == free;
    }
    bool Guid(std::uintptr_t &address, Header &h) noexcept {
        return Read(m_bindings.guid, address, Region::ImageData) && address && HeaderAt(address, h, layout::GuidStride);
    }
    std::uintptr_t Slot(Kind kind) const noexcept {
        switch (kind) {
        case Kind::Peds:
            return m_bindings.peds;
        case Kind::Vehicles:
            return m_bindings.vehicles;
        case Kind::Objects:
            return m_bindings.objects;
        case Kind::Pickups:
            return m_bindings.pickups;
        }
        return 0;
    }
    struct Category {
        std::uintptr_t holder{}, address{}, storage{}, flags{};
        std::uint64_t capacity{};
        std::uint32_t stride{};
        std::array<unsigned char, layout::VehicleHeaderBytes> bytes{};
        bool operator==(const Category &) const = default;
    };
    bool CategoryAt(Kind kind, Category &c) noexcept {
        const auto slot = Slot(kind);
        if (!slot || !Read(slot, c.address, Region::ImageData) || !c.address)
            return false;
        if (kind == Kind::Vehicles) {
            c.holder = c.address;
            if (!Read(c.holder, c.address) || !Read(c.address, c.bytes.data(), c.bytes.size()))
                return false;
            std::memcpy(&c.storage, c.bytes.data(), 8);
            std::memcpy(&c.capacity, c.bytes.data() + layout::VehicleCapacityOffset, 8);
            std::memcpy(&c.flags, c.bytes.data() + layout::VehicleFlagsOffset, 8);
            c.stride = 8;
            return c.capacity && c.capacity <= MaximumCapacity && c.storage % 8 == 0 &&
                   Span(c.storage, c.capacity * 8) && Span(c.flags, ((c.capacity + 31) / 32) * 4) &&
                   !Overlap(c.storage, c.capacity * 8, c.flags, ((c.capacity + 31) / 32) * 4) &&
                   !Overlap(c.address, c.bytes.size(), c.storage, c.capacity * 8) &&
                   !Overlap(c.address, c.bytes.size(), c.flags, ((c.capacity + 31) / 32) * 4) &&
                   m_access.Range(c.storage, c.capacity * 8, Region::Heap) &&
                   m_access.Range(c.flags, ((c.capacity + 31) / 32) * 4, Region::Heap);
        }
        Header h{};
        if (!HeaderAt(c.address, h, m_access.Stride(kind)))
            return false;
        c.storage = h.storage;
        c.flags = h.flags;
        c.capacity = h.capacity;
        c.stride = h.stride;
        std::memcpy(c.bytes.data(), &h, sizeof h);
        return true;
    }
    Result EntityAt(const Category &c, Kind kind, unsigned index, std::uintptr_t &entity) noexcept {
        if (index >= c.capacity)
            return Result::Bounds;
        if (kind == Kind::Vehicles) {
            std::uint32_t bits{};
            if (!Read(c.flags + (index / 32) * 4, bits))
                return Result::Metadata;
            if (!(bits & (1u << (index % 32))))
                return Result::Vacant;
            return Read(c.storage + index * 8, entity) && entity && m_access.Range(entity, 8, Region::Heap)
                       ? Result::Ok
                       : Result::Metadata;
        }
        unsigned char flag{};
        if (!Read(c.flags + index, flag))
            return Result::Metadata;
        if (flag & layout::VacancyMask)
            return Result::Vacant;
        std::uint32_t used{};
        std::memcpy(&used, c.bytes.data() + offsetof(Header, used), 4);
        if (!(used & layout::UsedMask))
            return Result::Metadata;
        entity = c.storage + static_cast<std::uintptr_t>(index) * c.stride;
        return m_access.Range(entity, c.stride, Region::Heap) ? Result::Ok : Result::Metadata;
    }
    Result Lookup(Session &s, const Identity &id, Kind kind, std::uintptr_t &entity) noexcept {
        if (id.handle < 0)
            return Result::Bounds;
        if (!id.guidSerial || !id.entitySerial || id.lifecycle != s.lease.lifecycle)
            return Result::Provenance;
        std::uintptr_t address{};
        Header h{};
        if (!Guid(address, h))
            return Result::Metadata;
        const auto index = static_cast<unsigned>(id.handle) >> 8;
        if (index >= h.capacity)
            return Result::Bounds;
        unsigned char flag{};
        if (!Read(h.flags + index, flag))
            return Result::Metadata;
        if ((flag & layout::VacancyMask) || !(flag & layout::GenerationMask) ||
            flag != static_cast<unsigned char>(id.handle))
            return Result::Generation;
        if (!(h.used & layout::UsedMask))
            return Result::Metadata;
        const auto slot = h.storage + static_cast<std::uintptr_t>(index) * layout::GuidStride;
        std::uintptr_t vtable{};
        if (!Read(slot, vtable) || vtable != m_bindings.guidVtable || !m_access.Range(vtable, 8, Region::ImageData) ||
            !Read(slot + layout::GuidEntityOffset, entity) || !entity || !m_access.Range(entity, 8, Region::Heap))
            return Result::Type;
        if (m_access.Serial(slot, s.lease) != id.guidSerial || m_access.Serial(entity, s.lease) != id.entitySerial)
            return Result::Provenance;
        Category c{};
        if (!CategoryAt(kind, c))
            return Result::Metadata;
        bool member{};
        if (kind == Kind::Vehicles) {
            for (unsigned i = 0; i < c.capacity; ++i) {
                std::uintptr_t candidate{};
                const auto result = EntityAt(c, kind, i, candidate);
                if (result != Result::Ok && result != Result::Vacant)
                    return result;
                if (result == Result::Ok && candidate == entity) {
                    member = true;
                    break;
                }
            }
        } else if (entity >= c.storage && (entity - c.storage) % c.stride == 0 &&
                   (entity - c.storage) / c.stride < c.capacity) {
            std::uintptr_t candidate{};
            member =
                EntityAt(c, kind, static_cast<unsigned>((entity - c.storage) / c.stride), candidate) == Result::Ok &&
                candidate == entity;
        }
        if (!member || !m_access.Type(entity, kind, s.lease))
            return Result::Type;
        Header again{};
        std::uintptr_t current{}, entityAgain{}, vtableAgain{};
        Category categoryAgain{};
        unsigned char flagAgain{};
        if (!Guid(current, again) || current != address || again != h || !CategoryAt(kind, categoryAgain) ||
            categoryAgain != c || !Read(h.flags + index, flagAgain) || flagAgain != flag || !Read(slot, vtableAgain) ||
            vtableAgain != vtable || !Read(slot + layout::GuidEntityOffset, entityAgain) || entityAgain != entity ||
            m_access.Serial(slot, s.lease) != id.guidSerial || m_access.Serial(entity, s.lease) != id.entitySerial ||
            !Live(s))
            return Result::Changed;
        return Result::Ok;
    }

  public:
    // This library has no production Access implementation. Explicit opt-in
    // only permits inspection; it never supplies missing lifetime/type proof.
    Resolver(const Bindings &bindings, Access &access, bool requested = false) noexcept
        : m_bindings(bindings), m_access(access), m_state(!requested          ? State::Disabled
                                                          : bindings.verified ? State::ProfileVerified
                                                                              : State::ProfileRejected) {}
    State Status() const noexcept {
        return m_state.load();
    }
    void Invalidate() noexcept {
        m_epoch.fetch_add(1);
        auto state = m_state.load();
        while (state != State::Stopped && !m_state.compare_exchange_weak(state, State::Invalidated)) {
        }
    }
    void Stop() noexcept {
        m_epoch.fetch_add(1);
        m_state.store(State::Stopped);
    }
    Result Probe() noexcept {
        Session s(*this);
        auto result = Open(s);
        if (result != Result::Ok)
            return result;
        std::uintptr_t address{};
        Header h{};
        if (!Guid(address, h))
            return Reject(Result::MissingPool);
        for (auto kind : {Kind::Peds, Kind::Vehicles, Kind::Objects, Kind::Pickups}) {
            Category c{};
            if (!CategoryAt(kind, c))
                return Reject(Result::Metadata);
        }
        if (!Live(s))
            return Reject(Result::Changed);
        auto previous = m_state.load();
        if (previous == State::Stopped || previous == State::Invalidated ||
            !m_state.compare_exchange_strong(previous, State::Ready) || !Live(s))
            return Reject(Result::Changed);
        return Result::Ok;
    }
    // Raw SDK handles have no nonwrapping provenance. Never guess which
    // allocation a caller meant after generation wrap or unobserved pool reuse.
    Result VisitRaw(int, Kind, Visitor, void *) noexcept {
        return Result::Provenance;
    }
    // Internal read-only visitor only: it must not escape the address or invoke
    // game operations that destroy/reuse the protected object. A caller cannot
    // turn this scoped view into a valid pointer after End().
    Result Visit(const Identity &identity, Kind kind, Visitor visitor, void *context) noexcept {
        Session s(*this);
        auto result = Open(s);
        if (result != Result::Ok)
            return result;
        std::uintptr_t entity{};
        result = Lookup(s, identity, kind, entity);
        if (result != Result::Ok)
            return Reject(result);
        if (!visitor)
            return Result::Visitor;
        const bool accepted = visitor(context, entity, identity);
        return !Live(s) ? Reject(Result::Changed) : accepted ? Result::Ok : Result::Visitor;
    }
    Result Enumerate(Kind kind, unsigned maximum, Sink sink, void *context, unsigned &written) noexcept {
        written = 0;
        if (!sink || !maximum)
            return Result::Visitor;
        Session s(*this);
        auto result = Open(s);
        if (result != Result::Ok)
            return result;
        Category c{};
        if (!CategoryAt(kind, c))
            return Reject(Result::Metadata);
        for (unsigned i = 0; i < c.capacity && written < maximum; ++i) {
            if (!Live(s))
                return Reject(Result::Changed);
            std::uintptr_t entity{};
            result = EntityAt(c, kind, i, entity);
            if (result == Result::Vacant)
                continue;
            if (result != Result::Ok)
                return Reject(result);
            if (!m_access.Type(entity, kind, s.lease))
                return Result::Type;
            const auto serial = m_access.Serial(entity, s.lease);
            if (!serial)
                return Result::Provenance;
            std::uintptr_t guidAddress{};
            Header h{};
            if (!Guid(guidAddress, h))
                return Reject(Result::Metadata);
            if (h.capacity - (h.used & layout::UsedMask) <= 256)
                return Result::Reserve;
            if (!AllocatorHealthy(h))
                return Reject(Result::Metadata);
            if (!Live(s))
                return Reject(Result::Changed);
            int handle{};
            if (!m_access.Range(m_bindings.createGuid, 1, Region::ImageCode) ||
                !m_access.CreateGuid(m_bindings.createGuid, entity, handle, s.lease))
                return Reject(Result::Helper);
            if (!Live(s))
                return Reject(Result::Changed);
            // The helper may mutate GUID metadata. Re-read, never reuse h.
            if (handle < 0 || !Guid(guidAddress, h))
                return Reject(Result::Helper);
            const auto index = static_cast<unsigned>(handle) >> 8;
            if (index >= h.capacity)
                return Reject(Result::Helper);
            Identity id{handle, s.lease.lifecycle, m_access.Serial(h.storage + index * layout::GuidStride, s.lease),
                        serial};
            std::uintptr_t resolved{};
            result = Lookup(s, id, kind, resolved);
            if (result != Result::Ok || resolved != entity)
                return Reject(Result::Helper);
            Category again{};
            if (!CategoryAt(kind, again) || again != c)
                return Reject(Result::Changed);
            if (!sink(context, id))
                return Result::Visitor;
            if (!Live(s))
                return Reject(Result::Changed);
            ++written;
        }
        return Result::Ok;
    }
};
} // namespace scripthookv_ce::runtime::checked_pools
