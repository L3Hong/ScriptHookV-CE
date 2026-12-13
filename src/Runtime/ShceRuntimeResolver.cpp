#include "ShceRuntimeResolver.h"

#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstring>
#include <fstream>

namespace scripthookv_ce::runtime::shce {
namespace {

std::uint32_t ReadU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t ReadU64LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint64_t>(ReadU32LE(p)) |
           (static_cast<std::uint64_t>(ReadU32LE(p + 4)) << 32);
}

bool IsAllZero(std::span<const std::uint8_t, 32> digest) noexcept {
    std::uint8_t acc = 0;
    for (std::uint8_t b : digest)
        acc |= b;
    return acc == 0;
}

bool ValidateRecordAbi(const Record& r) noexcept {
    if ((r.abiFlags & ~kValidAbiFlagsMask) != 0u)
        return false;
    const bool minArgsUnobs = (r.minArgs == kUnobservedCount);
    const bool maxArgsUnobs = (r.maxArgs == kUnobservedCount);
    const bool minRetsUnobs = (r.minRets == kUnobservedCount);
    const bool maxRetsUnobs = (r.maxRets == kUnobservedCount);

    if (minArgsUnobs != maxArgsUnobs || minRetsUnobs != maxRetsUnobs)
        return false;
    if (!minArgsUnobs && (r.minArgs > 63u || r.maxArgs > 63u || r.minArgs > r.maxArgs))
        return false;
    if (!minRetsUnobs && (r.minRets > 15u || r.maxRets > 15u || r.minRets > r.maxRets))
        return false;
    if ((r.abiFlags & kAbiFlagScriptSigObserved) != 0u && (minArgsUnobs || minRetsUnobs))
        return false;
    return true;
}

} // namespace

bool ShceRuntimeResolver::ParseSha256Hex(std::string_view hex, std::array<std::uint8_t, 32>& out) noexcept {
    if (hex.size() != 64)
        return false;
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < 32; ++i) {
        const int hi = hexVal(hex[i * 2]);
        const int lo = hexVal(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool ShceRuntimeResolver::ComputeSha256(std::span<const std::uint8_t> data, std::array<std::uint8_t, 32>& out) noexcept {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    bool ok = false;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) >= 0) {
            const ULONG len = static_cast<ULONG>(data.size());
            auto* ptr = const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data.data()));
            if (len == 0 || BCryptHashData(hHash, ptr, len, 0) >= 0) {
                if (BCryptFinishHash(hHash, out.data(), static_cast<ULONG>(out.size()), 0) >= 0) {
                    ok = true;
                }
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
}

void ShceRuntimeResolver::Shutdown() noexcept {
    loaded_.store(false, std::memory_order_release);
    sortedRecords_.clear();
    sortedRecords_.shrink_to_fit();
    eytzingerRecords_.clear();
    eytzingerRecords_.shrink_to_fit();
    hashSlots_.clear();
    hashSlots_.shrink_to_fit();
    hashMask_ = 0;
    maxProbeLength_ = 0;
    for (auto& slot : hotCache_) {
        slot.key.store(0, std::memory_order_relaxed);
        slot.recordIndex.store(0, std::memory_order_relaxed);
    }
    header_ = {};
}

LoadError ShceRuntimeResolver::LoadFromFile(
    const std::wstring& path,
    Edition expectedEdition,
    std::span<const std::uint8_t, 32> expectedExeSha256,
    LookupStrategy strategy) noexcept {
    try {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
            return LoadError::MissingArtifact;
        const auto endPos = file.tellg();
        if (endPos < static_cast<std::streamoff>(kHeaderSize))
            return LoadError::TruncatedHeader;
        const std::uint64_t maxBytes =
            static_cast<std::uint64_t>(kHeaderSize) +
            static_cast<std::uint64_t>(kMaxRecordCount) * static_cast<std::uint64_t>(kRecordStride);
        if (static_cast<std::uint64_t>(endPos) > maxBytes)
            return LoadError::ExcessiveRecordCount;
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(endPos));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(buf.data()), endPos))
            return LoadError::TruncatedHeader;
        return LoadFromBuffer(buf, expectedEdition, expectedExeSha256, strategy);
    } catch (...) {
        Shutdown();
        return LoadError::TruncatedHeader;
    }
}

void ShceRuntimeResolver::BuildEytzingerLayout(std::size_t /*unused*/, std::size_t& cursor, std::size_t dstPos) noexcept {
    if (dstPos < eytzingerRecords_.size()) {
        BuildEytzingerLayout(0, cursor, dstPos * 2 + 1);
        eytzingerRecords_[dstPos] = sortedRecords_[cursor++];
        BuildEytzingerLayout(0, cursor, dstPos * 2 + 2);
    }
}

LoadError ShceRuntimeResolver::LoadFromBuffer(
    std::span<const std::uint8_t> buffer,
    Edition expectedEdition,
    std::span<const std::uint8_t, 32> expectedExeSha256,
    LookupStrategy strategy) noexcept {
    Shutdown();

    if (buffer.size() < kHeaderSize)
        return LoadError::TruncatedHeader;

    const std::uint8_t* raw = buffer.data();
    if (ReadU32LE(raw + 0) != kMagic)
        return LoadError::InvalidMagic;

    const std::uint32_t version = ReadU32LE(raw + 4);
    if (version != kFormatVersion)
        return LoadError::UnsupportedVersion;

    const std::uint32_t flags = ReadU32LE(raw + 8);
    if ((flags & kFlagProductionOnly) == 0u)
        return LoadError::NotProductionQualified;
    if (flags != kRequiredProductionFlags)
        return LoadError::InvalidFlags;

    const std::uint32_t editionCode = ReadU32LE(raw + 12);
    if (editionCode != static_cast<std::uint32_t>(Edition::Legacy) &&
        editionCode != static_cast<std::uint32_t>(Edition::Enhanced))
        return LoadError::InvalidEdition;
    const auto edition = static_cast<Edition>(editionCode);
    if (expectedEdition == Edition::Unknown || edition != expectedEdition)
        return LoadError::EditionMismatch;

    const std::uint32_t recordCount = ReadU32LE(raw + 16);
    const std::uint32_t stride = ReadU32LE(raw + 20);
    if (stride != kRecordStride)
        return LoadError::InvalidStride;
    if (recordCount > kMaxRecordCount)
        return LoadError::ExcessiveRecordCount;

    const std::uint64_t payloadBytes =
        static_cast<std::uint64_t>(recordCount) * static_cast<std::uint64_t>(kRecordStride);
    if (payloadBytes > (UINT64_MAX - kHeaderSize))
        return LoadError::ExcessiveRecordCount;
    const std::uint64_t expectedBytes = static_cast<std::uint64_t>(kHeaderSize) + payloadBytes;
    if (buffer.size() != expectedBytes)
        return LoadError::FileLengthMismatch;

    std::array<std::uint8_t, 32> embeddedSha{};
    std::memcpy(embeddedSha.data(), raw + 24, 32);
    if (IsAllZero(embeddedSha) || IsAllZero(expectedExeSha256))
        return LoadError::InvalidExeDigest;
    if (!std::equal(embeddedSha.begin(), embeddedSha.end(), expectedExeSha256.begin()))
        return LoadError::ExeDigestMismatch;

    // Validate informational buildLabel (bytes 56..87): non-empty printable ASCII followed by zero padding
    {
        bool seenNul = false;
        std::size_t labelLen = 0;
        for (std::size_t bi = 0; bi < 32; ++bi) {
            const std::uint8_t c = raw[56 + bi];
            if (c == 0u) {
                seenNul = true;
            } else if (seenNul || c < 0x20u || c > 0x7Eu) {
                return LoadError::InvalidFlags;
            } else {
                ++labelLen;
            }
        }
        if (labelLen == 0)
            return LoadError::InvalidFlags;
    }

    const std::uint64_t expectedPayloadDigest = ReadU64LE(raw + 88);
    std::array<std::uint8_t, 32> actualPayloadSha{};
    if (!ComputeSha256(buffer.subspan(kHeaderSize), actualPayloadSha))
        return LoadError::PayloadDigestMismatch;
    if (ReadU64LE(actualPayloadSha.data()) != expectedPayloadDigest)
        return LoadError::PayloadDigestMismatch;

    try {
        std::vector<Record> recs;
        recs.resize(recordCount);
        for (std::uint32_t i = 0; i < recordCount; ++i) {
            const std::uint8_t* p = raw + kHeaderSize + static_cast<std::size_t>(i) * kRecordStride;
            Record r{};
            r.inputHash = ReadU64LE(p + 0);
            r.targetHash = ReadU64LE(p + 8);
            r.minArgs = p[16];
            r.maxArgs = p[17];
            r.minRets = p[18];
            r.maxRets = p[19];
            r.abiFlags = ReadU32LE(p + 20);

            if (r.inputHash == 0 || r.targetHash == 0)
                return LoadError::ZeroHashRecord;
            if (i > 0 && r.inputHash <= recs[i - 1].inputHash)
                return LoadError::UnsortedOrDuplicateRecord;
            if (!ValidateRecordAbi(r))
                return LoadError::InvalidAbiMetadata;
            recs[i] = r;
        }

        // Build all immutable secondary indices once at load time (zero allocations on hot path!)
        sortedRecords_ = std::move(recs);

        // 1. Eytzinger BFS layout
        eytzingerRecords_.resize(sortedRecords_.size());
        std::size_t cursor = 0;
        BuildEytzingerLayout(0, cursor, 0);

        // 2. Immutable open-addressed hash table (power-of-two capacity >= 2 * N, bounded probe chain)
        std::size_t cap = 16;
        while (cap < sortedRecords_.size() * 2)
            cap <<= 1;
        hashSlots_.assign(cap, HashSlot{});
        hashMask_ = cap - 1;
        std::size_t maxProbe = 0;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(sortedRecords_.size()); ++i) {
            const std::uint64_t key = sortedRecords_[i].inputHash;
            std::size_t idx = static_cast<std::size_t>(Mix64(key) & hashMask_);
            std::size_t probe = 0;
            while (hashSlots_[idx].occupied != 0u) {
                idx = (idx + 1) & hashMask_;
                if (++probe > kMaxHashProbeLength) {
                    Shutdown();
                    return LoadError::HashProbeBoundExceeded;
                }
            }
            if (probe > maxProbe)
                maxProbe = probe;
            hashSlots_[idx] = HashSlot{key, i, 1u};
        }
        maxProbeLength_ = maxProbe;

        // Parse NUL-terminated buildId
        std::size_t idLen = 0;
        while (idLen < 32 && raw[56 + idLen] != 0)
            ++idLen;
        header_.version = version;
        header_.flags = flags;
        header_.edition = edition;
        header_.recordCount = recordCount;
        header_.exeSha256 = embeddedSha;
        header_.buildId.assign(reinterpret_cast<const char*>(raw + 56), idLen);
        header_.payloadDigest64 = expectedPayloadDigest;
        strategy_ = strategy;

        loaded_.store(true, std::memory_order_release);
        return LoadError::Ok;
    } catch (...) {
        Shutdown();
        return LoadError::FileLengthMismatch;
    }
}

std::size_t ShceRuntimeResolver::MemoryFootprintBytes() const noexcept {
    if (!IsLoaded())
        return 0;
    const std::size_t recBytes = sortedRecords_.size() * sizeof(Record);
    switch (strategy_) {
    case LookupStrategy::SortedBinarySearch:
        return recBytes;
    case LookupStrategy::CompactIndexedEytzinger:
        return eytzingerRecords_.size() * sizeof(Record);
    case LookupStrategy::ImmutableHashTable:
        return recBytes + hashSlots_.size() * sizeof(HashSlot);
    case LookupStrategy::CacheAssistedHash:
        return recBytes + hashSlots_.size() * sizeof(HashSlot) + sizeof(hotCache_);
    }
    return recBytes;
}

const Record* ShceRuntimeResolver::FindSortedBinary(std::uint64_t key) const noexcept {
    std::size_t lo = 0;
    std::size_t hi = sortedRecords_.size();
    while (lo < hi) {
        const std::size_t mid = lo + ((hi - lo) >> 1);
        const std::uint64_t k = sortedRecords_[mid].inputHash;
        if (k < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < sortedRecords_.size() && sortedRecords_[lo].inputHash == key)
        return &sortedRecords_[lo];
    return nullptr;
}

const Record* ShceRuntimeResolver::FindEytzinger(std::uint64_t key) const noexcept {
    const std::size_t n = eytzingerRecords_.size();
    std::size_t k = 0;
    std::size_t candidate = n;
    while (k < n) {
        const std::uint64_t cur = eytzingerRecords_[k].inputHash;
        if (cur >= key) {
            candidate = k;
            k = k * 2 + 1;
        } else {
            k = k * 2 + 2;
        }
    }
    if (candidate < n && eytzingerRecords_[candidate].inputHash == key)
        return &eytzingerRecords_[candidate];
    return nullptr;
}

const Record* ShceRuntimeResolver::FindHash(std::uint64_t key) const noexcept {
    std::size_t idx = static_cast<std::size_t>(Mix64(key) & hashMask_);
    for (std::size_t probe = 0; probe <= kMaxHashProbeLength; ++probe) {
        const HashSlot& s = hashSlots_[idx];
        if (s.occupied == 0u)
            return nullptr;
        if (s.key == key)
            return &sortedRecords_[s.recordIndex];
        idx = (idx + 1) & hashMask_;
    }
    return nullptr;
}

const Record* ShceRuntimeResolver::FindCacheAssistedHash(std::uint64_t key) const noexcept {
    const std::size_t slot = static_cast<std::size_t>(Mix64(key) & kHotCacheMask);
    auto& entry = hotCache_[slot];
    if (entry.key.load(std::memory_order_acquire) == key) {
        const std::uint32_t idx = entry.recordIndex.load(std::memory_order_relaxed);
        if (idx < sortedRecords_.size() && sortedRecords_[idx].inputHash == key)
            return &sortedRecords_[idx];
    }
    const Record* found = FindHash(key);
    if (found != nullptr) {
        const auto idx = static_cast<std::uint32_t>(found - sortedRecords_.data());
        entry.recordIndex.store(idx, std::memory_order_relaxed);
        entry.key.store(key, std::memory_order_release);
    }
    return found;
}

ResolveResult ShceRuntimeResolver::Resolve(std::uint64_t inputHash) const noexcept {
    return ResolveWithStrategy(inputHash, strategy_);
}

ResolveResult ShceRuntimeResolver::ResolveWithStrategy(std::uint64_t inputHash, LookupStrategy overrideStrategy) const noexcept {
    if (!loaded_.load(std::memory_order_acquire))
        return {0, translation::Status::UnsupportedBuild, {}, false};
    if (inputHash == 0)
        return {0, translation::Status::InvalidHash, {}, false};

    const Record* rec = nullptr;
    switch (overrideStrategy) {
    case LookupStrategy::SortedBinarySearch:
        rec = FindSortedBinary(inputHash);
        break;
    case LookupStrategy::CompactIndexedEytzinger:
        rec = FindEytzinger(inputHash);
        break;
    case LookupStrategy::ImmutableHashTable:
        rec = FindHash(inputHash);
        break;
    case LookupStrategy::CacheAssistedHash:
        rec = FindCacheAssistedHash(inputHash);
        break;
    }

    if (rec == nullptr) {
        // Fail-closed: NEVER fall back to Alexander Blade crossmaps or unverified passthroughs!
        return {0, translation::Status::UnsupportedBuild, {}, false};
    }

    const auto status = (rec->targetHash == inputHash)
        ? translation::Status::KnownUnchanged
        : translation::Status::Mapped;
    return {rec->targetHash, status, *rec, true};
}

} // namespace scripthookv_ce::runtime::shce
