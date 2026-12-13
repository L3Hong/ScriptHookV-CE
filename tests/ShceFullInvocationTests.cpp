#include "Runtime/NativeRuntime.h"
#include "Runtime/ShceRuntimeResolver.h"
#include "Runtime/ShceAbiAdapter.h"
#include "Runtime/NativeFaultBoundary.h"
#include "scripthookv/script.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

namespace {

using namespace scripthookv_ce::runtime;
using namespace scripthookv_ce::runtime::shce;
using Clock = std::chrono::steady_clock;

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

std::vector<std::uint8_t> BuildShce(
    Edition ed,
    const std::array<std::uint8_t, 32>& sha,
    const std::vector<Record>& records) {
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
        std::span<const std::uint8_t>(buf.data() + kHeaderSize, records.size() * kRecordStride), payloadSha);
    std::uint64_t d64 = 0;
    std::memcpy(&d64, payloadSha.data(), sizeof(d64));
    WriteU32LE(buf.data() + 0, kMagic);
    WriteU32LE(buf.data() + 4, kFormatVersion);
    WriteU32LE(buf.data() + 8, kRequiredProductionFlags);
    WriteU32LE(buf.data() + 12, static_cast<std::uint32_t>(ed));
    WriteU32LE(buf.data() + 16, static_cast<std::uint32_t>(records.size()));
    WriteU32LE(buf.data() + 20, static_cast<std::uint32_t>(kRecordStride));
    std::memcpy(buf.data() + 24, sha.data(), 32);
    const char* bid = (ed == Edition::Enhanced) ? "enhanced-1.0.1158.16" : "legacy-1.0.3889.0";
    std::memcpy(buf.data() + 56, bid, std::strlen(bid));
    WriteU64LE(buf.data() + 88, d64);
    return buf;
}

// Simulated offline RAGE native handlers exercising scalar args, Vector3, shared handler, & return slots
std::atomic<std::uint64_t> gLastResolvedHash{0};
std::atomic<int> gScalarHandlerCalls{0};
std::atomic<int> gVectorHandlerCalls{0};
std::atomic<int> gSharedHandlerCalls{0};
std::atomic<int> gForbiddenAbiCalls{0};
std::array<std::uint64_t, 4> gAmmoArgs{};
std::uint32_t gAmmoArgCount{};
std::array<std::uint64_t, 2> gGroundArgs{};
std::uint32_t gGroundArgCount{};
std::uint64_t gGroundReturn{};
unsigned gGroundCalls{};

constexpr std::uint64_t kHashHistScalar   = 0x1111000000000001ULL;
constexpr std::uint64_t kHashTargetScalar = 0x2222000000000001ULL;
constexpr std::uint64_t kHashCurrVector   = 0x2222000000000002ULL;
constexpr std::uint64_t kHashSharedA      = 0x2222000000000003ULL;
constexpr std::uint64_t kHashSharedB      = 0x2222000000000004ULL;
constexpr std::uint64_t kHashAbiBlocked   = 0x2222000000000005ULL;
constexpr std::uint64_t kHashHistStrict   = 0x1111000000000006ULL;
constexpr std::uint64_t kHashTargetStrict = 0x2222000000000006ULL;
constexpr std::uint64_t kHashUnobserved   = 0x2222000000000007ULL;

void ScalarAddHandler(void* rawCtx) {
    auto* ctx = static_cast<scrNativeCallContext*>(rawCtx);
    auto* args = static_cast<std::uint64_t*>(ctx->m_pArgs);
    auto* ret = static_cast<std::uint64_t*>(ctx->m_pReturn);
    gScalarHandlerCalls.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t a = args[0];
    const std::uint64_t b = args[1];
    ret[0] = a + b + 42ULL;
}

void VectorScaleHandler(void* rawCtx) {
    auto* ctx = static_cast<scrNativeCallContext*>(rawCtx);
    auto* args = static_cast<std::uint64_t*>(ctx->m_pArgs);
    auto* ret = static_cast<std::uint64_t*>(ctx->m_pReturn);
    gVectorHandlerCalls.fetch_add(1, std::memory_order_relaxed);
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::memcpy(&x, &args[0], sizeof(float));
    std::memcpy(&y, &args[1], sizeof(float));
    std::memcpy(&z, &args[2], sizeof(float));
    x *= 2.0f; y *= 2.0f; z *= 2.0f;
    std::memcpy(&ret[0], &x, sizeof(float));
    std::memcpy(&ret[1], &y, sizeof(float));
    std::memcpy(&ret[2], &z, sizeof(float));
}

void SharedHandlerFn(void* rawCtx) {
    auto* ctx = static_cast<scrNativeCallContext*>(rawCtx);
    auto* ret = static_cast<std::uint64_t*>(ctx->m_pReturn);
    gSharedHandlerCalls.fetch_add(1, std::memory_order_relaxed);
    ret[0] = 0x5A5AULL;
}

void ForbiddenAbiHandler(void*) {
    gForbiddenAbiCalls.fetch_add(1, std::memory_order_relaxed);
}

void AmmoHandler(void* rawCtx) {
    auto* ctx = static_cast<scrNativeCallContext*>(rawCtx);
    const auto* args = static_cast<const std::uint64_t*>(ctx->m_pArgs);
    gAmmoArgCount = ctx->m_nArgCount;
    for (std::size_t i = 0; i < gAmmoArgs.size(); ++i)
        gAmmoArgs[i] = args[i];
}

void GroundHandler(void* rawCtx) {
    auto* ctx = static_cast<scrNativeCallContext*>(rawCtx);
    const auto* args = static_cast<const std::uint64_t*>(ctx->m_pArgs);
    gGroundArgs = {args[0], args[1]};
    gGroundArgCount = ctx->m_nArgCount;
    ++gGroundCalls;
    static_cast<std::uint64_t*>(ctx->m_pReturn)[0] = gGroundReturn;
}

std::atomic<unsigned> gResolverCalls{};
NativeHandler OfflineResolve(std::uint64_t targetHash) {
    ++gResolverCalls;
    gLastResolvedHash.store(targetHash, std::memory_order_relaxed);
    switch (targetHash) {
    case 0x1DE99C193C7EC64Bull: return &GroundHandler;
    case 0x45FC566246B3511Bull: return &AmmoHandler;
    case kHashTargetScalar: return &ScalarAddHandler;
    case kHashTargetStrict: return &ScalarAddHandler;
    case kHashUnobserved:   return &ForbiddenAbiHandler;
    case kHashCurrVector:   return &VectorScaleHandler;
    case kHashSharedA:
    case kHashSharedB:      return &SharedHandlerFn;
    case kHashAbiBlocked:   return &ForbiddenAbiHandler;
    default:                return nullptr;
    }
}

// Complete offline invocation helper mirroring ScriptHookVAbi.cpp's SHCE-integrated nativeInit/Push64/Call path!
struct InvocationResult {
    bool executed{};
    std::array<std::uint64_t, 4> ret{};
    std::uint64_t resolvedTarget{};
};

InvocationResult InvokeFullPath(
    const NativeRuntime& rt,
    std::uint64_t incomingHash,
    std::span<const std::uint64_t> args) noexcept {
    InvocationResult out{};
    if (!rt.IsShceActive())
        return out;
    const auto shceRes = rt.TranslateShce(incomingHash);
    if (!shceRes.PermitsExecution() || args.size() > 32u)
        return out;
    const auto abi = EvaluateHistoricalAbiContract(shceRes.metadata, static_cast<std::uint32_t>(args.size()));
    if (!abi.Permitted() || args.size() + abi.appendCount > 32u)
        return out;
    out.resolvedTarget = shceRes.targetHash;
    // Pass already-translated targetHash ONCE into Resolve (ZERO double translation!)
    const auto handler = rt.Resolve(shceRes.targetHash);
    if (!handler)
        return out;
    alignas(16) std::array<std::uint64_t, 32> argBuf{};
    alignas(16) std::array<std::uint64_t, 32> retBuf{};
    for (std::size_t i = 0; i < args.size() && i < 32; ++i)
        argBuf[i] = args[i];
    for (std::uint8_t i = 0; i < abi.appendCount; ++i)
        argBuf[args.size() + i] = abi.appendSlots[i];
    const auto adaptedCount = static_cast<std::uint32_t>(args.size() + abi.appendCount);
    scrNativeCallContext ctx{};
    ctx.m_pReturn = retBuf.data();
    ctx.m_nArgCount = adaptedCount;
    ctx.m_pArgs = argBuf.data();
    ctx.m_nDataCount = 0;
    const auto fault = InvokeNativeContained(handler, &ctx);
    if (fault != 0 || ctx.m_pReturn != retBuf.data() || ctx.m_pArgs != argBuf.data() || ctx.m_nArgCount != adaptedCount)
        return out;
    out.executed = true;
    for (std::size_t i = 0; i < 4; ++i)
        out.ret[i] = retBuf[i];
    return out;
}

InvocationResult InvokeDirectModernPath(
    const NativeRuntime& rt,
    std::uint64_t modernTargetHash,
    std::span<const std::uint64_t> args) noexcept {
    InvocationResult out{};
    if (!rt.IsShceActive())
        return out;
    const auto shceRes = rt.TranslateShce(modernTargetHash);
    if (!shceRes.PermitsExecution() || !shceRes.metadata.IsDirectModernTarget() ||
        shceRes.metadata.ContractKind() == AbiContractKind::UnobservedScriptAbi ||
        !shceRes.metadata.PermitsArgCount(static_cast<std::uint8_t>(args.size())))
        return out;
    out.resolvedTarget = shceRes.targetHash;
    const auto handler = rt.Resolve(modernTargetHash);
    if (!handler)
        return out;
    alignas(16) std::array<std::uint64_t, 32> argBuf{};
    alignas(16) std::array<std::uint64_t, 32> retBuf{};
    for (std::size_t i = 0; i < args.size() && i < 32; ++i)
        argBuf[i] = args[i];
    scrNativeCallContext ctx{};
    ctx.m_pReturn = retBuf.data();
    ctx.m_nArgCount = static_cast<std::uint32_t>(args.size());
    ctx.m_pArgs = argBuf.data();
    ctx.m_nDataCount = 0;
    const auto fault = InvokeNativeContained(handler, &ctx);
    if (fault != 0 || ctx.m_pReturn != retBuf.data() || ctx.m_pArgs != argBuf.data() || ctx.m_nArgCount != args.size())
        return out;
    out.executed = true;
    for (std::size_t i = 0; i < 4; ++i)
        out.ret[i] = retBuf[i];
    return out;
}

} // namespace

int main(int argc, char** argv) {
    std::array<std::uint8_t, 32> shaLegacy{};
    ShceRuntimeResolver::ParseSha256Hex("677e4e355cfbdb13273b1d992407e3c261b3a108dc4dd5c8a0c4c1da651802e5", shaLegacy);

    const std::vector<Record> recs{
        {kHashHistScalar, kHashTargetScalar, 2, 2, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent},
        {kHashHistStrict, kHashTargetStrict, 8, 8, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract},
        {kHashTargetScalar, kHashTargetScalar, 2, 2, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent},
        {kHashCurrVector, kHashCurrVector,   3, 3, 3, 3, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagVectorFixup | kAbiFlagStaticHandlerPresent},
        {kHashSharedA,    kHashSharedA,      0, 0, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagSharedHandler | kAbiFlagStaticHandlerPresent},
        {kHashSharedB,    kHashSharedB,      0, 0, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagSharedHandler | kAbiFlagStaticHandlerPresent},
        {kHashAbiBlocked, kHashAbiBlocked,   2, 3, 0, 0, kAbiFlagScriptSigObserved | kAbiFlagAbiTransitionWarn | kAbiFlagStaticHandlerPresent},
        {kHashTargetStrict, kHashTargetStrict, 8, 8, 1, 1, kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent},
        {kHashUnobserved, kHashUnobserved, kUnobservedCount, kUnobservedCount, kUnobservedCount, kUnobservedCount, kAbiFlagStaticHandlerPresent},
    };
    const auto shceBuf = BuildShce(Edition::Legacy, shaLegacy, recs);

    auto& rt = NativeRuntime::Instance();
    rt.SetResolver(&OfflineResolve);
    Check(rt.ConfigureShceBuffer(shceBuf, Edition::Legacy, shaLegacy) == LoadError::Ok && rt.IsShceActive(),
          "Configure NativeRuntime with SHCE v1 buffer");

    {
        const std::vector<Record> groundRecords{
            {0x1DE99C193C7EC64Bull, 0x1DE99C193C7EC64Bull, 2u, 2u, 1u, 1u,
             kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent},
            {0x49733E92263139D1ull, 0x1DE99C193C7EC64Bull, 2u, 2u, 1u, 1u,
             kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract}
        };
        for (const auto edition : {Edition::Legacy, Edition::Enhanced}) {
            NativeRuntime groundRuntime;
            groundRuntime.SetResolver(&OfflineResolve);
            const auto table = BuildShce(edition, shaLegacy, groundRecords);
            Check(groundRuntime.ConfigureShceBuffer(table, edition, shaLegacy) == LoadError::Ok,
                  "RC4 ground fixture loads each exact edition independently");
            const std::array<std::uint64_t, 1> oldArgs{0xFFFFFFFF80001234ull};
            for (const auto result : {0ull, 1ull}) {
                gGroundReturn = result;
                const auto invocation = InvokeFullPath(groundRuntime, 0x49733E92263139D1ull, oldArgs);
                float extent{};
                const auto raw = static_cast<std::uint32_t>(gGroundArgs[1]);
                std::memcpy(&extent, &raw, sizeof(extent));
                Check(invocation.executed && invocation.ret[0] == result &&
                      invocation.resolvedTarget == 0x1DE99C193C7EC64Bull && gGroundArgCount == 2u &&
                      gGroundArgs[0] == oldArgs[0] && gGroundArgs[1] == 0x40A00000ull && extent == 5.0f,
                      "RC4 ground adaptation preserves the complete handle slot and both Boolean return values");
            }
            const std::array<std::uint64_t, 2> explicitArgs{0x1234u, 0x3FA00000u}; // 1.25f, deliberately not 5.0f
            Check(InvokeFullPath(groundRuntime, 0x49733E92263139D1ull, explicitArgs).executed &&
                  gGroundArgs == explicitArgs && gGroundArgCount == 2u &&
                  InvokeDirectModernPath(groundRuntime, 0x1DE99C193C7EC64Bull, explicitArgs).executed &&
                  gGroundArgs == explicitArgs && gGroundArgCount == 2u,
                  "RC4 explicit historical and modern two-slot calls remain unchanged without double adaptation");
            const auto before = gGroundCalls;
            const std::array<std::uint64_t, 3> tooMany{1u, 2u, 3u};
            Check(!InvokeFullPath(groundRuntime, 0x49733E92263139D1ull, {}).executed &&
                  !InvokeFullPath(groundRuntime, 0x49733E92263139D1ull, tooMany).executed &&
                  !InvokeFullPath(groundRuntime, 0x1DE99C193C7EC64Bull, oldArgs).executed &&
                  !InvokeDirectModernPath(groundRuntime, 0x1DE99C193C7EC64Bull, oldArgs).executed &&
                  gGroundCalls == before,
                  "RC4 invalid arities and direct-modern short calls cannot reach the handler");
        }
    }

    // Exercise the adapted context delivered to a contained offline handler,
    // including untouched caller slots and unchanged direct-modern arguments.
    {
        const std::vector<Record> ammoRecords{
            {0x14E56BC5B5DB6A19ull, 0x45FC566246B3511Bull, 4u, 4u, 0u, 0u,
             kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract},
            {0x45FC566246B3511Bull, 0x45FC566246B3511Bull, 4u, 4u, 0u, 0u,
             kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent}
        };
        for (const auto edition : {Edition::Legacy, Edition::Enhanced}) {
            NativeRuntime ammoRuntime;
            ammoRuntime.SetResolver(&OfflineResolve);
            const auto table = BuildShce(edition, shaLegacy, ammoRecords);
            Check(ammoRuntime.ConfigureShceBuffer(table, edition, shaLegacy) == LoadError::Ok,
                  "RC4 ammo fixture configures independently for each edition");
            const std::array<std::uint64_t, 3> historicalArgs{0x1234u, 0xFFEEDDCCu, 127u};
            const auto historical = InvokeFullPath(ammoRuntime, 0x14E56BC5B5DB6A19ull, historicalArgs);
            Check(historical.executed && gAmmoArgCount == 4u &&
                  gAmmoArgs == std::array<std::uint64_t, 4>{0x1234u, 0xFFEEDDCCu, 127u, 0u},
                  "RC4 historical ammo call preserves all three slots and delivers the unused fourth slot");
            const std::array<std::uint64_t, 4> modernArgs{0x4321u, 0xAABBCCDDu, 91u, 0x55u};
            const auto modern = InvokeDirectModernPath(ammoRuntime, 0x45FC566246B3511Bull, modernArgs);
            Check(modern.executed && gAmmoArgs == modernArgs,
                  "RC4 direct-modern ammo call preserves its explicit fourth slot");
            gAmmoArgCount = 0u;
            Check(!InvokeFullPath(ammoRuntime, 0x14E56BC5B5DB6A19ull,
                                  std::span<const std::uint64_t>(historicalArgs.data(), 2u)).executed &&
                  !InvokeDirectModernPath(ammoRuntime, 0x45FC566246B3511Bull, historicalArgs).executed &&
                  gAmmoArgCount == 0u,
                  "RC4 short historical and short direct-modern ammo calls never reach the handler");
        }
    }

    // 1. Mapped historical alias -> scalar args -> exact return value + NO double translation!
    {
        const auto beforeResolveCalls = gResolverCalls.load();
        const std::uint64_t a[2]{10ULL, 25ULL};
        const auto r = InvokeFullPath(rt, kHashHistScalar, a);
        Check(r.executed && r.resolvedTarget == kHashTargetScalar &&
              gResolverCalls.load() == beforeResolveCalls && rt.Resolve(kHashTargetScalar) == &ScalarAddHandler && r.ret[0] == 77ULL,
              "Full invocation path translates historical alias once, passes scalar args, returns exact result");
    }

    // 2. Vector3 args + return value
    {
        std::uint64_t vArgs[3]{};
        float x = 1.5f, y = -2.25f, z = 4.0f;
        std::memcpy(&vArgs[0], &x, sizeof(float));
        std::memcpy(&vArgs[1], &y, sizeof(float));
        std::memcpy(&vArgs[2], &z, sizeof(float));
        const auto r = InvokeFullPath(rt, kHashCurrVector, vArgs);
        float rx = 0, ry = 0, rz = 0;
        std::memcpy(&rx, &r.ret[0], sizeof(float));
        std::memcpy(&ry, &r.ret[1], sizeof(float));
        std::memcpy(&rz, &r.ret[2], sizeof(float));
        Check(r.executed && rx == 3.0f && ry == -4.5f && rz == 8.0f,
              "Full invocation path handles Vector3 arguments and return slots accurately");
    }

    // 3. Shared handler distinct-hash resolution
    {
        const auto ra = InvokeFullPath(rt, kHashSharedA, {});
        const auto rb = InvokeFullPath(rt, kHashSharedB, {});
        Check(ra.executed && rb.executed && ra.ret[0] == 0x5A5AULL && rb.ret[0] == 0x5A5AULL && gSharedHandlerCalls.load() == 2,
              "Full invocation path resolves distinct shared-handler hashes without conflation");
    }

    // 4. Unsupported ABI transition rejected BEFORE handler call!
    {
        const std::uint64_t a[2]{1ULL, 2ULL};
        const auto r = InvokeFullPath(rt, kHashAbiBlocked, a);
        Check(!r.executed && gForbiddenAbiCalls.load() == 0,
              "Full invocation path blocks unsupported ABI transition before invoking handler");
    }

    // 5. Invalid argument count rejected BEFORE handler call!
    {
        const std::uint64_t wrongArgs[3]{1ULL, 2ULL, 3ULL};
        const int before = gScalarHandlerCalls.load();
        const auto r = InvokeFullPath(rt, kHashHistScalar, wrongArgs);
        Check(!r.executed && gScalarHandlerCalls.load() == before,
              "Full invocation path rejects argument-count mismatch against SHCE ABI contract");
    }

    // 6. Unsupported hash rejected fail-closed (ZERO Blade fallback!)
    {
        const auto r = InvokeFullPath(rt, 0xDEADBEEF12345678ULL, {});
        Check(!r.executed && rt.Translate(0xDEADBEEF12345678ULL).status == translation::Status::UnsupportedBuild,
              "Full invocation path rejects unsupported native hash fail-closed without Blade fallback");
    }

    // 6b. Priority 4 Fail-Closed Unsupported Native Invocation Safety Fixture:
    // Exercises persistent fiber CallState across:
    //   valid call -> rejected unsupported call (with out-buffer pointer canary) ->
    //   10,000 repeated rejected calls (bounded deduplicated log) ->
    //   same-thread reentrant invocation during active outer call ->
    //   subsequent valid invocation confirming zero stale result/args and full fiber recovery!
    {
        struct FiberState {
            alignas(16) std::array<std::uint64_t, 32> args{};
            alignas(16) std::array<std::uint64_t, 32> result{};
            scrNativeCallContext ctx{};
            std::uint64_t hash{};
            ResolveResult shceResolved{};
            std::uint32_t count{};
            bool invoking{};
            bool faulted{};
            std::uint8_t pad_[6]{};
        } fiber{};

        int uniqueLogLines = 0;
        std::array<std::uint64_t, 64> loggedHashes{};
        std::size_t loggedCount = 0;
        auto logBounded = [&](std::uint64_t h) {
            for (std::size_t i = 0; i < loggedCount; ++i)
                if (loggedHashes[i] == h) return;
            if (loggedCount < loggedHashes.size()) {
                loggedHashes[loggedCount++] = h;
                ++uniqueLogLines;
            }
        };

        auto fInit = [&](std::uint64_t h) {
            if (fiber.invoking) return;
            fiber.hash = h;
            fiber.shceResolved = rt.TranslateShce(h);
            fiber.count = 0;
            fiber.args.fill(0);
            fiber.result.fill(0);
            fiber.ctx = {};
        };
        auto fPush = [&](std::uint64_t v) {
            if (fiber.invoking) return;
            if (fiber.count < fiber.args.size()) fiber.args[fiber.count++] = v;
        };
        auto fCall = [&]() -> std::uint64_t* {
            if (fiber.invoking) {
                alignas(16) static thread_local std::uint64_t reentRejected[32]{};
                std::memset(reentRejected, 0, sizeof reentRejected);
                return reentRejected;
            }
            auto rejectClean = [&]() {
                fiber.result.fill(0);
                fiber.args.fill(0);
                fiber.count = 0;
                fiber.ctx = {};
                fiber.hash = 0;
                fiber.shceResolved = {};
                return fiber.result.data();
            };
            if (!fiber.shceResolved.PermitsExecution() ||
                !fiber.shceResolved.metadata.PermitsArgCount(static_cast<std::uint8_t>(fiber.count))) {
                logBounded(fiber.hash);
                return rejectClean();
            }
            const auto handler = rt.Resolve(fiber.shceResolved.targetHash);
            if (!handler) return rejectClean();
            fiber.ctx.m_pReturn = fiber.result.data();
            fiber.ctx.m_nArgCount = fiber.count;
            fiber.ctx.m_pArgs = fiber.args.data();
            fiber.ctx.m_nDataCount = 0;
            fiber.invoking = true;
            const auto fault = InvokeNativeContained(handler, &fiber.ctx);
            fiber.invoking = false;
            if (fault != 0) {
                fiber.faulted = true;
                return rejectClean();
            }
            return fiber.result.data();
        };

        // Step A: Valid call populates non-zero return slot (10 + 25 + 42 = 77)
        fInit(kHashHistScalar);
        fPush(10ULL);
        fPush(25ULL);
        auto* pValid1 = fCall();
        Check(pValid1 != nullptr && pValid1[0] == 77ULL,
              "Fail-closed safety Step A: valid native call produces non-zero return value");

        // Step B: Rejected unsupported call with caller-owned output buffer canary!
        std::uint64_t outBufCanary = 0xCAFEBABE12345678ULL;
        const int scalarBefore = gScalarHandlerCalls.load();
        const int forbBefore = gForbiddenAbiCalls.load();
        fInit(0xBAD0C0DE99990001ULL);
        fPush(reinterpret_cast<std::uint64_t>(&outBufCanary));
        fPush(0x1122334455667788ULL);
        auto* pRej = fCall();
        bool argsScrubbed = true;
        for (auto v : fiber.args) if (v != 0) argsScrubbed = false;
        Check(pRej != nullptr && (reinterpret_cast<std::uintptr_t>(pRej) % 16) == 0 &&
              pRej[0] == 0ULL && pRej[1] == 0ULL && pRej[2] == 0ULL &&
              argsScrubbed && fiber.count == 0 && fiber.hash == 0 &&
              outBufCanary == 0xCAFEBABE12345678ULL &&
              !fiber.faulted &&
              gScalarHandlerCalls.load() == scalarBefore &&
              gForbiddenAbiCalls.load() == forbBefore,
              "Fail-closed safety Step B: rejected native returns aligned zero buffer, scrubs args/state, preserves out-buffer & fiber");

        // Step C: 10,000 repeated rejected calls -> bounded deduplicated logging (1 log line, no crash/quarantine)
        for (int i = 0; i < 10000; ++i) {
            fInit(0xBAD0C0DE99990001ULL);
            fPush(static_cast<std::uint64_t>(i));
            auto* pLoop = fCall();
            if (!pLoop || pLoop[0] != 0ULL) {
                Check(false, "Repeated rejected call returned invalid/non-zero result");
                break;
            }
        }
        Check(uniqueLogLines == 1 && !fiber.faulted,
              "Fail-closed safety Step C: 10,000 repeated rejected calls bounded to 1 log entry with 0 fiber faults");

        // Step D: Same-thread reentry during active outer invocation does not clobber outer CallState
        fiber.invoking = true;
        fiber.hash = kHashHistScalar;
        fiber.count = 2;
        fiber.args[0] = 0xAAULL;
        fiber.result[0] = 0xBBULL;
        fInit(0xDEADBEEF00000002ULL);
        fPush(0x999ULL);
        auto* pReent = fCall();
        const bool outerIntact = (fiber.hash == kHashHistScalar && fiber.count == 2 &&
                                  fiber.args[0] == 0xAAULL && fiber.result[0] == 0xBBULL &&
                                  pReent != nullptr && pReent != fiber.result.data() && pReent[0] == 0ULL);
        fiber.invoking = false;
        Check(outerIntact,
              "Fail-closed safety Step D: same-thread reentry returns isolated zero buffer without clobbering outer CallState");

        // Step E: Subsequent valid call on the exact same fiber immediately succeeds after rejections!
        fInit(kHashHistScalar);
        fPush(100ULL);
        fPush(200ULL);
        auto* pValid2 = fCall();
        Check(pValid2 != nullptr && pValid2[0] == 342ULL && !fiber.faulted,
              "Fail-closed safety Step E: subsequent valid native invocation succeeds cleanly on same fiber after rejections");
    }

    // 6c. RC2 Phase 5 & Phase 7: Direct Modern Identity Invocation & Strict ABI Adaptation Contract (zero fabricated defaults!)
    {
        const auto strictRec = rt.TranslateShce(kHashHistStrict);
        const auto outcome7 = EvaluateHistoricalAbiContract(strictRec.metadata, 7u);
        const auto outcome8 = EvaluateHistoricalAbiContract(strictRec.metadata, 8u);
        const auto outcome9 = EvaluateHistoricalAbiContract(strictRec.metadata, 9u);
        Check(!outcome7.Permitted() &&
              outcome7.decision == AbiAdaptationDecision::RejectedMissingModernSlots &&
              !outcome7.fabricatedDefaultsUsed,
              "RC2 ABI Contract: Shorter historical caller (7 args vs required 8) rejected fail-closed with zero fabricated defaults");
        Check(outcome8.Permitted() &&
              outcome8.decision == AbiAdaptationDecision::StrictModernCallerAllowed &&
              !outcome8.fabricatedDefaultsUsed,
              "RC2 ABI Contract: Exact modern-arg-count caller (8 args) permitted under strict target ABI contract");
        Check(!outcome9.Permitted() && outcome9.decision == AbiAdaptationDecision::RejectedOverflowArgs,
              "RC2 ABI Contract: Overflow argument count (9 args vs max 8) rejected fail-closed");

        const std::uint64_t a8[8]{5ULL, 7ULL, 0, 0, 0, 0, 0, 1ULL};
        const std::uint64_t a7[7]{5ULL, 7ULL, 0, 0, 0, 0, 0};
        const auto rStrictOk = InvokeFullPath(rt, kHashHistStrict, a8);
        const auto rStrictRej = InvokeFullPath(rt, kHashHistStrict, a7);
        Check(rStrictOk.executed && rStrictOk.ret[0] == 54ULL && !rStrictRej.executed,
              "RC2 ABI Contract: Strict historical alias executes for 8-arg modern caller and blocks 7-arg legacy caller");

        const std::uint64_t a2[2]{12ULL, 30ULL};
        const auto rModOk = InvokeDirectModernPath(rt, kHashTargetScalar, a2);
        const auto rModRejHist = InvokeDirectModernPath(rt, kHashHistScalar, a2);
        const int forbBeforeMod = gForbiddenAbiCalls.load();
        const auto rModRejUnobs = InvokeDirectModernPath(rt, kHashUnobserved, a2);
        Check(rModOk.executed && rModOk.resolvedTarget == kHashTargetScalar && rModOk.ret[0] == 84ULL,
              "RC2 Modern SDK: Direct modern target hash executes cleanly without historical translation");
        Check(!rModRejHist.executed,
              "RC2 Modern SDK: Historical alias is rejected by direct modern invocation API (zero double translation)");
        Check(!rModRejUnobs.executed && gForbiddenAbiCalls.load() == forbBeforeMod,
              "RC2 Modern SDK: Unobserved-ABI direct target hash is rejected fail-closed by direct modern API");
    }

    // 6b. RC3 Historical ABI Compatibility Contracts: verify all 8 independently proven shifts (9 rules)
    //     + strict preservation of caller args + fail-closed rejection of invalid/unproven arities + no direct-modern adaptation
    {
        for (const auto& c : kProvenHistoricalAbiContracts) {
            const Record histRec{
                c.historicalInputHash, c.verifiedModernTargetHash,
                c.targetArgCount, c.targetArgCount, 0u, 1u,
                kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
            };
            const auto adapted = EvaluateHistoricalAbiContract(histRec, c.callerArgCount);
            const auto modernExact = EvaluateHistoricalAbiContract(histRec, c.targetArgCount);
            const auto tooFew = EvaluateHistoricalAbiContract(histRec, c.callerArgCount > 0 ? c.callerArgCount - 1u : 99u);
            const auto overflow = EvaluateHistoricalAbiContract(histRec, c.targetArgCount + 1u);

            // Direct modern hash (inputHash == targetHash) MUST NEVER be adapted for missing slots!
            const Record directModRec{
                c.verifiedModernTargetHash, c.verifiedModernTargetHash,
                c.targetArgCount, c.targetArgCount, 0u, 1u,
                kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent
            };
            const auto directShort = EvaluateHistoricalAbiContract(directModRec, c.callerArgCount);

            // Wrong target hash for same historical hash MUST NEVER match!
            const Record wrongTargetRec{
                c.historicalInputHash, c.verifiedModernTargetHash ^ 1ull,
                c.targetArgCount, c.targetArgCount, 0u, 1u,
                kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
            };
            const auto wrongTarget = EvaluateHistoricalAbiContract(wrongTargetRec, c.callerArgCount);

            bool slotsOk = (adapted.appendCount == c.appendCount) && !adapted.fabricatedDefaultsUsed &&
                           (adapted.provenContractId != nullptr);
            for (std::uint8_t i = 0; i < c.appendCount; ++i)
                slotsOk = slotsOk && (adapted.appendSlots[i] == c.appendSlots[i]);

            const bool tooFewOk = (c.callerArgCount == 4u && c.historicalInputHash == 0xC906A7DAB05C8D2Bull)
                ? (tooFew.decision == AbiAdaptationDecision::RejectedMissingModernSlots)
                : (c.callerArgCount == 5u && c.historicalInputHash == 0xC906A7DAB05C8D2Bull)
                    ? (tooFew.decision == AbiAdaptationDecision::ProvenHistoricalAbiAdapted && tooFew.appendCount == 2u)
                    : (!tooFew.Permitted());

            Check(adapted.Permitted() && adapted.decision == AbiAdaptationDecision::ProvenHistoricalAbiAdapted && slotsOk &&
                  modernExact.Permitted() && modernExact.decision == AbiAdaptationDecision::StrictModernCallerAllowed &&
                  tooFewOk &&
                  !overflow.Permitted() && overflow.decision == AbiAdaptationDecision::RejectedOverflowArgs &&
                  !directShort.Permitted() && directShort.decision == AbiAdaptationDecision::RejectedMissingModernSlots &&
                  !wrongTarget.Permitted() && wrongTarget.decision == AbiAdaptationDecision::RejectedMissingModernSlots,
                  c.contractId);
        }

        // Verify unproven historical ABI shifts (GET_PED_IN_VEHICLE_SEAT 2->3, GET_VEHICLE_NUMBER_OF_PASSENGERS 1->3)
        // remain strictly fail-closed for legacy callers while permitting exact modern callers!
        const Record pedInSeat{
            0xBB40DD2270B65366ull, 0xFD5C5BBD1FE92BB7ull, 3u, 3u, 1u, 1u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
        };
        const auto pedInSeatLegacy = EvaluateHistoricalAbiContract(pedInSeat, 2u);
        const auto pedInSeatModern = EvaluateHistoricalAbiContract(pedInSeat, 3u);
        const Record vehPassengers{
            0x24CB2137731FFE89ull, 0xDE3B10768F6103ADull, 3u, 3u, 1u, 1u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
        };
        const auto vehPassLegacy = EvaluateHistoricalAbiContract(vehPassengers, 1u);
        const auto vehPassModern = EvaluateHistoricalAbiContract(vehPassengers, 3u);
        Check(!pedInSeatLegacy.Permitted() && pedInSeatLegacy.decision == AbiAdaptationDecision::RejectedMissingModernSlots &&
              pedInSeatModern.Permitted() && pedInSeatModern.decision == AbiAdaptationDecision::StrictModernCallerAllowed &&
              !vehPassLegacy.Permitted() && vehPassLegacy.decision == AbiAdaptationDecision::RejectedMissingModernSlots &&
              vehPassModern.Permitted() && vehPassModern.decision == AbiAdaptationDecision::StrictModernCallerAllowed,
              "RC4 ABI Contract: Unproven historical ABI shifts stay strictly fail-closed for legacy arities while allowing exact modern callers");

        // A practical default is explicitly authorised; historical equivalence is not asserted.
        const Record setVehGround{
            0x49733E92263139D1ull, 0x1DE99C193C7EC64Bull, 2u, 2u, 1u, 1u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
        };
        const auto vehGroundLegacy = EvaluateHistoricalAbiContract(setVehGround, 1u);
        const auto vehGroundModern = EvaluateHistoricalAbiContract(setVehGround, 2u);
        Check(vehGroundLegacy.Permitted() && vehGroundLegacy.appendCount == 1u &&
              vehGroundLegacy.appendSlots[0] == 0x40A00000ull &&
              vehGroundLegacy.decision == AbiAdaptationDecision::AuthorisedCompatibilityDefaultAdapted &&
              vehGroundLegacy.practicalCompatibilityDefaultUsed &&
              vehGroundLegacy.provenContractId == nullptr && vehGroundLegacy.compatibilityDefaultId != nullptr &&
              vehGroundModern.Permitted() && vehGroundModern.appendCount == 0u &&
              !vehGroundModern.practicalCompatibilityDefaultUsed,
              "RC4 ground default is explicitly labelled practical, appends binary32 5.0f once and preserves two-arg calls");
        for (const auto count : {0u, 3u, 32u, 33u})
            Check(!EvaluateHistoricalAbiContract(setVehGround, count).Permitted(),
                  "RC4 ground adapter rejects invalid argument counts");
        auto badGround = setVehGround;
        badGround.targetHash ^= 1u;
        Check(!EvaluateHistoricalAbiContract(badGround, 1u).Permitted(), "RC4 ground policy rejects another target");
        badGround = setVehGround;
        badGround.minRets = badGround.maxRets = 0u;
        Check(!EvaluateHistoricalAbiContract(badGround, 1u).Permitted(), "RC4 ground policy requires Boolean return metadata");
        badGround = setVehGround;
        badGround.abiFlags &= ~kAbiFlagStrictModernAbiContract;
        Check(!EvaluateHistoricalAbiContract(badGround, 1u).Permitted(), "RC4 ground policy requires the validated strict historical contract");
        badGround = setVehGround;
        badGround.abiFlags &= ~kAbiFlagScriptSigObserved;
        Check(!EvaluateHistoricalAbiContract(badGround, 1u).Permitted(), "RC4 ground policy rejects unobserved ABI metadata");

        // Verify RC4 SET_PED_AMMO (3->4) preserves (ped, weaponHash, ammo) and appends proven unused arg3=0
        const Record setPedAmmo{
            0x14E56BC5B5DB6A19ull, 0x45FC566246B3511Bull, 4u, 4u, 0u, 0u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
        };
        const auto pedAmmoLegacy = EvaluateHistoricalAbiContract(setPedAmmo, 3u);
        const auto pedAmmoModern = EvaluateHistoricalAbiContract(setPedAmmo, 4u);
        const Record setPedAmmoDirect{
            0x45FC566246B3511Bull, 0x45FC566246B3511Bull, 4u, 4u, 0u, 0u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent
        };
        const auto pedAmmoDirectShort = EvaluateHistoricalAbiContract(setPedAmmoDirect, 3u);
        Check(pedAmmoLegacy.Permitted() &&
              pedAmmoLegacy.decision == AbiAdaptationDecision::ProvenHistoricalAbiAdapted &&
              pedAmmoLegacy.appendCount == 1u &&
              pedAmmoLegacy.appendSlots[0] == 0ull &&
              pedAmmoModern.Permitted() && pedAmmoModern.decision == AbiAdaptationDecision::StrictModernCallerAllowed &&
              !pedAmmoDirectShort.Permitted(),
              "RC4 ABI Contract: SET_PED_AMMO (3->4) appends proven unused arg3=0 and rejects direct-modern short call");

        // Verify END_TEXT_COMMAND_DISPLAY_TEXT (2->3) & SET_ENTITY_HEALTH (2->4) slot append mechanics preserve caller slots intact
        const Record endTextRec{
            0xCD015E5BB0D96A57ull, 0x25DD447A6EB3A86Full, 3u, 3u, 0u, 0u,
            kAbiFlagScriptSigObserved | kAbiFlagSigConsistent | kAbiFlagStaticHandlerPresent | kAbiFlagStrictModernAbiContract
        };
        const auto endTextOut = EvaluateHistoricalAbiContract(endTextRec, 2u);
        std::array<std::uint64_t, 8> simArgs{0x3f000000ull, 0x3e800000ull, 0xDEADBEEFull, 0xCAFEBABEull};
        std::uint32_t simCount = 2u;
        for (std::uint8_t i = 0; i < endTextOut.appendCount; ++i)
            simArgs[simCount++] = endTextOut.appendSlots[i];
        Check(simCount == 3u && simArgs[0] == 0x3f000000ull && simArgs[1] == 0x3e800000ull && simArgs[2] == 0ull,
              "RC3 ABI Contract: END_TEXT_COMMAND_DISPLAY_TEXT (2->3) preserves caller float slots and zeroes slot 2");
    }

    // 7. End-to-end native invocation benchmark + init/SHA-256 verification overhead (when real .shce.bin passed)
    if (argc >= 4) {
        std::wstring wpath(argv[1], argv[1] + std::strlen(argv[1]));
        std::array<std::uint8_t, 32> realSha{};
        ShceRuntimeResolver::ParseSha256Hex(argv[2], realSha);

        // Measure initialization + SHA-256 verification overhead over 20 cold loads
        double initTotalMs = 0.0;
        for (int i = 0; i < 20; ++i) {
            ShceRuntimeResolver tmp;
            const auto t0 = Clock::now();
            const auto err = tmp.LoadFromFile(wpath, Edition::Legacy, realSha, LookupStrategy::ImmutableHashTable);
            const auto t1 = Clock::now();
            if (err != LoadError::Ok) { Check(false, "Load real SHCE for init benchmark"); break; }
            initTotalMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
        }
        const double meanInitMs = initTotalMs / 20.0;

        // Measure resolver-only vs complete native invocation latency (1,000,000 iterations)
        const std::uint64_t a[2]{7ULL, 13ULL};
        constexpr int kIters = 1000000;
        const auto tRes0 = Clock::now();
        std::uint64_t sinkRes = 0;
        for (int i = 0; i < kIters; ++i)
            sinkRes ^= rt.TranslateShce(kHashHistScalar).targetHash;
        const auto tRes1 = Clock::now();
        const double resolverNs = std::chrono::duration<double, std::nano>(tRes1 - tRes0).count() / kIters;

        const auto tFull0 = Clock::now();
        std::uint64_t sinkFull = 0;
        for (int i = 0; i < kIters; ++i)
            sinkFull ^= InvokeFullPath(rt, kHashHistScalar, a).ret[0];
        const auto tFull1 = Clock::now();
        const double fullInvNs = std::chrono::duration<double, std::nano>(tFull1 - tFull0).count() / kIters;

        const auto tModRes0 = Clock::now();
        std::uint64_t sinkModRes = 0;
        for (int i = 0; i < kIters; ++i)
            sinkModRes ^= rt.TranslateShce(kHashTargetScalar).targetHash;
        const auto tModRes1 = Clock::now();
        const double modernResNs = std::chrono::duration<double, std::nano>(tModRes1 - tModRes0).count() / kIters;

        const auto tModFull0 = Clock::now();
        std::uint64_t sinkModFull = 0;
        for (int i = 0; i < kIters; ++i)
            sinkModFull ^= InvokeDirectModernPath(rt, kHashTargetScalar, a).ret[0];
        const auto tModFull1 = Clock::now();
        const double modernFullInvNs = std::chrono::duration<double, std::nano>(tModFull1 - tModFull0).count() / kIters;

        Check(sinkRes != 0xFFFFFFFFFFFFFFFFULL && sinkFull != 0xFFFFFFFFFFFFFFFFULL &&
              sinkModRes != 0xFFFFFFFFFFFFFFFFULL && sinkModFull != 0xFFFFFFFFFFFFFFFFULL && meanInitMs < 50.0,
              "End-to-end invocation & SHCE initialization overhead benchmarks succeeded");

        std::ostringstream js;
        js << std::fixed << std::setprecision(3);
        js << "{\n"
           << "  \"schema\": \"scripthookv-ce.rc2-invocation-benchmark.v2\",\n"
           << "  \"iterations\": " << kIters << ",\n"
           << "  \"shce_init_and_sha256_verify_mean_ms\": " << meanInitMs << ",\n"
           << "  \"historical_translation_resolver_only_mean_ns\": " << resolverNs << ",\n"
           << "  \"modern_direct_identity_resolver_only_mean_ns\": " << modernResNs << ",\n"
           << "  \"historical_translation_full_invocation_mean_ns\": " << fullInvNs << ",\n"
           << "  \"modern_direct_identity_full_invocation_mean_ns\": " << modernFullInvNs << ",\n"
           << "  \"invocation_wrapper_plus_seh_overhead_ns\": " << (fullInvNs - resolverNs) << ",\n"
           << "  \"modern_vs_historical_full_delta_ns\": " << (modernFullInvNs - fullInvNs) << ",\n"
           << "  \"gameplay_fps_notice\": \"Native dispatch microbenchmarks measure per-call resolver/SEH overhead only and do NOT linearly extrapolate to gameplay FPS; real FPS is dominated by game-thread simulation and GPU rendering.\"\n"
           << "}\n";
        std::ofstream outF(argv[3], std::ios::binary);
        outF << js.str();
        std::cout << js.str();
    }

    // RC5 lifetime: callers fetched before shutdown retain readable immutable
    // metadata; publication is revoked without freeing a concurrent reader.
    const auto &retiredSnapshot = rt.ShceResolver();
    std::atomic<bool> readerStarted{};
    std::thread reader([&] {
        readerStarted.store(true, std::memory_order_release);
        for (unsigned i=0; i<10000; ++i) {
            (void)rt.TranslateShce(kHashTargetScalar);
            (void)retiredSnapshot.Resolve(kHashTargetScalar);
        }
    });
    while (!readerStarted.load(std::memory_order_acquire)) std::this_thread::yield();
    // 8. Clean shutdown fail-closed check
    rt.ShutdownShce();
    reader.join();
    Check(retiredSnapshot.IsLoaded() && retiredSnapshot.Resolve(kHashTargetScalar).PermitsExecution(),
          "RC5 shutdown retained immutable storage for already-fetched readers");
    Check(!rt.Resolve(kHashTargetScalar), "RC5 shutdown revoked handler snapshot publication");
    {
        const std::uint64_t a[2]{1ULL, 2ULL};
        const auto r = InvokeFullPath(rt, kHashHistScalar, a);
        Check(!rt.IsShceActive() && !r.executed,
              "ShutdownShce cleanly invalidates NativeRuntime and fails closed");
    }

    std::cout << "FULL_INVOCATION_SUMMARY: passed=" << gPassed << " failed=" << gFailed << "\n";
    return gFailed == 0 ? 0 : 1;
}
