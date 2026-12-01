#pragma once
#include "EntityPoolBuildPolicy.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
#include "DevelopmentEntityConversionCalls3889.h"
#include "../Engine/GameBuildContext.h"
#include "../Engine/GameBuildProfile3889.h"
#include <windows.h>
#include <algorithm>
#include <unordered_map>
#include "PoolCodeLifetime.h"
#include "../Engine/ComponentTypeGetter3889.h"
#define SCRIPTHOOKV_CE_POOL_BATCHED_CODE_ATTESTATION 1
#define SCRIPTHOOKV_CE_POOL_ENUMERATION_TRUST_CONTEXT 1
#define SCRIPTHOOKV_CE_POOL_CALL_ROLE_PROOF 1

namespace scripthookv_ce::runtime::development_pools3889 {
// A call-scoped execution contract, not a GTA lifetime lock. No state below
// grants ownership of an entity or keeps a pointer valid after the call/yield.
struct WaitTurn {
    const game::GameBuildContext *game{};
    HMODULE module{};
    void *fiber{};
    DWORD owner{};
    std::uint64_t turn{}, lifecycle{}, registry{};
    std::uintptr_t tls{}, script{}; // borrowed only until End; output exclusions
    bool operator==(const WaitTurn &) const = default;
};
struct WaitOperations {
    bool (*capture)(void *, WaitTurn &) noexcept {};       // full fresh WAIT/ASI admission
    bool (*current)(void *, const WaitTurn &) noexcept {}; // no retained-turn proof
    void (*fault)(void *, HMODULE) noexcept {};
    void *context{};
    void (*evidence)(void *, const WaitTurn &, Kind, int, unsigned, unsigned, Failure, bool) noexcept {};
};

struct EngineConversionCalls {
    static bool ToHandle(std::uintptr_t function, std::uintptr_t entity, int &out) noexcept {
        return CallAddressToEntity(function, entity, out);
    }
    static bool ToAddress(std::uintptr_t function, int handle, std::uintptr_t &out) noexcept {
        return CallGetEntityAddress(function, handle, out);
    }
};
// Tests substitute only the final engine transport; all Win32 reads, page/output
// checks, reference attestation, turn scoping and backend logic stay identical.
template <class Calls = EngineConversionCalls> class BasicWindowsWaitAccess final : public Access {
    const game::GameBuildContext *game;
    const WaitOperations ops;
    WaitTurn call{};
    std::uintptr_t output{}, outputEnd{}, backendAddress{};
    std::size_t backendSize{};
    bool active{}, quarantined{}, entryCaptured{};
    unsigned evidenceCalls{};
    PoolCodeReadLease codeLease;
    // Executable proof lasts only for this synchronous call and its captured
    // lifecycle token. Unobservable third-party code/mapping changes are outside
    // this candidate's trust boundary. Entity/data reads remain contained.
    std::uintptr_t conversionHelper{}, lookupHelper{};
    struct LookupStamp {
        std::uint64_t lifecycle{}, registry{}, patch{};
        bool operator==(const LookupStamp &) const = default;
    } lookupStamp{};
    bool lookupBindingValid{}, lookupRootBound{};
    LookupStamp callStamp{};
    LookupStamp LookupKey() const noexcept {
        return {call.lifecycle, call.registry, nativeValidationEpoch.load(std::memory_order_acquire)};
    }
    bool reuseReady{}, publicationReady{};
    unsigned componentBudget{};
    LONGLONG componentDeadline{};
    struct GetterBinding {
        std::uintptr_t data{};
    };
    std::unordered_map<std::uintptr_t, GetterBinding> getters;
    static constexpr unsigned Limit = 1u << 20;
    ExistingOutcome ComponentStep(std::size_t visited) noexcept {
        LARGE_INTEGER now{}, frequency{};
        if (!QueryPerformanceCounter(&now) || now.QuadPart < 0)
            return ExistingOutcome::ResourceLimit;
        if (!componentDeadline) {
            if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart < 4)
                return ExistingOutcome::ResourceLimit;
            const auto budget = frequency.QuadPart / 4;
            componentDeadline = now.QuadPart > LLONG_MAX - budget ? LLONG_MAX : now.QuadPart + budget;
        }
        if (now.QuadPart >= componentDeadline || visited >= 4096 || !componentBudget)
            return ExistingOutcome::TraversalLimit;
        --componentBudget;
        return ExistingOutcome::Found;
    }
    struct ComponentNode {
        std::uintptr_t component, next;
        bool operator==(const ComponentNode &) const = default;
    };
    template <class Proof> struct Traversal {
        std::array<Proof, 4096> proof;
        std::array<std::uintptr_t, 8192> visited{};
        unsigned count{};
        bool Insert(std::uintptr_t at) noexcept {
            // At most half full. No allocator and no quadratic visited search.
            auto i = static_cast<unsigned>((at >> 4) ^ (at >> 17)) & 8191;
            for (unsigned n = 0; n < visited.size(); ++n, i = (i + 1) & 8191) {
                if (visited[i] == at)
                    return false;
                if (!visited[i]) {
                    visited[i] = at;
                    return true;
                }
            }
            return false;
        }
    };
    static bool Span(std::uintptr_t at, std::size_t n) noexcept {
        return at && n && n <= UINTPTR_MAX - at;
    }
    static bool Overlap(std::uintptr_t a, std::size_t an, std::uintptr_t b, std::size_t bn) noexcept {
        return Span(a, an) && Span(b, bn) && a < b + bn && b < a + an;
    }
    static bool Readable(DWORD p) noexcept {
        if (p & (PAGE_GUARD | PAGE_NOACCESS))
            return false;
        switch (p & 255) {
        case PAGE_READONLY:
        case PAGE_READWRITE:
        case PAGE_WRITECOPY:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            return true;
        default:
            return false;
        }
    }
    static SIZE_T Query(const void *at, MEMORY_BASIC_INFORMATION *info) noexcept {

        const auto result = VirtualQuery(at, info, sizeof *info);

        return result;
    }
    static bool ReadMemory(std::uintptr_t at, void *out, std::size_t n) noexcept {
        SIZE_T copied{};

        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(at), out, n, &copied) &&
               copied == n;
    }
    bool Capture(WaitTurn &turn) const noexcept {

        return ops.capture(ops.context, turn);
    }
    bool CurrentToken(const WaitTurn &turn) const noexcept {

        return ops.current(ops.context, turn);
    }
    enum class Pages {
        Read,
        Heap,
        Code,
        CodeRead,
        Output
    };
    struct RoleRegion {
        std::uintptr_t begin{}, end{};
        Pages role{};
    };
    // Mapping classification only, never mutable contents or entity identity.
    // Separate roles cannot authorize one another. Overflow falls back to a
    // fresh query, never broadens a span or evicts a still-needed identity.
    mutable std::array<RoleRegion, 128> roleRegions{};
    mutable unsigned roleCount{};
    bool Range(std::uintptr_t at, std::size_t n, Pages role) const noexcept {
        if (!Span(at, n))
            return false;
        const bool cache = active && callStamp == LookupKey() && role != Pages::Code && role != Pages::CodeRead;
        const auto end = at + n;
        for (auto cursor = at; cursor < end;) {
            bool found{};
            if (cache)
                for (unsigned i = 0; i < roleCount; ++i) {
                    const auto &r = roleRegions[i];
                    if (r.role == role && cursor >= r.begin && cursor < r.end) {
                        cursor = (std::min)(end, r.end);
                        found = true;
                        break;
                    }
                }
            if (found)
                continue;
            MEMORY_BASIC_INFORMATION p{};
            if (!Query(reinterpret_cast<void *>(cursor), &p) || p.State != MEM_COMMIT ||
                (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
                return false;
            const auto region = reinterpret_cast<std::uintptr_t>(p.BaseAddress);
            if (!Span(region, p.RegionSize) || cursor < region)
                return false;
            const auto protection = p.Protect & 255;
            const bool executable = protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
                                    protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            if (cursor >= game->base && cursor - game->base < game::legacy3889::ImageSize &&
                (p.Type != MEM_IMAGE || reinterpret_cast<std::uintptr_t>(p.AllocationBase) != game->base))
                return false;
            if (role == Pages::Code || role == Pages::CodeRead) {
                if (!executable || p.Type != MEM_IMAGE ||
                    reinterpret_cast<std::uintptr_t>(p.AllocationBase) != game->base)
                    return false;
                if (role == Pages::CodeRead && !Readable(p.Protect))
                    return false;
            } else {
                if (!Readable(p.Protect))
                    return false;
                if (role == Pages::Heap && (p.Type != MEM_PRIVATE || executable))
                    return false;
                if (role == Pages::Output &&
                    (executable || (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY) ||
                     (p.Type == MEM_IMAGE && p.AllocationBase != call.module)))
                    return false;
            }
            const auto next = (std::min)(end, region + p.RegionSize);
            if (next <= cursor)
                return false;
            if (cache && roleCount < roleRegions.size())
                roleRegions[roleCount++] = {region, region + p.RegionSize, role};
            cursor = next;
        }
        return true;
    }
    bool Copy(std::uintptr_t at, void *out, std::size_t n, Pages role = Pages::Read) const noexcept {
        return out && Range(at, n, role) && ReadMemory(at, out, n);
    }
    template <class T> bool Copy(std::uintptr_t at, T &out) const noexcept {
        return Copy(at, &out, sizeof out);
    }
    struct MemorySpan {
        std::uintptr_t at;
        std::size_t bytes;
    };
    template <std::size_t N> bool ConversionMemory(const MemorySpan (&spans)[N]) const noexcept {
        // Fresh semantic frontier values are supplied by the backend. Only the
        // enclosing PRIVATE/non-executable mapping proof is reused in this call.
        for (const auto &s : spans) {
            if (!Span(s.at, s.bytes) || (output && Overlap(s.at, s.bytes, output, outputEnd - output)))
                return false;
            if (Overlap(s.at, s.bytes, game->base, game::legacy3889::ImageSize) || !Range(s.at, s.bytes, Pages::Heap))
                return false;
        }
        return true;
    }
    template <std::size_t N> bool ConversionAccessible(const MemorySpan (&spans)[N]) const noexcept {
        // A cached mapping cannot make an engine argument accessible. Probe the
        // exact imminent frontier, including direct provider callers that did
        // not just run the backend's checked metadata reads. No writes/probes
        // through raw pointers; RPM preserves an unconsumed guard on rejection.
        std::array<unsigned char, profile::ObjectSubtypeOffset + 1> bytes{};
        for (const auto &span : spans) {
            if (span.bytes > bytes.size() || !ReadMemory(span.at, bytes.data(), span.bytes)) {
                roleCount = 0;
                return false;
            }
        }
        return true;
    }
    bool ImageSlot(std::uintptr_t rva, std::uintptr_t &value) const noexcept {
        // Range(Read) already enforces GTA image allocation for these RVAs.
        return rva < game::legacy3889::ImageSize && Copy(game->base + rva, value);
    }
    bool ClearOf(std::uintptr_t at, std::size_t n, std::uintptr_t buffer, std::size_t bytes) const noexcept {
        return Span(at, n) && !Overlap(at, n, buffer, bytes);
    }
    // Protect every known category's header/storage/occupancy and the GUID pool,
    // even if the requested category differs. This is bounded metadata reading,
    // never a memory scan. Unknown caller heap ownership is not provable here.
    bool ClearOfPools(std::uintptr_t buffer, std::size_t bytes) const noexcept {
        for (const auto rva : {profile::Guid, profile::Peds, profile::Objects, profile::Pickups, profile::Vehicles}) {
            std::uintptr_t ptr{};
            if (!ImageSlot(rva, ptr))
                return false;
            if (!ptr)
                continue;
            if (rva == profile::Vehicles) {
                if (!ClearOf(ptr, 8, buffer, bytes) || !Copy(ptr, &ptr, sizeof ptr, Pages::Heap))
                    return false;
                if (!ptr)
                    continue;
                struct VehicleDescriptor {
                    std::uintptr_t storage;
                    std::uint64_t count;
                    unsigned char padding[32];
                    std::uintptr_t flags;
                } h{};
                static_assert(sizeof h == 0x38 && offsetof(VehicleDescriptor, flags) == 0x30);
                // One fresh private-role validation/copy of the existing
                // descriptor, rather than three independently queried scalars.
                if (!ClearOf(ptr, sizeof h, buffer, bytes) || !Copy(ptr, &h, sizeof h, Pages::Heap) || h.count > Limit)
                    return false;
                if (h.count && (!ClearOf(h.storage, static_cast<std::size_t>(h.count) * 8, buffer, bytes) ||
                                !ClearOf(h.flags, static_cast<std::size_t>((h.count + 31) / 32) * 4, buffer, bytes)))
                    return false;
            } else {
                profile::SlotHeader h{};
                if (!ClearOf(ptr, sizeof h, buffer, bytes) || !Copy(ptr, &h, sizeof h, Pages::Heap) ||
                    h.capacity > Limit)
                    return false;
                const auto stride = rva == profile::Guid      ? 16
                                    : rva == profile::Peds    ? profile::PedStride
                                    : rva == profile::Objects ? profile::ObjectStride
                                                              : profile::PickupStride;
                if (h.capacity && (h.stride != stride ||
                                   !ClearOf(h.storage, static_cast<std::size_t>(h.capacity) * stride, buffer, bytes) ||
                                   !ClearOf(h.flags, h.capacity, buffer, bytes)))
                    return false;
            }
        }
        return true;
    }
    template <std::size_t N> bool Code(std::uintptr_t rva, const unsigned char (&bytes)[N]) noexcept {
        unsigned char actual[N]{};
        return ReadCode(game->base + rva, actual, N) && std::memcmp(actual, bytes, N) == 0;
    }
    template <class Expected> bool CodeBytes(std::uintptr_t rva, const Expected &expected) noexcept {
        std::array<unsigned char, sizeof expected> bytes{};
        const auto at = game->base + rva;
        const auto n = std::size(expected);
        return n && game->ContainsCode(at) && game->ContainsCode(at + n - 1) &&
               ReadBounded(at, bytes.data(), n, at, n) && std::memcmp(bytes.data(), std::data(expected), n) == 0;
    }
    bool AttestCode(MemorySpan *spans, std::size_t count) noexcept {
        // Fresh FINAL code mapping attestation after checked byte copies.
        // Sorted sites in the same region share one query. The result belongs
        // to the synchronous call/epoch under codeLease, never to an entity.
        if (!count)
            return false;
        std::sort(spans, spans + count, [](const auto &a, const auto &b) { return a.at < b.at; });
        if (!Current())
            return false;
        MEMORY_BASIC_INFORMATION p{};
        std::uintptr_t region{}, regionEnd{};
        for (std::size_t i = 0; i < count; ++i) {
            const auto &span = spans[i];
            if (!Span(span.at, span.bytes))
                return false;
            const auto end = span.at + span.bytes;
            for (auto at = span.at; at < end;) {
                if (at < region || at >= regionEnd) {
                    if (!Query(reinterpret_cast<void *>(at), &p))
                        return false;
                    const auto base = reinterpret_cast<std::uintptr_t>(p.BaseAddress);
                    const auto protect = p.Protect & 255;
                    const bool executable = protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
                                            protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
                    if (p.State != MEM_COMMIT || p.Type != MEM_IMAGE ||
                        reinterpret_cast<std::uintptr_t>(p.AllocationBase) != game->base || !executable ||
                        !Readable(p.Protect) || !Span(base, p.RegionSize) || at < base || at - base >= p.RegionSize)
                        return false;
                    region = base;
                    regionEnd = base + p.RegionSize;
                }
                const auto next = (std::min)(end, regionEnd);
                if (next <= at)
                    return false;
                at = next;
            }
        }
        return Current(); // revocation during a query must win before helper entry
    }
    bool ConversionCode() noexcept {
        return conversionHelper == game->base + profile::CreateGuid && Current();
    }
    void Fault() noexcept {
        if (quarantined)
            return;

        quarantined = true;
        const auto faultModule = call.module;
        if (ops.fault)
            ops.fault(ops.context, faultModule); // no retry; SEH cannot undo GTA allocation
    }
    static bool Store(int *pointer, int value) noexcept {
        __try {
            *pointer = value;
            return true;
        } __except (NativeFaultFilter(GetExceptionCode())) {
            return false;
        }
    }
    bool BeginCall(bool lookup) noexcept {

        entryCaptured = false;
        if (active || quarantined || !game || !game->base || game->build != 3889 || !ops.capture || !ops.current)
            return false;
        if (!codeLease.Acquire())
            return false;
        WaitTurn fresh{};
        // Capture already performs the complete fresh admission. Calling
        // WaitContext here first duplicated that expensive capture immediately,
        // without any intervening engine call. Keep every token/current check.
        if (!Capture(fresh) || fresh.game != game || !fresh.turn || !fresh.module || !fresh.fiber ||
            fresh.owner != GetCurrentThreadId() || !CurrentToken(fresh)) {
            codeLease.Release();
            return false;
        }

        entryCaptured = true;
        call = fresh;
        active = true;
        callStamp = LookupKey();
        roleCount = 0;
        // Pure reverse lookup executes no GTA helper. Reuse its code/layout
        // binding until an observed lifecycle/resolver/checked-write change;
        // all entity, generation and ownership data is still copied freshly.
        if (lookup && lookupBindingValid && lookupStamp == LookupKey()) {
            // Enumeration proves code only. Bind the fixed image global lazily
            // on the first public lookup, not on every unrelated enumeration.
            if (!lookupRootBound && !Range(game->base + profile::Guid, sizeof(std::uintptr_t), Pages::Read)) {
                End();
                return false;
            }
            lookupRootBound = true;
            lookupHelper = game->base + profile::GenerationLookup;
            componentBudget = 65536;
            if (!Current()) {
                End();
                return false;
            }
            return true;
        }
        lookupBindingValid = false;
        lookupRootBound = false;
        MemorySpan codeSpans[std::size(profile::References) + std::size(profile::StrideReferences) + 6]{};
        unsigned codeCount{};
        const auto reference = [&](const auto &ref) {
            if (!CodeBytes(ref.site, ref.bytes))
                return false;
            codeSpans[codeCount++] = {game->base + ref.site, ref.bytes.size()};
            return true;
        };
        for (const auto &ref : profile::References) {
            if (lookup && ref.target != profile::Guid && ref.target != profile::GuidVtable)
                continue;
            if (!reference(ref)) {
                End();
                return false;
            }
        }
        if (!lookup)
            for (const auto &ref : profile::StrideReferences)
                if (!reference(ref)) {
                    End();
                    return false;
                }
        if (lookup) {
            // This is the fixed address of a global IN the retained main GTA
            // image, never its mutable pointer value. Allocation identity is
            // part of the lifecycle binding; RPM still checks accessibility
            // and copies the pointer afresh on EVERY lookup. Unobservable
            // third-party module remapping remains outside the trust boundary.
            if (!Range(game->base + profile::Guid, sizeof(std::uintptr_t), Pages::Read)) {
                End();
                return false;
            }
            if (!CodeBytes(profile::GenerationLookup, profile::GenerationLookupBytes)) {
                End();
                return false;
            }
            codeSpans[codeCount++] = {game->base + profile::GenerationLookup, sizeof profile::GenerationLookupBytes};
        } else {
            const auto helper = [&](std::uintptr_t rva, const auto &bytes) {
                if (!CodeBytes(rva, bytes))
                    return false;
                codeSpans[codeCount++] = {game->base + rva, std::size(bytes)};
                return true;
            };
            if (!helper(profile::CreateGuid, profile::CreateGuidBytes) ||
                !helper(profile::GenerationLookup, profile::GenerationLookupBytes) ||
                !helper(profile::Allocator, profile::AllocatorBytes) ||
                !helper(profile::ComponentLookup, profile::ComponentLookupBytes) ||
                !helper(profile::ComponentLookupBody, profile::ComponentLookupBodyBytes) ||
                !helper(profile::GuidType, profile::GuidTypeBytes)) {
                End();
                return false;
            }
        }
        if (!AttestCode(codeSpans, codeCount)) {
            End();
            return false;
        }
        if (!lookup) {
            // Retain the data role proof formerly established by
            // EnumerationCode. A code-site proof does not classify its global.
            std::uint32_t type{};
            if (!Copy(game->base + profile::GuidTypeId, type)) {
                End();
                return false;
            }
        }
        lookupHelper = lookup ? game->base + profile::GenerationLookup : 0;
        if (lookup) {
            lookupStamp = LookupKey();
            lookupBindingValid = lookupRootBound = true;
        } else {
            conversionHelper = game->base + profile::CreateGuid;
            reuseReady = true;
            lookupStamp = LookupKey();
            lookupBindingValid = true;
        }
        componentBudget = 65536;

        return true;
    }

  public:
    bool ValidateBinding() noexcept {
        lookupBindingValid = false;
        if (!game || game->build != 3889 || !game->base || game->base > UINTPTR_MAX - game::legacy3889::ImageSize)
            return false;
        const auto verify = [&](std::uintptr_t rva, const auto &expected) {
            std::array<unsigned char, sizeof expected> bytes{};
            const auto n = std::size(expected);
            return n && game->ContainsCode(game->base + rva) && game->ContainsCode(game->base + rva + n - 1) &&
                   Copy(game->base + rva, bytes.data(), n, Pages::CodeRead) &&
                   !std::memcmp(bytes.data(), std::data(expected), n);
        };
        for (const auto &ref : profile::References)
            if (!verify(ref.site, ref.bytes))
                return false;
        for (const auto &ref : profile::StrideReferences)
            if (!verify(ref.site, ref.bytes))
                return false;
        return verify(profile::CreateGuid, profile::CreateGuidBytes) &&
               verify(profile::Allocator, profile::AllocatorBytes) &&
               verify(profile::GenerationLookup, profile::GenerationLookupBytes) &&
               verify(profile::ComponentLookup, profile::ComponentLookupBytes) &&
               verify(profile::ComponentLookupBody, profile::ComponentLookupBodyBytes) &&
               verify(profile::GuidType, profile::GuidTypeBytes);
    }
    bool LookupCode(std::uintptr_t base) noexcept override {
        return Current() && lookupHelper == base + profile::GenerationLookup;
    }
    bool EnumerationCode(std::uintptr_t base) noexcept override {
        return base == game->base && conversionHelper == base + profile::CreateGuid && reuseReady && Current();
    }
    bool AuditMemory(std::uintptr_t storage, std::size_t bytes, std::uintptr_t flags,
                     std::size_t count) noexcept override {
        MemorySpan spans[]{{storage, bytes}, {flags, count}};
        if (spans[1].at < spans[0].at)
            std::swap(spans[0], spans[1]);
        return Current() && ConversionMemory(spans) && Current();
    }
    bool FinishAuditMemory(std::uintptr_t storage, std::size_t bytes, std::uintptr_t flags,
                           std::size_t count) noexcept override {
        // Free-chain copies precede any mutating helper. Preserve a fresh FINAL
        // role check here, including readable->executable changes during audit.
        unsigned kept{};
        for (unsigned i = 0; i < roleCount; ++i)
            if (roleRegions[i].role != Pages::Heap)
                roleRegions[kept++] = roleRegions[i];
        roleCount = kept;
        return AuditMemory(storage, bytes, flags, count);
    }
    BasicWindowsWaitAccess(const game::GameBuildContext *buildContext, WaitOperations operations) noexcept
        : game(buildContext), ops(operations) {}
    void ProtectBackend(const void *at, std::size_t n) noexcept {
        backendAddress = reinterpret_cast<std::uintptr_t>(at);
        backendSize = n;
    }
    bool Ready() noexcept {
        return WaitContext();
    }
    void ConversionFailed() noexcept override {
        Fault();
    }
    bool WaitContext() noexcept override {

        WaitTurn fresh{};
        return !quarantined && game && game->base && game->build == 3889 && ops.capture && ops.current &&
               Capture(fresh) && fresh.game == game && fresh.owner == GetCurrentThreadId() && fresh.module &&
               fresh.fiber && fresh.turn && (!active || fresh == call) && CurrentToken(fresh);
    }
    bool Begin() noexcept override {
        return BeginCall(false);
    }
    bool BeginLookup() noexcept override {
        return BeginCall(true);
    }
    Failure BeginEntry(bool lookup) noexcept override {
        return BeginCall(lookup) ? Failure::None : entryCaptured ? Failure::Lifetime : Failure::Context;
    }
    bool OutputAdmission() noexcept override {
        return publicationReady && Current();
    }
    bool Current() noexcept override {

        const bool ok = active && !quarantined && call.owner == GetCurrentThreadId() && callStamp == LookupKey() &&
                        ops.current && ops.current(ops.context, call);
        if (!ok)
            roleCount = 0;
        return ok;
    }
    void End() noexcept override {
        roleCount = 0;
        output = outputEnd = conversionHelper = lookupHelper = 0;
        reuseReady = publicationReady = false;
        getters.clear();
        componentBudget = 0;
        componentDeadline = 0;
        call = {};
        active = false;
        codeLease.Release();
    }
    void EnumerationEvidence(Kind kind, int returned, unsigned reused, unsigned allocated,
                             Failure failure) noexcept override {
        // At most sixteen aggregate records, no per-entity logging or pointer
        // retention. Emitted while the original call token is still active.
        if (evidenceCalls >= 16)
            return;
        ++evidenceCalls;
        if (ops.evidence)
            ops.evidence(ops.context, call, kind, returned, reused, allocated, failure, Current());
    }
    bool Read(std::uintptr_t at, void *out, std::size_t n) noexcept override {
        return Current() && Copy(at, out, n);
    }
    bool ReadHeap(std::uintptr_t at, void *out, std::size_t n) noexcept override {
        return Current() && (!output || !Overlap(at, n, output, outputEnd - output)) && Copy(at, out, n, Pages::Heap);
    }
    bool ReadCode(std::uintptr_t at, void *out, std::size_t n) noexcept override {
        return Current() && Span(at, n) && game->ContainsCode(at) && game->ContainsCode(at + n - 1) &&
               Copy(at, out, n, Pages::CodeRead);
    }
    bool ReadBounded(std::uintptr_t at, void *out, std::size_t n, std::uintptr_t base,
                     std::size_t bytes) noexcept override {
        // Bounds came from fresh entry attestation, not a lifetime lease or a
        // permission cache. RPM performs a fresh kernel access check on EVERY
        // read, including noaccess/guard/unmapped failures without direct SEH
        // loads. Header/root/occupancy/generation CONTENT is never cached.
        if (!Current() || !out || !Span(base, bytes) || at < base || !n || n > bytes || at - base > bytes - n)
            return false;
        return ReadMemory(at, out, n) && Current();
    }
    bool HeapRange(std::uintptr_t at, std::size_t n) noexcept override {
        return Current() && (!output || !Overlap(at, n, output, outputEnd - output)) && Range(at, n, Pages::Heap);
    }
    bool Executable(std::uintptr_t at, std::size_t n) noexcept override {
        return Current() && Span(at, n) && game->ContainsCode(at) && game->ContainsCode(at + n - 1) &&
               Range(at, n, Pages::Code);
    }
    bool Writable(int *pointer, std::size_t n) noexcept override {
        const auto at = reinterpret_cast<std::uintptr_t>(pointer);
        if (!Current() || at % alignof(int) || n > static_cast<std::size_t>(Limit) * sizeof(int) ||
            !Range(at, n, Pages::Output) || Overlap(at, n, game->base, game::legacy3889::ImageSize) ||
            Overlap(at, n, reinterpret_cast<std::uintptr_t>(this), sizeof *this) ||
            Overlap(at, n, backendAddress, backendSize) || Overlap(at, n, call.tls, game::legacy3889::TlsFlag + 1) ||
            Overlap(at, n, call.script, sizeof(game::legacy3889::ScriptThreadHeader)) || !ClearOfPools(at, n))
            return false;
        output = at;
        outputEnd = at + n;
        return true;
    }
    bool Write(int *pointer, int value) noexcept override {
        const auto at = reinterpret_cast<std::uintptr_t>(pointer);
        int probe{};
        return Current() && output && at >= output && at <= outputEnd - sizeof(int) && at % alignof(int) == 0 &&
               Range(at, sizeof(int), Pages::Output) && ReadMemory(at, &probe, sizeof probe) && Current() &&
               Store(pointer, value);
    }
    bool ToHandle(std::uintptr_t function, std::uintptr_t entity, int &result) noexcept override {
        result = 0;
        if (!WaitContext() || !Current() || function != game->base + profile::CreateGuid ||
            !HeapRange(entity, profile::ObjectSubtypeOffset + 1) ||
            !Code(profile::CreateGuid, profile::CreateGuidBytes) || !Code(profile::Allocator, profile::AllocatorBytes))
            return false;
        if (!Calls::ToHandle(function, entity, result)) {
            Fault();
            return false;
        }
        return Current();
    }
    bool ToHandleForPool(std::uintptr_t function, std::uintptr_t entity, std::uintptr_t header, std::uintptr_t slot,
                         std::uintptr_t flag, int &result) noexcept override {
        return ConvertForPool(function, entity, header, slot, flag, result) == ConversionOutcome::Succeeded;
    }
    bool OwnsHandle(std::uintptr_t entity, std::uintptr_t slot) noexcept override {
        // Common shape: the GUID component is the head node. Copies remain
        // kernel checked; a final private-role audit covers entity and node.
        // No type getter/code query is needed to prove exact slot membership.
        using Node = ComponentNode;
        std::uintptr_t head{}, fresh{};
        Node node{}, again{};
        if (!ReadBounded(entity + profile::EntityComponentsOffset, &head, sizeof head, entity, 32) || !head ||
            !ReadBounded(head, &node, sizeof node, head, sizeof node))
            return false;
        if (node.component == slot) {
            MemorySpan spans[]{{entity, 32}, {head, sizeof node}};
            return ReadBounded(entity + profile::EntityComponentsOffset, &fresh, sizeof fresh, entity, 32) &&
                   fresh == head && ReadBounded(head, &again, sizeof again, head, sizeof again) && again == node &&
                   ConversionMemory(spans) && Current();
        }
        // Reverse lookup needs membership, not first-match type semantics. It
        // can follow verified node links past unrelated/unknown getter shapes
        // without invoking or interpreting those getters.
        {
            struct Proof {
                std::uintptr_t at;
                Node node;
            };
            Traversal<Proof> walk;
            for (auto at = head; at;) {
                if (ComponentStep(walk.count) != ExistingOutcome::Found || !walk.Insert(at) ||
                    !ReadHeap(at, &node, sizeof node))
                    return false;
                walk.proof[walk.count++] = {at, node};
                if (node.component == slot) {
                    if (!ReadBounded(entity + profile::EntityComponentsOffset, &fresh, sizeof fresh, entity, 32) ||
                        fresh != head || !HeapRange(entity, 32))
                        return false;
                    for (unsigned i = 0; i < walk.count; ++i) {
                        const auto &p = walk.proof[i];
                        if (!ReadHeap(p.at, &again, sizeof again) || again != p.node)
                            return false;
                    }
                    return Current();
                }
                at = node.next;
            }
            return false;
        }
    }
    bool ResolveHandle(std::uintptr_t base, int handle, std::uintptr_t &result) noexcept override {
        result = 0;
        if (base != game->base || handle <= 0 || !LookupCode(base))
            return true;
        // No engine calls occur here. Copy only the selected GUID and prove
        // its actual component ownership, then audit all private roles in ONE
        // batch. Repeating VirtualQuery on the same large heap region for the
        // header, full arrays, entity and node provides no distinct role proof.
        // RPM remains fresh for EVERY copy; no data-role proof survives End().
        const auto root = base + profile::Guid;
        std::uintptr_t header{};
        profile::SlotHeader h{};
        if (!ReadBounded(root, &header, sizeof header, root, sizeof header) ||
            !ReadBounded(header, &h, sizeof h, header, sizeof h) || !h.storage || !h.flags || !h.capacity ||
            h.capacity > Limit || h.stride != 16 || (h.used & profile::UsedMask) > h.capacity ||
            !Span(h.storage, static_cast<std::size_t>(h.capacity) * 16) || !Span(h.flags, h.capacity) ||
            Overlap(h.storage, static_cast<std::size_t>(h.capacity) * 16, h.flags, h.capacity) ||
            Overlap(header, sizeof h, h.storage, static_cast<std::size_t>(h.capacity) * 16) ||
            Overlap(header, sizeof h, h.flags, h.capacity))
            return true;
        const auto index = static_cast<unsigned>(handle) >> 8;
        const auto generation = static_cast<unsigned char>(handle);
        if (index >= h.capacity || !(generation & profile::GenerationMask) || (generation & profile::VacancyMask))
            return true;
        const auto flag = h.flags + index, slotAt = h.storage + static_cast<std::uintptr_t>(index) * 16;
        struct Slot {
            std::uintptr_t vtable{}, entity{};
            bool operator==(const Slot &) const = default;
        } slot{}, again{};
        unsigned char tag{};
        if (!ReadBounded(flag, &tag, 1, h.flags, h.capacity) || tag != generation ||
            !ReadBounded(slotAt, &slot, sizeof slot, h.storage, static_cast<std::size_t>(h.capacity) * 16) ||
            slot.vtable != base + profile::GuidVtable || !slot.entity)
            return true;
        struct Node {
            std::uintptr_t component{}, next{};
            bool operator==(const Node &) const = default;
        } node{}, freshNode{};
        std::uintptr_t head{}, freshHead{};
        if (!Span(slot.entity, 32) ||
            !ReadBounded(slot.entity + profile::EntityComponentsOffset, &head, sizeof head, slot.entity, 32) ||
            !ReadBounded(head, &node, sizeof node, head, sizeof node))
            return true;
        if (node.component == slotAt) {
            MemorySpan spans[]{
                {header, sizeof h}, {flag, 1}, {slotAt, sizeof slot}, {slot.entity, 32}, {head, sizeof node}};
            // VirtualQuery describes the homogeneous run FORWARD from the
            // queried page. Audit lower addresses first so that a later lower
            // flag/slot query does not repeat an already-audited upper header.
            // Same roles/spans, same call lifetime and final fresh RPM checks.
            std::sort(spans, spans + std::size(spans), [](const auto &a, const auto &b) { return a.at < b.at; });
            if (!ConversionMemory(spans) ||
                !ReadBounded(slot.entity + profile::EntityComponentsOffset, &freshHead, sizeof freshHead, slot.entity,
                             32) ||
                freshHead != head || !ReadBounded(head, &freshNode, sizeof freshNode, head, sizeof freshNode) ||
                freshNode != node)
                return true;
        } else {
            // Preserve the existing bounded cycle-safe non-head membership
            // proof; unknown type getters are not needed for reverse lookup.
            MemorySpan spans[]{{header, sizeof h}, {flag, 1}, {slotAt, sizeof slot}};
            std::sort(spans, spans + std::size(spans), [](const auto &a, const auto &b) { return a.at < b.at; });
            if (!OwnsHandle(slot.entity, slotAt) || !ConversionMemory(spans))
                return true;
        }
        // The fixed image-global address was proven by the lifecycle binding;
        // its mutable POINTER VALUE is never cached. Re-read
        // root/header/generation/slot AFTER all mapping queries and ownership
        // checks so a mutation observed at those boundaries cannot publish an
        // old handle. There is still no atomic engine destruction lease.
        profile::SlotHeader fresh{};
        std::uintptr_t latest{};
        if (!ReadBounded(root, &latest, sizeof latest, root, sizeof latest) || latest != header ||
            !ReadBounded(header, &fresh, sizeof fresh, header, sizeof fresh) || fresh.storage != h.storage ||
            fresh.flags != h.flags || fresh.capacity != h.capacity || fresh.stride != h.stride ||
            (fresh.used & profile::UsedMask) > fresh.capacity || !ReadBounded(flag, &tag, 1, h.flags, h.capacity) ||
            tag != generation ||
            !ReadBounded(slotAt, &again, sizeof again, h.storage, static_cast<std::size_t>(h.capacity) * 16) ||
            again != slot || !Current())
            return true;
        result = slot.entity;
        return true;
    }
    ExistingOutcome ExistingGuidComponent(std::uintptr_t entity, std::uintptr_t &component) noexcept override {
        publicationReady = false;
        component = 0;
        if (!Current())
            return ExistingOutcome::ContextRejected;
        const auto entityRead = [&](std::size_t offset, auto &out) {
            return ReadBounded(entity + offset, &out, sizeof out, entity, profile::ObjectSubtypeOffset + 1);
        };
        std::uintptr_t head{};
        if (!entityRead(profile::EntityComponentsOffset, head))
            return ExistingOutcome::Failed;
        if (!head)
            return ExistingOutcome::Unavailable;
        if (!WaitContext())
            return ExistingOutcome::ContextRejected;
        publicationReady = true; // read-only path: no engine call follows this capture
        try {
            if (!reuseReady) {
                if (!CodeBytes(profile::ComponentLookup, profile::ComponentLookupBytes) ||
                    !CodeBytes(profile::ComponentLookupBody, profile::ComponentLookupBodyBytes) ||
                    !CodeBytes(profile::GuidType, profile::GuidTypeBytes))
                    return ExistingOutcome::BindingRejected;
                MemorySpan spans[]{
                    {game->base + profile::ComponentLookup, sizeof profile::ComponentLookupBytes},
                    {game->base + profile::ComponentLookupBody, sizeof profile::ComponentLookupBodyBytes},
                    {game->base + profile::GuidType, sizeof profile::GuidTypeBytes}};
                std::uint32_t type{};
                if (!AttestCode(spans, std::size(spans)) || !Copy(game->base + profile::GuidTypeId, type))
                    return ExistingOutcome::BindingRejected;
                reuseReady = true;
            }
            std::uint32_t wanted{}, bits{};
            if (!ReadBounded(game->base + profile::GuidTypeId, &wanted, sizeof wanted, game->base + profile::GuidTypeId,
                             sizeof wanted))
                return ExistingOutcome::Failed;
            if (wanted < 32) {
                if (!entityRead(profile::EntityComponentBitsOffset, bits))
                    return ExistingOutcome::Failed;
                if (!(bits & (1u << wanted)))
                    return ExistingOutcome::Unavailable;
            }
            // The recovered engine uses an ordinary singly-linked first-match
            // walk, not a 256-node array. Budgets below are explicit resource
            // limits, never reported as engine GUID exhaustion. O(n) cycle
            // detection and total per-enumeration work are both bounded.
            constexpr unsigned NodeBudget = 4096;
            using Node = ComponentNode;
            struct Proof {
                std::uintptr_t at, vtable, getter, data;
                Node node;
                std::uint32_t type;
            };
            Traversal<Proof> walk;
            for (auto at = head; at;) {
                const auto budget = ComponentStep(walk.count);
                if (budget != ExistingOutcome::Found)
                    return budget;
                if (!walk.Insert(at))
                    return ExistingOutcome::Failed;
                auto &p = walk.proof[walk.count++];
                p = {};
                p.at = at;
                if (!ReadHeap(at, &p.node, sizeof p.node) || !p.node.component ||
                    !ReadHeap(p.node.component, &p.vtable, sizeof p.vtable) || !Span(p.vtable, 32) ||
                    p.vtable < game->base || p.vtable - game->base > game::legacy3889::ImageSize - 32 ||
                    !ReadBounded(p.vtable + profile::ComponentTypeMethodOffset, &p.getter, sizeof p.getter, p.vtable,
                                 32))
                    return ExistingOutcome::Failed;
                p.data = p.getter == game->base + profile::GuidType ? game->base + profile::GuidTypeId : 0;
                auto leaf = getters.find(p.getter);
                if (!p.data && leaf == getters.end()) {
                    if (getters.size() == NodeBudget)
                        return ExistingOutcome::ResourceLimit;
                    std::array<unsigned char, 7> code{};
                    std::uintptr_t data{};
                    if (!ReadCode(p.getter, code.data(), code.size()))
                        return ExistingOutcome::Failed;
                    if (!profile::DecodeComponentTypeGetter(code, p.getter, game->base, game::legacy3889::ImageSize,
                                                            data))
                        return ExistingOutcome::Unsupported;
                    MemorySpan span{p.getter, code.size()};
                    std::uint32_t value{};
                    if (!AttestCode(&span, 1) || !Copy(data, value))
                        return ExistingOutcome::Failed;
                    leaf = getters.emplace(p.getter, GetterBinding{data}).first;
                }
                if (!p.data)
                    p.data = leaf->second.data;
                if (!ReadBounded(p.data, &p.type, sizeof p.type, p.data, sizeof p.type))
                    return ExistingOutcome::Failed;
                if (p.type == wanted) {
                    if (p.vtable != game->base + profile::GuidVtable || p.getter != game->base + profile::GuidType ||
                        p.data != game->base + profile::GuidTypeId)
                        return ExistingOutcome::Failed;
                    component = p.node.component;
                    break;
                }
                at = p.node.next;
            }
            if (!component)
                return ExistingOutcome::Unavailable;
            std::uint32_t freshType{}, freshBits{};
            std::uintptr_t freshHead{};
            if (!HeapRange(entity, profile::ObjectSubtypeOffset + 1) ||
                !ReadBounded(game->base + profile::GuidTypeId, &freshType, sizeof freshType,
                             game->base + profile::GuidTypeId, sizeof freshType) ||
                freshType != wanted || !entityRead(profile::EntityComponentsOffset, freshHead) || freshHead != head ||
                (wanted < 32 &&
                 (!entityRead(profile::EntityComponentBitsOffset, freshBits) || !(freshBits & (1u << wanted)))))
                return ExistingOutcome::Failed;
            for (unsigned i = 0; i < walk.count; ++i) {
                const auto &p = walk.proof[i];
                Node node{};
                std::uintptr_t vtable{}, getter{};
                std::uint32_t type{};
                if (!ReadHeap(p.at, &node, sizeof node) || node != p.node ||
                    !ReadHeap(node.component, &vtable, sizeof vtable) || vtable != p.vtable ||
                    !ReadBounded(vtable + profile::ComponentTypeMethodOffset, &getter, sizeof getter, vtable, 32) ||
                    getter != p.getter || !ReadBounded(p.data, &type, sizeof type, p.data, sizeof type) ||
                    type != p.type)
                    return ExistingOutcome::Failed;
            }
            return Current() ? ExistingOutcome::Found : ExistingOutcome::ContextRejected;
        } catch (const std::bad_alloc &) {
            component = 0;
            return ExistingOutcome::ResourceLimit;
        }
    }
    ConversionOutcome ConvertForPool(std::uintptr_t function, std::uintptr_t entity, std::uintptr_t header,
                                     std::uintptr_t slot, std::uintptr_t flag, int &result) noexcept override {

        result = 0;
        publicationReady = false;
        if (!active || !WaitContext())
            return ConversionOutcome::ContextRejected;
        const MemorySpan spans[]{
            {header, sizeof(profile::SlotHeader)}, {slot, 16}, {flag, 1}, {entity, profile::ObjectSubtypeOffset + 1}};
        if (function != game->base + profile::CreateGuid || !ConversionMemory(spans) || !ConversionAccessible(spans) ||
            (!conversionHelper && !EnumerationCode(game->base)) || !ConversionCode())
            return ConversionOutcome::Failed;
        bool converted{};
        {

            converted = Calls::ToHandle(conversionHelper, entity, result);
        }
        if (!converted) {
            Fault();
            return ConversionOutcome::Failed;
        }
        // Current() alone does not re-read TLS/Story. Preserve the complete
        // post-mutation capture here; output consumes it after fresh slot checks.
        publicationReady = WaitContext() && Current();
        return publicationReady ? ConversionOutcome::Succeeded : ConversionOutcome::Failed;
    }
    bool ToAddress(std::uintptr_t function, int handle, std::uintptr_t &result) noexcept override {
        result = 0;
        if (!WaitContext() || !Current() || function != game->base + profile::GenerationLookup ||
            !Code(profile::GenerationLookup, profile::GenerationLookupBytes))
            return false;
        if (!Calls::ToAddress(function, handle, result)) {
            Fault();
            return false;
        }
        return Current();
    }
};
using WindowsWaitAccess = BasicWindowsWaitAccess<>;
} // namespace scripthookv_ce::runtime::development_pools3889
#endif
