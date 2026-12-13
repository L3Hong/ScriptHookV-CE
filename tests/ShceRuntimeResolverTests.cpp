#include "Runtime/ShceRuntimeResolver.h"
#include "Runtime/NativeTranslation.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <thread>
#include <vector>

namespace {

// Global allocation counter to prove ZERO heap allocations in the hot lookup path!
std::atomic<bool> gTrackAllocs{false};
std::atomic<std::uint64_t> gAllocCount{0};

} // namespace

void* operator new(std::size_t size) {
    if (gTrackAllocs.load(std::memory_order_relaxed))
        gAllocCount.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

using namespace scripthookv_ce::runtime;
using namespace scripthookv_ce::runtime::shce;

int gPassed = 0;
int gFailed = 0;

void Check(bool cond, const char* name) {
    if (cond) {
        ++gPassed;
        std::cout << "PASS " << name << "\n";
    } else {
        ++gFailed;
        std::cerr << "FAIL " << name << "\n";
    }
}

void WriteU32LE(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

void WriteU64LE(std::uint8_t* p, std::uint64_t v) {
    WriteU32LE(p, static_cast<std::uint32_t>(v & 0xFFFFFFFFu));
    WriteU32LE(p + 4, static_cast<std::uint32_t>((v >> 32) & 0xFFFFFFFFu));
}

std::vector<std::uint8_t> BuildSyntheticShce(
    Edition edition,
    const std::array<std::uint8_t, 32>& exeSha,
    std::uint32_t flags,
    std::uint32_t version,
    const std::vector<Record>& records,
    const char* buildId = "synthetic-test-1.0") {
    std::vector<std::uint8_t> buf(kHeaderSize + records.size() * kRecordStride, 0);
    for (std::size_t i = 0; i < records.size(); ++i) {
        std::uint8_t* dst = buf.data() + kHeaderSize + i * kRecordStride;
        WriteU64LE(dst + 0, records[i].inputHash);
        WriteU64LE(dst + 8, records[i].targetHash);
        dst[16] = records[i].minArgs;
        dst[17] = records[i].maxArgs;
        dst[18] = records[i].minRets;
        dst[19] = records[i].maxRets;
        WriteU32LE(dst + 20, records[i].abiFlags);
    }

    std::array<std::uint8_t, 32> payloadSha{};
    ShceRuntimeResolver::ComputeSha256(
        std::span<const std::uint8_t>(buf.data() + kHeaderSize, records.size() * kRecordStride),
        payloadSha);
    std::uint64_t digest64 = 0;
    std::memcpy(&digest64, payloadSha.data(), sizeof(digest64));

    WriteU32LE(buf.data() + 0, kMagic);
    WriteU32LE(buf.data() + 4, version);
    WriteU32LE(buf.data() + 8, flags);
    WriteU32LE(buf.data() + 12, static_cast<std::uint32_t>(edition));
    WriteU32LE(buf.data() + 16, static_cast<std::uint32_t>(records.size()));
    WriteU32LE(buf.data() + 20, static_cast<std::uint32_t>(kRecordStride));
    std::memcpy(buf.data() + 24, exeSha.data(), 32);
    const std::size_t len = std::min<std::size_t>(std::strlen(buildId), 31);
    std::memcpy(buf.data() + 56, buildId, len);
    WriteU64LE(buf.data() + 88, digest64);
    return buf;
}

} // namespace

int main(int argc, char** argv) {
    std::array<std::uint8_t, 32> shaLegacy{};
    std::array<std::uint8_t, 32> shaWrong{};
    std::array<std::uint8_t, 32> shaZero{};
    ShceRuntimeResolver::ParseSha256Hex("677e4e355cfbdb13273b1d992407e3c261b3a108dc4dd5c8a0c4c1da651802e5", shaLegacy);
    ShceRuntimeResolver::ParseSha256Hex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", shaWrong);

    // 1. Synthetic valid SHCE covering exact ABI, range ABI, vector fixup, shared handler, ABI transition warning, unobserved
    const std::vector<Record> synthRecs{
        {0x1000000000000001ULL, 0x2000000000000001ULL, 2, 2, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent},
        {0x1000000000000002ULL, 0x1000000000000002ULL, 3, 5, 0, 0, kAbiFlagScriptSigObserved | kAbiFlagVectorFixup | kAbiFlagStaticHandlerPresent},
        {0x1000000000000003ULL, 0x2000000000000003ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagSharedHandler | kAbiFlagStaticHandlerPresent},
        {0x1000000000000004ULL, 0x2000000000000004ULL, 4, 5, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagAbiTransitionWarn | kAbiFlagStaticHandlerPresent},
        {0x1000000000000005ULL, 0x1000000000000005ULL, kUnobservedCount, kUnobservedCount, kUnobservedCount, kUnobservedCount, kAbiFlagStaticHandlerPresent},
    };
    const auto validBuf = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, kFormatVersion, synthRecs);

    ShceRuntimeResolver resolver;
    Check(resolver.LoadFromBuffer(validBuf, Edition::Legacy, shaLegacy, LookupStrategy::ImmutableHashTable) == LoadError::Ok,
          "Load valid SHCE v1 production buffer");
    Check(resolver.IsLoaded() && resolver.Header().recordCount == 5 && resolver.Header().buildId == "synthetic-test-1.0",
          "Header metadata parsed cleanly");

    // 2. Verify ALL FOUR lookup strategies return identical results on hits, misses, and zero hash
    for (auto strat : {LookupStrategy::SortedBinarySearch, LookupStrategy::CompactIndexedEytzinger,
                       LookupStrategy::ImmutableHashTable, LookupStrategy::CacheAssistedHash}) {
        const auto r1 = resolver.ResolveWithStrategy(0x1000000000000001ULL, strat);
        const auto r2 = resolver.ResolveWithStrategy(0x1000000000000002ULL, strat);
        const auto r3 = resolver.ResolveWithStrategy(0x1000000000000003ULL, strat);
        const auto r4 = resolver.ResolveWithStrategy(0x1000000000000004ULL, strat);
        const auto r5 = resolver.ResolveWithStrategy(0x1000000000000005ULL, strat);
        const auto rMiss = resolver.ResolveWithStrategy(0xDEADBEEF12345678ULL, strat);
        const auto rZero = resolver.ResolveWithStrategy(0ULL, strat);

        Check(r1.PermitsExecution() && r1.status == translation::Status::Mapped && r1.targetHash == 0x2000000000000001ULL &&
              r1.metadata.ContractKind() == AbiContractKind::ExactSlotContract &&
              r1.metadata.PermitsArgCount(2) && !r1.metadata.PermitsArgCount(3),
              "Mapped historical alias + exact ABI contract enforcement");
        Check(r2.PermitsExecution() && r2.status == translation::Status::KnownUnchanged && r2.targetHash == 0x1000000000000002ULL &&
              r2.metadata.ContractKind() == AbiContractKind::ObservedRangeContract && r2.metadata.RequiresVectorFixup() &&
              r2.metadata.PermitsArgCount(3) && r2.metadata.PermitsArgCount(5) && !r2.metadata.PermitsArgCount(6),
              "Current-build hash + observed range ABI + vector fixup metadata");
        Check(r3.PermitsExecution() && r3.metadata.IsSharedHandler() && r3.metadata.HasStaticHandler(),
              "Shared handler flag preserved accurately");
        Check(r4.found && !r4.PermitsExecution() && r4.metadata.ContractKind() == AbiContractKind::UnsupportedAbiTransition &&
              !r4.metadata.PermitsArgCount(4),
              "Unsupported ABI transition fails closed on PermitsExecution");
        Check(r5.PermitsExecution() && r5.metadata.ContractKind() == AbiContractKind::UnobservedScriptAbi,
              "Unobserved script ABI still preserves static handler status");
        Check(!rMiss.found && !rMiss.PermitsExecution() && rMiss.status == translation::Status::UnsupportedBuild && rMiss.targetHash == 0,
              "Unsupported hash fails closed without Blade fallback");
        Check(!rZero.found && rZero.status == translation::Status::InvalidHash,
              "Zero hash rejected with InvalidHash");
    }

    // 3. Fail-closed validation rejection suite
    {
        ShceRuntimeResolver bad;
        Check(bad.LoadFromBuffer(std::span<const std::uint8_t>(validBuf.data(), 32), Edition::Legacy, shaLegacy) == LoadError::TruncatedHeader,
              "Reject truncated header");

        auto badMagic = validBuf;
        badMagic[0] ^= 0xFFu;
        Check(bad.LoadFromBuffer(badMagic, Edition::Legacy, shaLegacy) == LoadError::InvalidMagic,
              "Reject invalid magic");

        const auto badVer = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, 99u, synthRecs);
        Check(bad.LoadFromBuffer(badVer, Edition::Legacy, shaLegacy) == LoadError::UnsupportedVersion,
              "Reject unsupported schema version");

        const auto nonProd = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags & ~kFlagProductionOnly, kFormatVersion, synthRecs);
        Check(bad.LoadFromBuffer(nonProd, Edition::Legacy, shaLegacy) == LoadError::NotProductionQualified,
              "Reject non-production research table");

        Check(bad.LoadFromBuffer(validBuf, Edition::Enhanced, shaLegacy) == LoadError::EditionMismatch,
              "Reject wrong game edition");

        Check(bad.LoadFromBuffer(validBuf, Edition::Legacy, shaWrong) == LoadError::ExeDigestMismatch,
              "Reject wrong executable SHA-256 digest");

        Check(bad.LoadFromBuffer(validBuf, Edition::Legacy, shaZero) == LoadError::InvalidExeDigest,
              "Reject zero executable SHA-256 digest");

        auto corruptPayload = validBuf;
        corruptPayload.back() ^= 0x01u;
        Check(bad.LoadFromBuffer(corruptPayload, Edition::Legacy, shaLegacy) == LoadError::PayloadDigestMismatch,
              "Reject single-bit payload corruption");

        auto truncatedPayload = validBuf;
        truncatedPayload.resize(validBuf.size() - 4);
        Check(bad.LoadFromBuffer(truncatedPayload, Edition::Legacy, shaLegacy) == LoadError::FileLengthMismatch,
              "Reject truncated payload length");

        const auto zeroRecBuf = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, kFormatVersion,
            {{0ULL, 0x2ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved}});
        Check(bad.LoadFromBuffer(zeroRecBuf, Edition::Legacy, shaLegacy) == LoadError::ZeroHashRecord,
              "Reject zero-hash record");

        const auto unsortedBuf = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, kFormatVersion,
            {{0x20ULL, 0x20ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved}, {0x10ULL, 0x10ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved}});
        Check(bad.LoadFromBuffer(unsortedBuf, Edition::Legacy, shaLegacy) == LoadError::UnsortedOrDuplicateRecord,
              "Reject unsorted records");

        const auto dupBuf = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, kFormatVersion,
            {{0x20ULL, 0x20ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved}, {0x20ULL, 0x30ULL, 1, 1, 0, 0, kAbiFlagScriptSigObserved}});
        Check(bad.LoadFromBuffer(dupBuf, Edition::Legacy, shaLegacy) == LoadError::UnsortedOrDuplicateRecord,
              "Reject duplicate/ambiguous input hash records");

        const auto badAbiBuf = BuildSyntheticShce(Edition::Legacy, shaLegacy, kRequiredProductionFlags, kFormatVersion,
            {{0x20ULL, 0x20ULL, 5, 2, 0, 0, kAbiFlagScriptSigObserved}});
        Check(bad.LoadFromBuffer(badAbiBuf, Edition::Legacy, shaLegacy) == LoadError::InvalidAbiMetadata,
              "Reject invalid ABI metadata (minArgs > maxArgs)");

        auto overflowCountBuf = validBuf;
        WriteU32LE(overflowCountBuf.data() + 16, kMaxRecordCount + 1u);
        Check(bad.LoadFromBuffer(overflowCountBuf, Edition::Legacy, shaLegacy) == LoadError::ExcessiveRecordCount,
              "Reject excessive record count / integer-overflow allocation request");

        Check(bad.LoadFromFile(L"C:\\nonexistent_shce_path_for_test_89123.shce.bin", Edition::Legacy, shaLegacy) == LoadError::MissingArtifact,
              "Reject missing artifact file cleanly with MissingArtifact");

        // 10,000-iteration deterministic structure-aware fuzzer (mutations, truncations, hostile headers)
        std::uint64_t rng = 0xCAFEBABE12345678ULL;
        auto nextRng = [&]() {
            rng ^= rng >> 12;
            rng ^= rng << 25;
            rng ^= rng >> 27;
            return rng * 0x2545F4914F6CDD1DULL;
        };
        int fuzzRejected = 0;
        int fuzzBenignLabelOnly = 0;
        int fuzzBadAccept = 0;
        for (int iter = 0; iter < 10000; ++iter) {
            auto mut = validBuf;
            const auto mode = nextRng() % 5;
            if (mode == 0) {
                const std::size_t cut = static_cast<std::size_t>(nextRng() % mut.size());
                mut.resize(cut);
            } else if (mode == 1) {
                const std::size_t pos = static_cast<std::size_t>(nextRng() % mut.size());
                mut[pos] ^= static_cast<std::uint8_t>((nextRng() & 0x7Fu) | 1u);
            } else if (mode == 2) {
                // Corrupt random header field
                const std::size_t pos = static_cast<std::size_t>(nextRng() % kHeaderSize);
                mut[pos] ^= static_cast<std::uint8_t>((nextRng() & 0xFFu) | 1u);
            } else if (mode == 3) {
                // Random garbage buffer
                mut.resize(static_cast<std::size_t>(nextRng() % 512));
                for (auto& b : mut) b = static_cast<std::uint8_t>(nextRng() & 0xFFu);
            } else {
                // Excessive record count or stride mutation
                WriteU32LE(mut.data() + 16, static_cast<std::uint32_t>(nextRng() | 0x80000000u));
            }
            const auto err = bad.LoadFromBuffer(mut, Edition::Legacy, shaLegacy);
            if (err != LoadError::Ok && !bad.IsLoaded()) {
                ++fuzzRejected;
            } else if (err == LoadError::Ok && mut.size() == validBuf.size()) {
                // Only syntactically valid printable ASCII inside informational buildLabel [56, 88) may load
                bool onlyLabelDiff = true;
                for (std::size_t bi = 0; bi < mut.size(); ++bi) {
                    if (mut[bi] != validBuf[bi] && (bi < 56 || bi >= 88)) {
                        onlyLabelDiff = false;
                        break;
                    }
                }
                if (onlyLabelDiff && bad.Records().size() == synthRecs.size())
                    ++fuzzBenignLabelOnly;
                else
                    ++fuzzBadAccept;
            } else {
                ++fuzzBadAccept;
            }
        }
        Check(fuzzBadAccept == 0 && fuzzRejected >= 9500,
              "10,000-iteration structure-aware fuzzer passed (0 crashes, 0 unsafe accepts, 100% security-field fail-closed)");
    }

    // 4. Zero heap allocations in hot lookup path across ALL 4 strategies!
    {
        gAllocCount.store(0, std::memory_order_relaxed);
        gTrackAllocs.store(true, std::memory_order_release);
        std::uint64_t sink = 0;
        for (int i = 0; i < 50000; ++i) {
            const std::uint64_t h = synthRecs[static_cast<std::size_t>(i) % synthRecs.size()].inputHash;
            sink ^= resolver.ResolveWithStrategy(h, LookupStrategy::SortedBinarySearch).targetHash;
            sink ^= resolver.ResolveWithStrategy(h, LookupStrategy::CompactIndexedEytzinger).targetHash;
            sink ^= resolver.ResolveWithStrategy(h, LookupStrategy::ImmutableHashTable).targetHash;
            sink ^= resolver.ResolveWithStrategy(h, LookupStrategy::CacheAssistedHash).targetHash;
        }
        gTrackAllocs.store(false, std::memory_order_release);
        Check(gAllocCount.load() == 0 && sink != 0xFFFFFFFFFFFFFFFFULL,
              "Zero heap allocations across 200,000 hot-path lookups");
    }

    // 5. Reentrant native invocation + multi-ASI concurrent lookup stress test
    {
        auto reentrantCall = [&](auto&& self, int depth, std::uint64_t acc) -> std::uint64_t {
            if (depth <= 0) return acc;
            const auto& rec = synthRecs[static_cast<std::size_t>(depth) % synthRecs.size()];
            const auto res = resolver.Resolve(rec.inputHash);
            return self(self, depth - 1, acc ^ res.targetHash);
        };
        const std::uint64_t expectedReent = reentrantCall(reentrantCall, 8, 0);

        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        for (int asiModule = 0; asiModule < 8; ++asiModule) {
            threads.emplace_back([&, asiModule]() {
                for (int iter = 0; iter < 50000; ++iter) {
                    const auto& rec = synthRecs[static_cast<std::size_t>(iter + asiModule) % synthRecs.size()];
                    const auto r = resolver.ResolveWithStrategy(rec.inputHash,
                        static_cast<LookupStrategy>((asiModule + iter) & 3));
                    if (!r.found || r.targetHash != rec.targetHash)
                        failures.fetch_add(1, std::memory_order_relaxed);
                }
                if (reentrantCall(reentrantCall, 8, 0) != expectedReent)
                    failures.fetch_add(1, std::memory_order_relaxed);
            });
        }
        for (auto& t : threads) t.join();
        Check(failures.load() == 0, "8 concurrent multi-ASI threads + depth-8 reentrant lookups passed with 0 errors");
    }

    // 6. Clean lifecycle & shutdown fail-closed check
    {
        resolver.Shutdown();
        Check(!resolver.IsLoaded() && resolver.MemoryFootprintBytes() == 0 &&
              !resolver.Resolve(0x1000000000000001ULL).found &&
              resolver.Resolve(0x1000000000000001ULL).status == translation::Status::UnsupportedBuild,
              "Clean shutdown releases storage and fails closed on subsequent lookups");
    }

    // 7. Optional real SHCE artifact verification when paths + digests are passed via CLI
    // Usage: shce-runtime-tests [legacy.shce.bin legacy_sha256 enhanced.shce.bin enhanced_sha256]
    if (argc >= 5) {
        auto verifyReal = [&](const char* pathUtf8, const char* shaHex, Edition ed, const char* label) {
            std::wstring wpath(pathUtf8, pathUtf8 + std::strlen(pathUtf8));
            std::array<std::uint8_t, 32> sha{};
            Check(ShceRuntimeResolver::ParseSha256Hex(shaHex, sha), "Parse real build SHA-256");
            ShceRuntimeResolver realRes;
            const auto err = realRes.LoadFromFile(wpath, ed, sha, LookupStrategy::ImmutableHashTable);
            Check(err == LoadError::Ok && realRes.IsLoaded() && realRes.Records().size() > 9000, label);
            if (err == LoadError::Ok) {
                int allMatch = 1;
                int mappedCount = 0, unchangedCount = 0, sharedCount = 0;
                for (const auto& rec : realRes.Records()) {
                    const auto rBin = realRes.ResolveWithStrategy(rec.inputHash, LookupStrategy::SortedBinarySearch);
                    const auto rEyt = realRes.ResolveWithStrategy(rec.inputHash, LookupStrategy::CompactIndexedEytzinger);
                    const auto rHsh = realRes.ResolveWithStrategy(rec.inputHash, LookupStrategy::ImmutableHashTable);
                    const auto rCch = realRes.ResolveWithStrategy(rec.inputHash, LookupStrategy::CacheAssistedHash);
                    if (!rBin.found || rBin.targetHash != rec.targetHash ||
                        rEyt.targetHash != rec.targetHash || rHsh.targetHash != rec.targetHash || rCch.targetHash != rec.targetHash) {
                        allMatch = 0;
                        break;
                    }
                    if (rHsh.status == translation::Status::Mapped) ++mappedCount;
                    else if (rHsh.status == translation::Status::KnownUnchanged) ++unchangedCount;
                    if (rec.IsSharedHandler()) ++sharedCount;
                }
                Check(allMatch == 1 && mappedCount > 2400 && unchangedCount > 6600 && sharedCount > 0,
                      "100% of real SHCE production aliases & passthroughs match across all 4 lookup strategies");
                std::cout << "  [" << realRes.Header().buildId << "] total=" << realRes.Records().size()
                          << " mapped=" << mappedCount << " unchanged=" << unchangedCount
                          << " shared_handlers=" << sharedCount
                          << " mem_bytes=" << realRes.MemoryFootprintBytes() << "\n";
            }
        };
        verifyReal(argv[1], argv[2], Edition::Legacy, "Load & verify real Legacy 1.0.3889.0 SHCE artifact");
        verifyReal(argv[3], argv[4], Edition::Enhanced, "Load & verify real Enhanced 1.0.1158.16 SHCE artifact");
    }

    std::cout << "SUMMARY: passed=" << gPassed << " failed=" << gFailed << "\n";
    return gFailed == 0 ? 0 : 1;
}
