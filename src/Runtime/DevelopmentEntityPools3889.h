#pragma once
// Synchronous production pool backend with per-call owner and lifetime checks.
#include "EntityPoolBuildPolicy.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
#define SCRIPTHOOKV_CE_POOL_BATCHED_ACCESS 1
#define SCRIPTHOOKV_CE_POOL_BATCHED_ENUMERATION_CODE 1
#define SCRIPTHOOKV_CE_POOL_BATCHED_AUDIT_MEMORY 1
#define SCRIPTHOOKV_CE_POOL_OWNER_PROOF 1
#define SCRIPTHOOKV_CE_POOL_SCOPED_REVERSE 1
#include "../Engine/GameBuildProfile3889Pools.h"
#include <array>
#include <cstring>
#include <thread>
#include <memory>
#include <new>

namespace scripthookv_ce::runtime::development_pools3889 {
static_assert(sizeof(int) == 4 && sizeof(std::uintptr_t) == 8, "GTA 3889 requires the x64 SDK ABI");
namespace profile = scripthookv_ce::game::legacy3889::pools;
enum class Kind {
    Vehicles,
    Peds,
    Objects,
    Pickups
};
enum class Failure {
    None,
    Disabled,
    Context,
    Lifetime,
    Reentry,
    Metadata,
    Code,
    Conversion,
    Output,
    Reserve,
    Resource,
    Unsupported,
    TraversalLimit
};
enum class ConversionOutcome {
    ContextRejected,
    Failed,
    Succeeded
};
enum class ExistingOutcome {
    Unavailable,
    ContextRejected,
    Failed,
    Found,
    Unsupported,
    TraversalLimit,
    ResourceLimit,
    BindingRejected
};
struct Omissions {
    unsigned reserve{}, exhausted{}, unsupported{}, traversal{}, invalid{}, resources{};
};
// These are the decoded Microsoft x64 ABIs, NOT nativeInit/nativeCall handlers.
using AddressToEntity = int (*)(std::uintptr_t);
using GetEntityAddress = std::uintptr_t (*)(int);
class Access {
  public:
    virtual ~Access() = default;
    // Fresh exact-build/ASI/owner/TLS/Story/executing-fiber/dynamic WAIT checks.
    virtual bool WaitContext() noexcept = 0;
    // Scope one validated, synchronous owner call. No yield/worker dispatch or
    // retained pointer; this is not a lock or a promise about concurrent engine
    // workers. Recheck slots immediately before conversion and contain faults.
    virtual bool Begin() noexcept = 0;
    // Reverse lookup needs GUID bindings, not unrelated category/stride code.
    // Providers without a separate attestation retain their full Begin policy.
    virtual bool BeginLookup() noexcept {
        return Begin();
    }
    // Default preserves custom providers' entry policy. Windows BeginCall
    // already captures full admission and can consume it without duplication.
    virtual Failure BeginEntry(bool lookup) noexcept {
        if (!WaitContext())
            return Failure::Context;
        return (lookup ? BeginLookup() : Begin()) ? Failure::None : Failure::Lifetime;
    }
    virtual bool Current() noexcept = 0;
    virtual bool OutputAdmission() noexcept {
        return WaitContext() && Current();
    }
    virtual void End() noexcept = 0;
    virtual bool Read(std::uintptr_t, void *, std::size_t) noexcept = 0;
    // Fused role validation and copy. Non-Windows providers keep both checks.
    virtual bool ReadHeap(std::uintptr_t at, void *out, std::size_t n) noexcept {
        return HeapRange(at, n) && Read(at, out, n);
    }
    virtual bool ReadCode(std::uintptr_t at, void *out, std::size_t n) noexcept {
        return Executable(at, n) && Read(at, out, n);
    }
    virtual bool EnumerationCode(std::uintptr_t base) noexcept {
        const auto code = [&](std::uintptr_t rva, const auto &expected) {
            std::array<unsigned char, sizeof expected> bytes{};
            return ReadCode(base + rva, bytes.data(), bytes.size()) &&
                   std::memcmp(bytes.data(), expected, bytes.size()) == 0;
        };
        return code(profile::CreateGuid, profile::CreateGuidBytes) &&
               code(profile::GenerationLookup, profile::GenerationLookupBytes) &&
               code(profile::Allocator, profile::AllocatorBytes);
    }
    virtual bool LookupCode(std::uintptr_t base) noexcept {
        std::array<unsigned char, sizeof profile::GenerationLookupBytes> bytes{};
        return ReadCode(base + profile::GenerationLookup, bytes.data(), bytes.size()) &&
               std::memcmp(bytes.data(), profile::GenerationLookupBytes, bytes.size()) == 0;
    }
    virtual bool AuditMemory(std::uintptr_t storage, std::size_t bytes, std::uintptr_t flags,
                             std::size_t count) noexcept {
        return Current() && HeapRange(storage, bytes) && HeapRange(flags, count) && Current();
    }
    virtual bool FinishAuditMemory(std::uintptr_t storage, std::size_t bytes, std::uintptr_t flags,
                                   std::size_t count) noexcept {
        return AuditMemory(storage, bytes, flags, count);
    }
    // A read-only subrange of a span attested in THIS non-yielding call. The
    // copy must still check present accessibility, not trust old permissions.
    virtual bool ReadBounded(std::uintptr_t at, void *out, std::size_t n, std::uintptr_t base,
                             std::size_t bytes) noexcept {
        return base && bytes && bytes <= UINTPTR_MAX - base && at >= base && n && n <= bytes &&
               at - base <= bytes - n && Current() && Read(at, out, n);
    }
    // Revalidate the actual writable engine frontier before a mutating helper.
    virtual bool ConversionRanges(std::uintptr_t header, std::uintptr_t slot, std::uintptr_t flag) noexcept {
        return HeapRange(header, sizeof(profile::SlotHeader)) && HeapRange(slot, 16) && HeapRange(flag, 1);
    }
    virtual bool HeapRange(std::uintptr_t, std::size_t) noexcept = 0;
    virtual bool Executable(std::uintptr_t, std::size_t) noexcept = 0;
    // Reject inaccessible buffers and overlap with known engine/provider ranges.
    // The SDK caller still owns its buffer; arbitrary heap ownership is not a
    // Windows page property. Validation/Write are contained and non-yielding.
    virtual bool Writable(int *, std::size_t) noexcept = 0;
    virtual bool Write(int *, int) noexcept = 0;
    // Must contain faults; false means stop, never retry a mutating call.
    virtual bool ToHandle(std::uintptr_t function, std::uintptr_t entity, int &) noexcept = 0;
    virtual bool ToHandleForPool(std::uintptr_t function, std::uintptr_t entity, std::uintptr_t header,
                                 std::uintptr_t slot, std::uintptr_t flag, int &out) noexcept {
        return ConversionRanges(header, slot, flag) && ToHandle(function, entity, out);
    }
    // One fresh full admission at the actual mutation frontier. A rejection
    // before any engine call remains a context failure, not an uncertain write.
    virtual ConversionOutcome ConvertForPool(std::uintptr_t function, std::uintptr_t entity, std::uintptr_t header,
                                             std::uintptr_t slot, std::uintptr_t flag, int &out) noexcept {
        if (!WaitContext() || !Current())
            return ConversionOutcome::ContextRejected;
        return ToHandleForPool(function, entity, header, slot, flag, out) ? ConversionOutcome::Succeeded
                                                                          : ConversionOutcome::Failed;
    }
    // Read-only proof of the exact first-match component. Unavailable is a
    // conservative fallback, never permission to allocate through the reserve.
    virtual ExistingOutcome ExistingGuidComponent(std::uintptr_t, std::uintptr_t &) noexcept {
        return ExistingOutcome::Unavailable;
    }
    virtual bool ToAddress(std::uintptr_t function, int, std::uintptr_t &) noexcept = 0;
    virtual bool OwnsHandle(std::uintptr_t, std::uintptr_t) noexcept {
        return false;
    }
    // Optional fused read-only implementation; true means handled, including
    // invalid handles (result zero). It must retain ownership/generation proof.
    virtual bool ResolveHandle(std::uintptr_t, int, std::uintptr_t &) noexcept {
        return false;
    }
    // Notify the actual runtime after an uncertain/failed mutating conversion.
    virtual void ConversionFailed() noexcept {}
    // Bounded completion telemetry; never authorizes or retries a call.
    virtual void EnumerationEvidence(Kind, int, unsigned, unsigned, Failure) noexcept {}
};
class Backend final {
    static constexpr unsigned Limit = 1u << 20;
    Access &access;
    std::uintptr_t image;
    bool enabled, active{}, faulted{};
    const std::thread::id owner = std::this_thread::get_id();
    Failure failure = Failure::None;
    Omissions omissions{};
    struct Session {
        Backend &b;
        bool entered{}, begun{};
        bool enumeration{};
        Kind kind{};
        int returned{};
        unsigned reused{}, allocated{};
        ~Session() {
            if (begun) {
                if (enumeration)
                    b.access.EnumerationEvidence(kind, returned, reused, allocated, b.failure);
                b.access.End();
            }
            if (entered)
                b.active = false;
        }
    };
    bool Reject(Failure why) noexcept {
        failure = why;
        return false;
    }
    void ConversionFault() noexcept {
        faulted = true;
        access.ConversionFailed();
        Reject(Failure::Conversion);
    }
    bool Live() noexcept {
        return access.WaitContext() && access.Current();
    }
    bool Open(Session &s, bool lookup = false) noexcept {

        if (std::this_thread::get_id() != owner)
            return false; // no shared-state/provider access
        failure = Failure::None;
        omissions = {};
        if (!enabled || faulted)
            return Reject(Failure::Disabled);
        if (active)
            return Reject(Failure::Reentry);
        active = true;
        s.entered = true;
        const auto entry = access.BeginEntry(lookup);
        if (entry != Failure::None)
            return Reject(entry);
        s.begun = true;
        return access.Current() || Reject(Failure::Lifetime);
    }
    bool Read(std::uintptr_t at, void *out, std::size_t n) noexcept {
        return at && n && n <= UINTPTR_MAX - at && access.Read(at, out, n);
    }
    template <class T> bool Read(std::uintptr_t at, T &out) noexcept {
        return Read(at, &out, sizeof out);
    }
    template <class T> bool ReadHeap(std::uintptr_t at, T &out) noexcept {
        return access.ReadHeap(at, &out, sizeof out);
    }
    template <class T> bool ReadBounded(std::uintptr_t at, T &out, std::uintptr_t base, std::size_t bytes) noexcept {
        return access.ReadBounded(at, &out, sizeof out, base, bytes);
    }
    template <std::size_t N> bool Code(std::uintptr_t rva, const unsigned char (&expected)[N]) noexcept {
        std::array<unsigned char, N> bytes{};
        return access.ReadCode(image + rva, bytes.data(), N) && std::memcmp(bytes.data(), expected, N) == 0;
    }
    bool Codes() noexcept {
        return image && image <= UINTPTR_MAX - 0x4000000 && access.EnumerationCode(image);
    }
    struct GuidBinding {
        std::uintptr_t root{}, storage{}, flags{};
        unsigned capacity{};
    };
    bool Guid(profile::SlotHeader &h, GuidBinding *binding = nullptr) noexcept {

        std::uintptr_t ptr{};
        const bool bound = binding && binding->root;
        if (!((bound ? ReadBounded(image + profile::Guid, ptr, image + profile::Guid, sizeof ptr)
                     : Read(image + profile::Guid, ptr)) &&
              (!bound || binding->root == ptr) && (bound ? ReadBounded(ptr, h, ptr, sizeof h) : ReadHeap(ptr, h)) &&
              h.storage && h.flags && h.capacity && h.capacity <= Limit && h.stride == 16 &&
              (h.used & profile::UsedMask) <= h.capacity &&
              h.storage <= UINTPTR_MAX - static_cast<std::uintptr_t>(h.capacity) * 16 &&
              h.flags <= UINTPTR_MAX - h.capacity))
            return false;
        const auto size = static_cast<std::uintptr_t>(h.capacity) * 16;
        if ((h.storage < h.flags + h.capacity && h.flags < h.storage + size) ||
            (ptr < h.storage + size && h.storage < ptr + sizeof h) ||
            (ptr < h.flags + h.capacity && h.flags < ptr + sizeof h))
            return false;
        if (binding && binding->root) {
            // These are fresh bounds/identity, separate from the provider's
            // call-scoped mapping classification. Each header/used flag/slot
            // is copied freshly; the imminent conversion frontier is probed too.
            return binding->storage == h.storage && binding->flags == h.flags && binding->capacity == h.capacity;
        }
        if (!access.AuditMemory(h.storage, size, h.flags, h.capacity))
            return false;
        if (binding)
            *binding = {ptr, h.storage, h.flags, h.capacity};
        return true;
    }
    std::uintptr_t Lookup(int handle, GuidBinding *binding = nullptr) noexcept {
        if (handle <= 0)
            return 0;
        profile::SlotHeader h{};
        if (!Guid(h, binding))
            return 0;
        const auto index = static_cast<unsigned>(handle) >> 8;
        unsigned char flag{};
        if (index >= h.capacity ||
            !(binding ? ReadBounded(h.flags + index, flag, h.flags, h.capacity) : ReadHeap(h.flags + index, flag)) ||
            (flag & 0x80) || !(flag & 0x7f) || flag != static_cast<unsigned char>(handle))
            return 0;
        struct GuidSlot {
            std::uintptr_t vtable{}, entity{};
        } slot{};
        const auto at = h.storage + static_cast<std::uintptr_t>(index) * 16;
        if (!(binding ? ReadBounded(at, slot, h.storage, static_cast<std::size_t>(h.capacity) * 16)
                      : ReadHeap(at, slot)) ||
            slot.vtable != image + profile::GuidVtable)
            return 0;
        // Enumeration just freshly checked this entity's post-conversion slot
        // and readable type bytes. The standalone borrowed-pointer export has
        // no category proof and retains its fresh entity page validation.
        return binding || access.HeapRange(slot.entity, 1) ? slot.entity : 0;
    }
    enum class TypeState {
        Match,
        Other,
        Unreadable
    };
    TypeState Type(std::uintptr_t entity, Kind kind, bool bounded = false) noexcept {
        if (!entity || entity > UINTPTR_MAX - profile::ObjectSubtypeOffset)
            return TypeState::Unreadable;
        std::array<unsigned char, profile::ObjectSubtypeOffset + 1> bytes{};
        if (!(bounded ? access.ReadBounded(entity, bytes.data(), bytes.size(), entity, bytes.size())
                      : access.ReadHeap(entity, bytes.data(), bytes.size())))
            return TypeState::Unreadable;
        const auto type = bytes[profile::EntityTypeOffset], subtype = bytes[profile::ObjectSubtypeOffset];
        const bool matches = kind == Kind::Vehicles ? type == profile::VehicleType
                             : kind == Kind::Peds
                                 ? type == profile::PedType
                                 : type == profile::ObjectType && ((subtype & 1) != 0) == (kind == Kind::Pickups);
        return matches ? TypeState::Match : TypeState::Other;
    }
    bool FreeChain(const profile::SlotHeader &h, unsigned char *flags, int *links) noexcept {

        // One call-local copied-state audit, not a live pointer cache. Copy flags
        // and only retain free-list indices from bounded raw slot blocks. Never
        // interpret/store the occupied slots' entity pointers. Fresh metadata,
        // head/link, generation and occupied-slot checks still bracket each call.
        if (!access.ReadBounded(h.flags, flags, h.capacity, h.flags, h.capacity))
            return false;
        constexpr unsigned BlockSlots = 64;
        std::array<unsigned char, BlockSlots * 16> bytes{};
        for (unsigned first = 0; first < h.capacity;) {
            const auto count = (h.capacity - first < BlockSlots) ? h.capacity - first : BlockSlots;
            if (!access.ReadBounded(h.storage + static_cast<std::uintptr_t>(first) * 16, bytes.data(),
                                    static_cast<std::size_t>(count) * 16, h.storage,
                                    static_cast<std::size_t>(h.capacity) * 16))
                return false;
            for (unsigned i = 0; i < count; ++i)
                std::memcpy(links + first + i, bytes.data() + i * 16, sizeof(int));
            first += count;
        }
        const auto free = h.capacity - (h.used & profile::UsedMask);
        unsigned count{}, vacant{};
        int index = h.head, last = -1;
        while (index != -1) {
            if (index < 0 || static_cast<unsigned>(index) >= h.capacity || count >= free ||
                !(flags[index] & profile::VacancyMask))
                return false;
            ++count;
            last = index;
            index = links[index];
        }
        if (count != free || last != h.tail)
            return false;
        for (unsigned i = 0; i < h.capacity; ++i) {
            const auto f = flags[i];
            // A never-allocated vacant slot may have generation zero. The
            // verified allocator advances it to one; occupied zero is invalid.
            if (!(f & profile::VacancyMask) && !(f & profile::GenerationMask))
                return false;
            if (f & 0x80)
                ++vacant;
        }
        // Fresh FINAL private-role proof after all audit copies, before engine
        // entry. Windows retains this mapping classification only for this call.
        return vacant == free &&
               access.FinishAuditMemory(h.storage, static_cast<std::size_t>(h.capacity) * 16, h.flags, h.capacity);
    }
    std::uintptr_t PoolSlot(Kind k) const noexcept {
        switch (k) {
        case Kind::Vehicles:
            return profile::Vehicles;
        case Kind::Peds:
            return profile::Peds;
        case Kind::Objects:
            return profile::Objects;
        case Kind::Pickups:
            return profile::Pickups;
        }
        return 0;
    }
    struct VehicleHeader {
        std::uintptr_t storage{};
        std::uint64_t capacity{};
        unsigned char padding[32]{};
        std::uintptr_t flags{};
    };
    static_assert(sizeof(VehicleHeader) == 0x38 && offsetof(VehicleHeader, flags) == 0x30);
    int Enumerate(Kind kind, int *out, int maximum) noexcept {

        if (!out || maximum <= 0)
            return 0;
        Session s{*this};
        s.enumeration = true;
        s.kind = kind;
        if (!Open(s))
            return 0;

        if (!Codes()) {
            Reject(Failure::Code);
            return 0;
        }
        // Validate the whole requested buffer before mutating GTA's GUID pool.
        if (static_cast<unsigned>(maximum) > Limit ||
            !access.Writable(out, static_cast<std::size_t>(maximum) * sizeof(int))) {
            Reject(Failure::Output);
            return 0;
        }

        std::uintptr_t pool{}, storage{}, flags{};
        unsigned capacity{}, stride{};
        profile::SlotHeader initial{};
        if (!Read(image + PoolSlot(kind), pool)) {
            Reject(Failure::Metadata);
            return 0;
        }
        if (!pool)
            return 0; // unavailable during initialization; no speculative helper
        const auto root = pool;
        if (kind == Kind::Vehicles) {
            VehicleHeader h{};
            if (!ReadHeap(pool, pool) || !ReadHeap(pool, h) || h.capacity > Limit) {
                Reject(Failure::Metadata);
                return 0;
            }
            storage = h.storage;
            flags = h.flags;
            capacity = static_cast<unsigned>(h.capacity);
            stride = 8;
        } else {
            profile::SlotHeader h{};
            if (!ReadHeap(pool, h)) {
                Reject(Failure::Metadata);
                return 0;
            }
            initial = h;
            storage = h.storage;
            flags = h.flags;
            capacity = h.capacity;
            stride = h.stride;
            const auto expected = kind == Kind::Peds      ? profile::PedStride
                                  : kind == Kind::Objects ? profile::ObjectStride
                                                          : profile::PickupStride;
            if (stride != expected || (h.used & profile::UsedMask) > capacity) {
                Reject(Failure::Metadata);
                return 0;
            }
        }
        if (!storage || !flags || !capacity || capacity > Limit ||
            storage > UINTPTR_MAX - static_cast<std::uintptr_t>(capacity) * stride || flags > UINTPTR_MAX - capacity) {
            Reject(Failure::Metadata);
            return 0;
        }
        const auto storageSize = static_cast<std::uintptr_t>(capacity) * stride;
        const auto flagSize = kind == Kind::Vehicles ? ((capacity + 31) / 32) * 4 : capacity;
        const auto headerSize = kind == Kind::Vehicles ? 0x38 : sizeof(profile::SlotHeader);
        if (!access.HeapRange(storage, storageSize) || !access.HeapRange(flags, flagSize) ||
            (storage < flags + flagSize && flags < storage + storageSize) ||
            (pool < storage + storageSize && storage < pool + headerSize) ||
            (pool < flags + flagSize && flags < pool + headerSize)) {
            Reject(Failure::Metadata);
            return 0;
        }

        int count{};
        profile::SlotHeader expectedGuid{};
        GuidBinding guidBinding{}; // local to this call; never survives a WAIT

        if (!Guid(expectedGuid, &guidBinding)) {
            Reject(Failure::Metadata);
            return 0;
        }

        // At most 5 MiB for the existing 1,048,576-slot bound; about 3.5 KiB
        // for the observed 700-slot pool. No allocation or pointers survive End.
        std::unique_ptr<unsigned char[]> seen(new (std::nothrow) unsigned char[expectedGuid.capacity]);
        std::unique_ptr<int[]> links(new (std::nothrow) int[expectedGuid.capacity]);
        if (!seen || !links) {
            Reject(Failure::Resource);
            return 0;
        }
        if (!FreeChain(expectedGuid, seen.get(), links.get())) {
            Reject(Failure::Metadata);
            return 0;
        }
        links.reset(); // indices are audit-only; never reuse as live GTA state
        std::memset(seen.get(), 0, expectedGuid.capacity);

        bool reserveSkipped{};
        enum class SlotState {
            Same,
            Stale,
            Error
        };
        const auto sameSlot = [&](unsigned index, std::uintptr_t entity, unsigned char initialFlag) noexcept {
            std::uintptr_t latest{};
            if (!ReadBounded(image + PoolSlot(kind), latest, image + PoolSlot(kind), sizeof latest) || latest != root)
                return SlotState::Error;
            if (kind == Kind::Vehicles) {
                VehicleHeader h{};
                std::uintptr_t currentEntity{};
                unsigned bits{};
                if (!ReadBounded(root, latest, root, sizeof latest) || latest != pool ||
                    !ReadBounded(pool, h, pool, sizeof h) || h.storage != storage || h.capacity != capacity ||
                    h.flags != flags || !ReadBounded(flags + (index / 32) * 4, bits, flags, flagSize))
                    return SlotState::Error;
                if (!(bits & (1u << (index % 32))))
                    return SlotState::Stale;
                if (!ReadBounded(storage + static_cast<std::uintptr_t>(index) * 8, currentEntity, storage, storageSize))
                    return SlotState::Error;
                if (currentEntity != entity)
                    return SlotState::Stale;
            } else {
                profile::SlotHeader current{};
                unsigned char flag{};
                if (!ReadBounded(pool, current, pool, sizeof current) || current != initial ||
                    !ReadBounded(flags + index, flag, flags, flagSize))
                    return SlotState::Error;
                if (flag != initialFlag || (flag & profile::VacancyMask))
                    return SlotState::Stale;
            }
            return Type(entity, kind, true) == TypeState::Match ? SlotState::Same : SlotState::Error;
        };
        // Deduplicate generation-checked handles in constant time, after fresh
        // conversion/round-trip validation. Never cache/dereference an old entity
        // address or re-resolve every previous output for every candidate.
        for (unsigned i = 0; i < capacity && count < maximum; ++i) {

            // Reading occupancy does not invoke GTA or depend on script TLS.
            // Keep the owner/fiber/turn check here; full fresh admission remains
            // at entry, before conversion, after conversion and before output.
            if (!access.Current()) {
                Reject(Failure::Context);
                break;
            }

            bool occupied{};
            unsigned char occupiedFlag{};
            if (kind == Kind::Vehicles) {
                unsigned bits{};
                if (!ReadBounded(flags + (i / 32) * 4, bits, flags, flagSize)) {
                    Reject(Failure::Metadata);
                    break;
                }
                occupied = (bits & (1u << (i % 32))) != 0;
            } else {
                if (!ReadBounded(flags + i, occupiedFlag, flags, flagSize)) {
                    Reject(Failure::Metadata);
                    break;
                }
                occupied = (occupiedFlag & 0x80) == 0;
            }
            if (!occupied)
                continue;

            std::uintptr_t entity = storage + static_cast<std::uintptr_t>(i) * stride;
            if (kind == Kind::Vehicles && !ReadBounded(entity, entity, storage, storageSize)) {
                Reject(Failure::Metadata);
                break;
            }

            const auto type = Type(entity, kind, kind != Kind::Vehicles);
            if (type == TypeState::Unreadable) {
                Reject(Failure::Metadata);
                break;
            }
            if (type == TypeState::Other) {
                ++omissions.invalid;
                continue;
            }

            profile::SlotHeader guid{};
            // Validate the entire free chain once in this non-yielding call.
            // Every conversion must start from the preceding verified state;
            // only CreateGuid's decoded one-slot allocation/reuse is accepted.
            if (!Guid(guid, &guidBinding) || guid != expectedGuid) {
                Reject(Failure::Metadata);
                break;
            }

            if (guid.capacity - (guid.used & profile::UsedMask) <= 256) {
                // The original converter would query the attached component
                // before allocating. Only accept a separately proved existing
                // slot; never call the allocating converter at the reserve.

                const auto slotState = sameSlot(i, entity, occupiedFlag);
                if (slotState == SlotState::Stale)
                    continue; // positively observed replacement/vacancy; never use the old pointer
                if (slotState == SlotState::Error) {
                    Reject(Failure::Metadata);
                    break;
                }
                std::uintptr_t component{};
                const auto existing = access.ExistingGuidComponent(entity, component);
                if (existing == ExistingOutcome::ContextRejected) {
                    Reject(Failure::Context);
                    break;
                }
                if (existing == ExistingOutcome::BindingRejected) {
                    Reject(Failure::Code);
                    break;
                }
                if (existing != ExistingOutcome::Found) {
                    if (!access.Current()) {
                        Reject(Failure::Context);
                        break;
                    }
                    if (existing == ExistingOutcome::Unsupported)
                        ++omissions.unsupported;
                    else if (existing == ExistingOutcome::TraversalLimit)
                        ++omissions.traversal;
                    else if (existing == ExistingOutcome::ResourceLimit)
                        ++omissions.resources;
                    else if (existing == ExistingOutcome::Failed) {
                        Reject(Failure::Metadata);
                        break;
                    } else {
                        reserveSkipped = true;
                        if (guid.capacity == (guid.used & profile::UsedMask))
                            ++omissions.exhausted;
                        else
                            ++omissions.reserve;
                    }
                    continue;
                }

                profile::SlotHeader after{};
                if (!Guid(after, &guidBinding) || after != guid) {
                    Reject(Failure::Metadata);
                    break;
                }
                if (component < guid.storage ||
                    component - guid.storage >= static_cast<std::size_t>(guid.capacity) * 16 ||
                    (component - guid.storage) % 16) {
                    Reject(Failure::Metadata);
                    break;
                }
                const auto index = static_cast<unsigned>((component - guid.storage) / 16);
                unsigned char tag{};
                if (!ReadBounded(guid.flags + index, tag, guid.flags, guid.capacity)) {
                    Reject(Failure::Metadata);
                    break;
                }
                if (!tag) {
                    Reject(Failure::Metadata);
                    break;
                }
                if (tag & profile::VacancyMask) {
                    if (!access.Current()) {
                        Reject(Failure::Context);
                        break;
                    }
                    ++omissions.invalid;
                    continue;
                }
                const int existingHandle = static_cast<int>((index << 8) | tag);

                const auto finalSlot = sameSlot(i, entity, occupiedFlag);
                if (finalSlot == SlotState::Stale)
                    continue;
                if (finalSlot == SlotState::Error) {
                    Reject(Failure::Metadata);
                    break;
                }
                if (!access.Current()) {
                    Reject(Failure::Context);
                    break;
                }
                // A zero/mismatched reverse result is not proof of staleness.
                // Only the separately observed vacancy/replacement paths skip.
                if (Lookup(existingHandle, &guidBinding) != entity) {
                    Reject(Failure::Metadata);
                    break;
                }
                ++s.reused;
                if (seen[index] == tag) {
                    continue;
                }

                if (!access.OutputAdmission() || !access.Write(out + count, existingHandle)) {
                    Reject(Failure::Output);
                    break;
                }
                seen[index] = tag;
                ++count;
                s.returned = count;
                continue;
            }
            unsigned char freeFlag{};
            int nextFree{};
            if (guid.head < 0 || static_cast<unsigned>(guid.head) >= guid.capacity ||
                !ReadBounded(guid.flags + guid.head, freeFlag, guid.flags, guid.capacity) ||
                !(freeFlag & profile::VacancyMask) ||
                !ReadBounded(guid.storage + static_cast<std::uintptr_t>(guid.head) * 16, nextFree, guid.storage,
                             static_cast<std::size_t>(guid.capacity) * 16) ||
                nextFree < 0 || static_cast<unsigned>(nextFree) >= guid.capacity || nextFree == guid.head) {
                Reject(Failure::Metadata);
                break;
            }
            int handle{};
            // These are fresh read-only slot/header checks. Full admission is
            // performed once immediately afterward by ConvertForPool, rather
            // than here AND again inside the Windows conversion provider.
            if (!access.Current()) {
                Reject(Failure::Context);
                break;
            }

            const auto slotState = sameSlot(i, entity, occupiedFlag);
            if (slotState == SlotState::Stale)
                continue;
            if (slotState == SlotState::Error) {
                Reject(Failure::Metadata);
                break;
            }

            profile::SlotHeader immediate{};
            if (!Guid(immediate, &guidBinding) || immediate != guid) {
                Reject(Failure::Metadata);
                break;
            }

            const auto conversion = access.ConvertForPool(image + profile::CreateGuid, entity, guidBinding.root,
                                                          guid.storage + static_cast<std::uintptr_t>(guid.head) * 16,
                                                          guid.flags + guid.head, handle);
            if (conversion == ConversionOutcome::ContextRejected) {
                Reject(Failure::Context);
                break;
            }
            if (conversion != ConversionOutcome::Succeeded) {
                ConversionFault();
                break;
            }

            profile::SlotHeader after{};
            unsigned char allocatedFlag{};
            const auto generation =
                static_cast<unsigned char>(((freeFlag & profile::GenerationMask) + 1) & profile::GenerationMask);
            const auto expectedFlag = generation ? generation : 1;
            const bool readAfter = Guid(after, &guidBinding);
            const bool reused = readAfter && after == guid;
            const bool allocated = readAfter && after.storage == guid.storage && after.flags == guid.flags &&
                                   after.capacity == guid.capacity && after.stride == guid.stride &&
                                   after.tail == guid.tail && after.reserved == guid.reserved &&
                                   after.head == nextFree &&
                                   (after.used & profile::UsedMask) == (guid.used & profile::UsedMask) + 1 &&
                                   (after.used & ~profile::UsedMask) == (guid.used & ~profile::UsedMask) &&
                                   ReadBounded(after.flags + guid.head, allocatedFlag, after.flags, after.capacity) &&
                                   allocatedFlag == expectedFlag &&
                                   handle == static_cast<int>((static_cast<unsigned>(guid.head) << 8) | allocatedFlag);
            if (!reused && !allocated) {
                ConversionFault();
                break;
            }
            if (allocated)
                ++s.allocated;
            else
                ++s.reused;
            expectedGuid = after;

            // The mutating helper may invalidate category membership itself.
            // Do not publish that handle if the root/slot changed while it ran.

            if (sameSlot(i, entity, occupiedFlag) != SlotState::Same) {
                ConversionFault();
                break;
            }

            // The recovered engine reverse helper only performs this indexed
            // generation lookup. Our lookup adds vtable and page validation;
            // invoking the pure helper again supplies no additional proof.
            if (!access.Current() || Lookup(handle, &guidBinding) != entity) {
                ConversionFault();
                break;
            }

            const auto handleIndex = static_cast<unsigned>(handle) >> 8;
            const auto tag = static_cast<unsigned char>(handle);
            // Lookup above already checked these bounds/generation. Keep the
            // local array bound explicit before indexing even on a bad helper.
            if (handleIndex >= expectedGuid.capacity || !tag || (tag & profile::VacancyMask)) {
                ConversionFault();
                break;
            }
            if (seen[handleIndex] == tag) {
                continue;
            }

            if (!access.OutputAdmission() || !access.Write(out + count, handle)) {
                Reject(Failure::Output);
                break;
            }

            seen[handleIndex] = tag;
            ++count;
            s.returned = count;
        }
        if (failure == Failure::None) {
            if (omissions.resources)
                Reject(Failure::Resource);
            else if (omissions.traversal)
                Reject(Failure::TraversalLimit);
            else if (omissions.unsupported)
                Reject(Failure::Unsupported);
            else if (omissions.invalid)
                Reject(Failure::Metadata);
            else if (reserveSkipped)
                Reject(Failure::Reserve);
        }
        return count;
    }

  public:
    // A caller must pass the result of exact-fingerprint/profile verification.
    // There is intentionally no production singleton or fabricated lifetime lock.
    Backend(Access &a, std::uintptr_t base, bool verifiedRequested = false) noexcept
        : access(a), image(base), enabled(verifiedRequested) {}
    Failure LastFailure() const noexcept {
        return failure;
    }
    const Omissions &LastOmissions() const noexcept {
        return omissions;
    }
    int worldGetAllVehicles(int *out, int n) noexcept {
        return Enumerate(Kind::Vehicles, out, n);
    }
    int worldGetAllPeds(int *out, int n) noexcept {
        return Enumerate(Kind::Peds, out, n);
    }
    int worldGetAllObjects(int *out, int n) noexcept {
        return Enumerate(Kind::Objects, out, n);
    }
    int worldGetAllPickups(int *out, int n) noexcept {
        return Enumerate(Kind::Pickups, out, n);
    }
    std::uintptr_t getScriptHandleBaseAddress(int handle) noexcept {

        if (handle <= 0)
            return 0;
        Session s{*this};
        if (!Open(s, true))
            return 0;
        // Blade's export reads the GUID pool directly. Use the independently
        // verified 3889 lookup layout without invoking a game helper or requiring
        // the unrelated mutating allocator/CreateGuid code to be available.
        // Retain generation/vacancy checks, even though Blade ignores generation.
        if (!image || image > UINTPTR_MAX - 0x4000000 || !access.LookupCode(image)) {
            Reject(Failure::Code);
            return 0;
        }
        std::uintptr_t resolved{};
        if (access.ResolveHandle(image, handle, resolved)) {
            if (!resolved || !Live())
                return 0;
            s.returned = 1;
            return resolved;
        }
        GuidBinding binding{};
        const auto expected = Lookup(handle, &binding);
        const auto slot = binding.storage + static_cast<std::uintptr_t>(static_cast<unsigned>(handle) >> 8) * 16;
        if (!expected || !access.OwnsHandle(expected, slot) || Lookup(handle, &binding) != expected || !Live())
            return 0;
        s.returned = 1;
        return expected;
        // Borrowed SDK pointer: no validity promise after deletion or yielding.
    }
};
} // namespace scripthookv_ce::runtime::development_pools3889
#endif
