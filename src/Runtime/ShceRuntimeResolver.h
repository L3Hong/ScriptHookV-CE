#pragma once

#include "NativeTranslation.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace scripthookv_ce::runtime::shce {

inline constexpr std::uint32_t kMagic = 0x45434853u; // "SHCE"
inline constexpr std::uint32_t kFormatVersion = 1u;
inline constexpr std::size_t kHeaderSize = 96;
inline constexpr std::size_t kRecordStride = 24;
inline constexpr std::uint32_t kMaxRecordCount = 262144u; // Hard upper bound against hostile allocation/overflow
inline constexpr std::size_t kMaxHashProbeLength = 128u;  // Hard upper bound on worst-case open-address probe chain
inline constexpr std::uint8_t kUnobservedCount = 0xFFu;
inline constexpr const char* kIntegrityNotice =
    "SHCE payload SHA-256 verifies artifact integrity only, not cryptographic publisher authentication.";

inline constexpr std::uint32_t kFlagProductionOnly = 1u << 0;
inline constexpr std::uint32_t kFlagExactBuildFailClosed = 1u << 1;
inline constexpr std::uint32_t kFlagZeroBladeFallback = 1u << 2;
inline constexpr std::uint32_t kFlagAbiMetadataPresent = 1u << 3;
inline constexpr std::uint32_t kRequiredProductionFlags =
    kFlagProductionOnly | kFlagExactBuildFailClosed | kFlagZeroBladeFallback | kFlagAbiMetadataPresent;

inline constexpr std::uint32_t kAbiFlagScriptSigObserved = 1u << 0;
inline constexpr std::uint32_t kAbiFlagSigConsistent = 1u << 1;
inline constexpr std::uint32_t kAbiFlagVectorFixup = 1u << 2;
inline constexpr std::uint32_t kAbiFlagAbiTransitionWarn = 1u << 3;
inline constexpr std::uint32_t kAbiFlagStaticHandlerPresent = 1u << 4;
inline constexpr std::uint32_t kAbiFlagSharedHandler = 1u << 5;
inline constexpr std::uint32_t kAbiFlagStrictModernAbiContract = 1u << 6;
inline constexpr std::uint32_t kValidAbiFlagsMask =
    kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagVectorFixup |
    kAbiFlagAbiTransitionWarn | kAbiFlagStaticHandlerPresent | kAbiFlagSharedHandler |
    kAbiFlagStrictModernAbiContract;

enum class Edition : std::uint32_t {
    Unknown = 0,
    Legacy = 1,
    Enhanced = 2
};

enum class LookupStrategy : std::uint32_t {
    SortedBinarySearch = 0,
    CompactIndexedEytzinger = 1,
    ImmutableHashTable = 2,
    CacheAssistedHash = 3
};

enum class LoadError : std::uint32_t {
    Ok = 0,
    MissingArtifact,
    TruncatedHeader,
    InvalidMagic,
    UnsupportedVersion,
    InvalidFlags,
    InvalidEdition,
    EditionMismatch,
    InvalidStride,
    ExcessiveRecordCount,
    FileLengthMismatch,
    InvalidExeDigest,
    ExeDigestMismatch,
    PayloadDigestMismatch,
    ZeroHashRecord,
    UnsortedOrDuplicateRecord,
    InvalidAbiMetadata,
    NotProductionQualified,
    HashProbeBoundExceeded
};

enum class AbiContractKind : std::uint8_t {
    UnobservedScriptAbi = 0,
    ExactSlotContract = 1,
    ObservedRangeContract = 2,
    UnsupportedAbiTransition = 3
};

struct alignas(8) Record {
    std::uint64_t inputHash{};
    std::uint64_t targetHash{};
    std::uint8_t minArgs{kUnobservedCount};
    std::uint8_t maxArgs{kUnobservedCount};
    std::uint8_t minRets{kUnobservedCount};
    std::uint8_t maxRets{kUnobservedCount};
    std::uint32_t abiFlags{};

    [[nodiscard]] constexpr AbiContractKind ContractKind() const noexcept {
        if ((abiFlags & kAbiFlagAbiTransitionWarn) != 0u)
            return AbiContractKind::UnsupportedAbiTransition;
        if ((abiFlags & kAbiFlagScriptSigObserved) == 0u || minArgs == kUnobservedCount)
            return AbiContractKind::UnobservedScriptAbi;
        if (minArgs == maxArgs && minRets == maxRets && (abiFlags & kAbiFlagSigConsistent) != 0u)
            return AbiContractKind::ExactSlotContract;
        return AbiContractKind::ObservedRangeContract;
    }

    [[nodiscard]] constexpr bool RequiresVectorFixup() const noexcept {
        return (abiFlags & kAbiFlagVectorFixup) != 0u;
    }

    [[nodiscard]] constexpr bool IsSharedHandler() const noexcept {
        return (abiFlags & kAbiFlagSharedHandler) != 0u;
    }

    [[nodiscard]] constexpr bool HasStaticHandler() const noexcept {
        return (abiFlags & kAbiFlagStaticHandlerPresent) != 0u;
    }

    [[nodiscard]] constexpr bool HasStrictModernAbiContract() const noexcept {
        return (abiFlags & kAbiFlagStrictModernAbiContract) != 0u;
    }

    [[nodiscard]] constexpr bool IsDirectModernTarget() const noexcept {
        return inputHash != 0u && inputHash == targetHash && HasStaticHandler();
    }

    [[nodiscard]] constexpr bool PermitsArgCount(std::uint8_t observedArgSlots) const noexcept {
        if (ContractKind() == AbiContractKind::UnsupportedAbiTransition)
            return false;
        if (minArgs == kUnobservedCount || maxArgs == kUnobservedCount)
            return true;
        return observedArgSlots >= minArgs && observedArgSlots <= maxArgs;
    }
};

struct ResolveResult {
    std::uint64_t targetHash{};
    translation::Status status{translation::Status::UnsupportedBuild};
    Record metadata{};
    bool found{};

    [[nodiscard]] bool PermitsExecution() const noexcept {
        return found &&
               (status == translation::Status::Mapped || status == translation::Status::KnownUnchanged) &&
               metadata.ContractKind() != AbiContractKind::UnsupportedAbiTransition;
    }
};

struct HeaderInfo {
    std::uint32_t version{};
    std::uint32_t flags{};
    Edition edition{Edition::Unknown};
    std::uint32_t recordCount{};
    std::array<std::uint8_t, 32> exeSha256{};
    std::string buildId;
    std::uint64_t payloadDigest64{};
};

/// Immutable, zero-allocation hot-path native resolver for independently generated SHCE v1 artifacts.
/// No SQLite dependency, no Blade fallback, strictly fail-closed on unsupported builds or invalid payloads.
class ShceRuntimeResolver {
public:
    ShceRuntimeResolver() = default;
    ~ShceRuntimeResolver() { Shutdown(); }

    ShceRuntimeResolver(const ShceRuntimeResolver&) = delete;
    ShceRuntimeResolver& operator=(const ShceRuntimeResolver&) = delete;

    [[nodiscard]] LoadError LoadFromBuffer(
        std::span<const std::uint8_t> buffer,
        Edition expectedEdition,
        std::span<const std::uint8_t, 32> expectedExeSha256,
        LookupStrategy strategy = LookupStrategy::ImmutableHashTable) noexcept;

    [[nodiscard]] LoadError LoadFromFile(
        const std::wstring& path,
        Edition expectedEdition,
        std::span<const std::uint8_t, 32> expectedExeSha256,
        LookupStrategy strategy = LookupStrategy::ImmutableHashTable) noexcept;

    void Shutdown() noexcept;

    [[nodiscard]] bool IsLoaded() const noexcept { return loaded_.load(std::memory_order_acquire); }
    [[nodiscard]] const HeaderInfo& Header() const noexcept { return header_; }
    [[nodiscard]] LookupStrategy Strategy() const noexcept { return strategy_; }
    [[nodiscard]] std::size_t MemoryFootprintBytes() const noexcept;
    [[nodiscard]] std::size_t MaxObservedHashProbeLength() const noexcept { return maxProbeLength_; }

    /// Lock-free, zero-allocation hot-path resolution. Safe for concurrent threads, multiple ASI modules,
    /// and reentrant native calls once loaded.
    [[nodiscard]] ResolveResult Resolve(std::uint64_t inputHash) const noexcept;
    [[nodiscard]] ResolveResult ResolveWithStrategy(std::uint64_t inputHash, LookupStrategy overrideStrategy) const noexcept;

    [[nodiscard]] std::span<const Record> Records() const noexcept { return sortedRecords_; }

    static bool ParseSha256Hex(std::string_view hex, std::array<std::uint8_t, 32>& out) noexcept;
    static bool ComputeSha256(std::span<const std::uint8_t> data, std::array<std::uint8_t, 32>& out) noexcept;

private:
    struct HashSlot {
        std::uint64_t key{};
        std::uint32_t recordIndex{};
        std::uint32_t occupied{};
    };

    static constexpr std::size_t kHotCacheSlots = 256;
    static constexpr std::size_t kHotCacheMask = kHotCacheSlots - 1;

    struct HotCacheEntry {
        std::atomic<std::uint64_t> key{0};
        std::atomic<std::uint32_t> recordIndex{0};
    };

    static std::uint64_t Mix64(std::uint64_t x) noexcept {
        x ^= x >> 30;
        x *= 0xBF58476D1CE4E5B9ULL;
        x ^= x >> 27;
        x *= 0x94D049BB133111EBULL;
        x ^= x >> 31;
        return x;
    }

    void BuildEytzingerLayout(std::size_t srcIdx, std::size_t& cursor, std::size_t dstPos) noexcept;
    const Record* FindSortedBinary(std::uint64_t key) const noexcept;
    const Record* FindEytzinger(std::uint64_t key) const noexcept;
    const Record* FindHash(std::uint64_t key) const noexcept;
    const Record* FindCacheAssistedHash(std::uint64_t key) const noexcept;

    std::atomic<bool> loaded_{false};
    HeaderInfo header_{};
    LookupStrategy strategy_{LookupStrategy::ImmutableHashTable};

    std::vector<Record> sortedRecords_;
    std::vector<Record> eytzingerRecords_;
    std::vector<HashSlot> hashSlots_;
    std::uint64_t hashMask_{0};
    std::size_t maxProbeLength_{0};
    mutable std::array<HotCacheEntry, kHotCacheSlots> hotCache_{};
};

} // namespace scripthookv_ce::runtime::shce
