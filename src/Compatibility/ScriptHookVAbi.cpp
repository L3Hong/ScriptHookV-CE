#include "../Engine/BuildCatalog.h"
#include "scripthookv/script.h"
#include "scripthookv_ce/runtime.h"
#include "scripthookv_ce/modern_sdk.h"
#include "../Runtime/ScriptScheduler.h"
#include "../Runtime/NativeRuntime.h"
#include "../Runtime/ShceAbiAdapter.h"
#include "../Runtime/BuildBackend.h"
#include "../Runtime/GlobalRuntime.h"
#include "scripthookv_ce/pools.h"
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include "../Diagnostics/Logger.h"
#include <sstream>

#include "../Runtime/NativeFaultBoundary.h"
#include "../Runtime/KeyboardRuntime.h"
#include "../Engine/BoundedMemoryQuery.h"
#include "../Engine/MemoryValidation.h"

namespace {
#pragma warning(push)
#pragma warning(disable : 4324)
struct alignas(16) CallState {
    alignas(16) std::array<std::uint64_t, 32> args{};
    alignas(16) std::array<std::uint64_t, 32> result{};
    alignas(16) scrNativeCallContext ctx{};
    std::uint64_t hash{}, resolverGeneration{};
    scripthookv_ce::runtime::translation::Result translated{};
    scripthookv_ce::runtime::shce::ResolveResult shceResolved{};
    std::uint32_t count{};
    std::uint32_t modernExpectedArgs{};
    bool overflow{};
    bool invoking{};
    bool faulted{};          // Permanent per-fiber quarantine; nativeInit cannot retry a fault.
    bool shceActive{};       // True when translation came from independent SHCE v1 resolver
    bool modernDirect{};     // True when invoked via versioned shceModernNative*V1 direct modern API
    bool modernInitialized{};
    std::uint8_t pad_[2]{};
};
#pragma warning(pop)
static_assert(offsetof(CallState, args) % 16 == 0 && offsetof(CallState, result) % 16 == 0 &&
              offsetof(CallState, ctx) % 16 == 0);
void CALLBACK DestroyCallState(void *value) {
    delete static_cast<CallState *>(value);
}
CallState *State() noexcept {
    // FLS follows fibers, unlike thread_local: another ASI may issue nativeInit
    // while this script is suspended between nativeInit and nativeCall.
    static const DWORD index = FlsAlloc(DestroyCallState);
    if (index == FLS_OUT_OF_INDEXES) {
        OutputDebugStringA("ScriptHookV CE Native.StateAllocationFailure reason=FLS-exhausted; reject invocation\n");
        return nullptr;
    }
    auto *state = static_cast<CallState *>(FlsGetValue(index));
    if (!state) {
        std::unique_ptr<CallState> created(new (std::nothrow) CallState);
        if (!created || !FlsSetValue(index, created.get())) {
            OutputDebugStringA(
                "ScriptHookV CE Native.StateAllocationFailure reason=allocation-or-FlsSetValue; reject invocation\n");
            return nullptr;
        }
        state = created.release();
    }
    return state;
}
bool WritableVector(std::uintptr_t address) noexcept {
    if (address < 0x10000 || address > UINTPTR_MAX - 20)
        return false;
    return scripthookv_ce::game::BoundedMemoryQuery::Range(
        address, 20, [](const auto &page) noexcept { return scripthookv_ce::memory::IsWritable(page.protection); });
}
struct VectorWriteArgs {
    unsigned char *output;
    const unsigned char *temporary;
};
void CopyVectorComponents(void *raw) {
    const auto &args = *static_cast<const VectorWriteArgs *>(raw);
    std::memcpy(args.output, args.temporary, 4);
    std::memcpy(args.output + 8, args.temporary + 4, 4);
    std::memcpy(args.output + 16, args.temporary + 8, 4);
}
bool ExecutableHandler(scripthookv_ce::runtime::NativeHandler handler) noexcept {
    return scripthookv_ce::memory::IsExecutableCodePage(reinterpret_cast<const void *>(handler));
}
void LogRejectedNativeBounded(std::uint64_t incomingHash, const char *reason, std::uint32_t argCount) noexcept {
    constexpr std::size_t kMaxUniqueLogged = 64;
    struct Entry {
        std::uint64_t hash{};
        const char *reason{};
    };
    static std::mutex mu;
    static std::array<Entry, kMaxUniqueLogged> logged{};
    static std::size_t loggedCount = 0;
    static bool overflowNoted = false;

    bool shouldLog = false;
    bool logOverflow = false;
    {
        std::lock_guard<std::mutex> lock(mu);
        bool seen = false;
        for (std::size_t i = 0; i < loggedCount; ++i) {
            if (logged[i].hash == incomingHash && logged[i].reason == reason) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            if (loggedCount < kMaxUniqueLogged) {
                logged[loggedCount++] = Entry{incomingHash, reason};
                shouldLog = true;
            } else if (!overflowNoted) {
                overflowNoted = true;
                logOverflow = true;
            }
        }
    }
    if (shouldLog) {
        std::ostringstream message;
        message << "Native.RejectedFailClosed incoming=0x" << std::hex << incomingHash << std::dec
                << " args=" << argCount << " reason=" << reason << " fiberPreserved=1";
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning, message.str());
    } else if (logOverflow) {
        scripthookv_ce::log::Write(
            scripthookv_ce::log::Level::Warning,
            "Native.RejectedFailClosed uniqueLogLimitReached=64 furtherUnsupportedLogsSuppressed=1");
    }
}
} // namespace

extern "C" __declspec(dllexport) void scriptRegister(HMODULE m, void (*f)()) {
    scripthookv_ce::runtime::ScriptScheduler::Instance().Register(m, f);
}
extern "C" __declspec(dllexport) void scriptRegisterAdditionalThread(HMODULE m, void (*f)()) {
    if (!scripthookv_ce::runtime::ScriptScheduler::Instance().RegisterAdditional(m, f))
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                   "Script.AdditionalRegistrationRejected unknownModuleOrDuplicateOrStopped=1");
}
extern "C" __declspec(dllexport) void scriptUnregister(HMODULE m) {
    scripthookv_ce::runtime::ScriptScheduler::Instance().UnregisterModule(m);
}
extern "C" __declspec(dllexport) void scriptUnregisterFunction(void (*f)()) {
    scripthookv_ce::runtime::ScriptScheduler::Instance().UnregisterFunction(f);
}
extern "C" __declspec(dllexport) void scriptWait(std::uint32_t ms) {
    scripthookv_ce::runtime::ScriptScheduler::Instance().Wait(ms);
}
extern "C" __declspec(dllexport) void nativeInit(std::uint64_t h) {

    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback())
        return;
    auto *state = State();
    if (!state)
        return;
    auto &g = *state;
    if (g.invoking)
        return;
    g.hash = h;
    auto &rt = scripthookv_ce::runtime::NativeRuntime::Instance();
    g.resolverGeneration = rt.ResolverGeneration();
    if (rt.IsShceActive()) {
        g.shceActive = true;
        g.shceResolved = rt.TranslateShce(h);
        g.translated = {g.shceResolved.targetHash, g.shceResolved.status};
    } else {
        g.shceActive = false;
        g.shceResolved = {};
        g.translated = rt.Translate(h);
    }
    g.count = 0;
    g.overflow = false;
    g.modernDirect = false;
    g.modernInitialized = false;
    g.modernExpectedArgs = 0;
    g.args.fill(0);
    g.result.fill(0);
    g.ctx = {};
}
extern "C" __declspec(dllexport) void nativePush64(std::uint64_t v) {

    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback())
        return;
    auto *state = State();
    if (!state)
        return;
    auto &g = *state;
    if (g.invoking)
        return;
    if (g.count < g.args.size())
        g.args[g.count++] = v;
    else
        g.overflow = true;
}
extern "C" __declspec(dllexport) std::uint64_t *nativeCall() {

    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback()) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    auto *state = State();
    if (!state) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    auto &g = *state;
    auto &runtime = scripthookv_ce::runtime::NativeRuntime::Instance();

    if (g.invoking) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    auto reject = [&]() {
        g.result.fill(0);
        g.args.fill(0);
        g.count = 0;
        g.overflow = false;
        g.ctx = {};
        g.hash = 0;
        g.translated = {};
        g.shceResolved = {};
        g.shceActive = false;
        g.modernDirect = false;
        g.modernInitialized = false;
        g.modernExpectedArgs = 0;
        return g.result.data();
    };
    if (g.shceActive && g.resolverGeneration != runtime.ResolverGeneration()) return reject();
    const bool shceExecBlocked = g.shceActive && !g.shceResolved.PermitsExecution();
    const auto shceAbiOutcome =
        (g.shceActive && g.shceResolved.PermitsExecution())
            ? scripthookv_ce::runtime::shce::EvaluateHistoricalAbiContract(g.shceResolved.metadata, g.count)
            : scripthookv_ce::runtime::shce::AbiAdaptationOutcome{
                  scripthookv_ce::runtime::shce::AbiAdaptationDecision::DirectExactMatch, 0xFFu, 0xFFu, g.count, false};
    const bool shceArgBlocked = g.shceActive && g.shceResolved.PermitsExecution() && !shceAbiOutcome.Permitted();
    const bool unsupportedOrAbiRejected = !g.translated.PermitsLookup() || shceExecBlocked || shceArgBlocked;
    if (g.faulted || !scripthookv_ce::runtime::ScriptScheduler::Instance().IsExecutingScript()) {
        return reject();
    }
    if (g.overflow) {
        if (runtime.Production().ConfiguredOrClosed() && !g.faulted) {
            g.faulted = true;
            runtime.Production().Fail();
            scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(
                scripthookv_ce::runtime::ScriptScheduler::Instance().CurrentModule());
            scripthookv_ce::log::Write(
                scripthookv_ce::log::Level::Error,
                "Native.ProductionInputRejected argumentOverflow=1 runtimeClosed=1");
        }
        return reject();
    }
    if (unsupportedOrAbiRejected) {
        // Recoverable fail-closed rejection: do NOT invoke any handler, do NOT terminate the process or
        // quarantine the script fiber, scrub all call/arg/return state, and bound repeated logging!
        const char *reason = shceArgBlocked
            ? scripthookv_ce::runtime::shce::AbiAdaptationDecisionName(shceAbiOutcome.decision)
            : (shceExecBlocked ? "shce-unsupported-or-abi-transition" : "unsupported-native-hash");
        LogRejectedNativeBounded(g.hash, reason, g.count);
        return reject();
    }
    const auto module = scripthookv_ce::runtime::ScriptScheduler::Instance().CurrentModule();
    bool vectors = scripthookv_ce::runtime::NativeRuntime::InvocationAllowed();
    bool productionCall = false;
    scripthookv_ce::runtime::NativeHandler handler = nullptr;
    if (runtime.Production().ConfiguredOrClosed()) {
        scripthookv_ce::runtime::ProductionNativeGate::Denial denial{};
        handler = runtime.Production().Select(runtime.Resolve(g.translated.hash), module, denial);
        if (!handler) {
            g.faulted = true;
            runtime.Production().Fail();
            scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(module);
            std::ostringstream message;
            message << "Native.ProductionDenied incoming=0x" << std::hex << g.hash << " current=0x" << g.translated.hash
                    << " reason=" << scripthookv_ce::runtime::ProductionNativeGate::Name(denial) << " runtimeClosed=1";
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, message.str());
            return reject();
        }
        productionCall = true;
        vectors = true;
    }
    // The immutable handler table validated code ownership at installation.
    // Development paths remain unavailable without their explicit gate.
    if (!productionCall && !ExecutableHandler(handler)) return reject();
    const auto prepare = [&] {
        if (!g.modernDirect &&
            shceAbiOutcome.RequiresSlotAppend() &&
            g.count + shceAbiOutcome.appendCount <= g.args.size()) {
            if (shceAbiOutcome.practicalCompatibilityDefaultUsed) {
                static std::atomic_flag reported = ATOMIC_FLAG_INIT;
                if (!reported.test(std::memory_order_relaxed) && !reported.test_and_set(std::memory_order_relaxed))
                    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                        "Native.CompatibilityDefaultApplied incoming=0x49733e92263139d1 target=0x1de99c193c7ec64b slot1=0x40a00000 upwardSearchExtent=5 historicalEquivalenceProven=0");
            }
            for (std::uint8_t idx = 0; idx < shceAbiOutcome.appendCount; ++idx)
                g.args[g.count++] = shceAbiOutcome.appendSlots[idx];
        }
        // Original nativeInit clears the buffers; successful repeated nativeCall
        // retains unwritten return bytes and vector scratch. Only failure zeroes
        // results. A completed call has drained m_nDataCount back to zero.
        g.ctx.m_pReturn = g.result.data();
        g.ctx.m_nArgCount = g.count;
        g.ctx.m_pArgs = g.args.data();
        g.ctx.m_nDataCount = 0;
    };
    prepare();
    struct Invocation {
        bool &flag;
        Invocation(bool &f) : flag(f) {
            flag = true;
        }
        ~Invocation() {
            flag = false;
        }
    } scope(g.invoking);
    const auto fault = [&] { return scripthookv_ce::runtime::InvokeNativeContained(handler, &g.ctx); }();
    if (fault) {
        if (productionCall)
            runtime.Production().Fail();
        scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(module);
        g.faulted = true;
        g.ctx.m_nDataCount = 0;
        std::ostringstream message;
        message << "Native.HandlerFault incoming=0x" << std::hex << g.hash << " current=0x" << g.translated.hash
                << " exception=0x" << fault << " fiberQuarantined=1";
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, message.str());
        return reject();
    }
    if (g.ctx.m_pReturn != g.result.data() || g.ctx.m_pArgs != g.args.data() || g.ctx.m_nArgCount != g.count) {
        if (productionCall)
            runtime.Production().Fail();
        scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(module);
        g.faulted = true;
        g.ctx.m_nDataCount = 0;
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, "Native.ContextCorrupted fiberQuarantined=1");
        return reject();
    }

    const auto producedVectors = g.ctx.m_nDataCount;
    auto rejectVector = [&](const char *reason) {
        if (productionCall) {
            g.faulted = true;
            runtime.Production().Fail();
            scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(module);
        }
        std::ostringstream message;
        message << "Native.VectorRejected reason=" << reason << " incoming=0x" << std::hex << g.hash << " current=0x"
                << g.translated.hash << " count=" << std::dec << producedVectors;
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, message.str());
        return reject();
    };
    // The controlled scalar timer handler must not produce vector outputs.
    if (!vectors && g.ctx.m_nDataCount)
        return rejectVector("scalar-gate-vector-output");
    // Verified against the original 3889 DLL nativeCall: four output pointers
    // at +0x20, followed by 16-byte temporary vectors at +0x40. SDK Vector3
    // components occupy 8-byte slots, so copy only each 32-bit float.
    if (g.ctx.m_nDataCount > 4)
        return rejectVector("count-overflow");
    for (unsigned index = 0; index < g.ctx.m_nDataCount; ++index)
        if (!WritableVector(g.ctx.m_vectorSpace[index]))
            return rejectVector("destination-unwritable");
    while (g.ctx.m_nDataCount) {
        const auto index = --g.ctx.m_nDataCount;
        auto *output = reinterpret_cast<unsigned char *>(g.ctx.m_vectorSpace[index]);
        if (!output)
            return rejectVector("destination-null");
        const auto *temporary = reinterpret_cast<const unsigned char *>(g.ctx.m_vectorSpace) + 32 + index * 16;
        VectorWriteArgs writeArgs{output, temporary};
        if (scripthookv_ce::runtime::InvokeNativeContained(CopyVectorComponents, &writeArgs) != 0)
            return rejectVector("copy-failed");
    }

    g.modernInitialized = false;
    g.modernDirect = false;
    g.modernExpectedArgs = 0;
    return g.result.data();
}
extern "C" __declspec(dllexport) std::uint64_t *getGlobalPtr(std::int32_t id) {
    return scripthookv_ce::runtime::GlobalRuntime::Instance().Resolve(id);
}
extern "C" __declspec(dllexport) std::uint8_t *getScriptHandleBaseAddress(std::int32_t handle) {
    return reinterpret_cast<std::uint8_t *>(scripthookv_ce::runtime::GamePools::Instance().GetEntityAddress(handle));
}
extern "C" __declspec(dllexport) int worldGetAllPeds(std::int32_t *arr, std::int32_t arrSize) {
    return scripthookv_ce::runtime::GamePools::Instance().GetAll(scripthookv_ce::runtime::PoolKind::Peds, arr, arrSize);
}
extern "C" __declspec(dllexport) int worldGetAllVehicles(std::int32_t *arr, std::int32_t arrSize) {
    return scripthookv_ce::runtime::GamePools::Instance().GetAll(scripthookv_ce::runtime::PoolKind::Vehicles, arr,
                                                                 arrSize);
}
extern "C" __declspec(dllexport) int worldGetAllObjects(std::int32_t *arr, std::int32_t arrSize) {
    return scripthookv_ce::runtime::GamePools::Instance().GetAll(scripthookv_ce::runtime::PoolKind::Objects, arr,
                                                                 arrSize);
}
extern "C" __declspec(dllexport) int worldGetAllPickups(std::int32_t *arr, std::int32_t arrSize) {
    return scripthookv_ce::runtime::GamePools::Instance().GetAll(scripthookv_ce::runtime::PoolKind::Pickups, arr,
                                                                 arrSize);
}

extern "C" int ScriptHookVCEGetGameVersionImpl() {
    const auto *profile = scripthookv_ce::game::FindBuildProfile(scripthookv_ce::Build());
    return profile ? profile->sdkVersion : -1;
}
extern "C" __declspec(dllexport) GameVersionInfo getGameVersionInfo() {
    const auto *profile = scripthookv_ce::game::FindBuildProfile(scripthookv_ce::Build());
    if (!profile)
        return {};
    const auto &version = profile->fileVersion;
    return {version[0], version[1], version[2], version[3]};
}
extern "C" __declspec(dllexport) bool scriptsAreLaunchedUsingReloading() {
    return false;
}
// Exact reference RVA 0x7180 returns true. This grants no dispatcher permission.
extern "C" __declspec(dllexport) bool nativeCanExecuteInThisContext() {
    return true;
}
extern "C" __declspec(dllexport) void keyboardHandlerRegister(scripthookv_ce::runtime::KeyboardHandler function) {
    const bool accepted = scripthookv_ce::runtime::KeyboardRuntime::Instance().Register(function);
    scripthookv_ce::log::Write(accepted ? scripthookv_ce::log::Level::Info : scripthookv_ce::log::Level::Error,
                               accepted ? "Keyboard.Registered modulePinned=1" : "Keyboard.RegistrationRejected");
}
extern "C" __declspec(dllexport) void keyboardHandlerUnregister(scripthookv_ce::runtime::KeyboardHandler function) {
    if (!scripthookv_ce::runtime::KeyboardRuntime::Instance().Unregister(function))
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning, "Keyboard.UnregisterUnknownOrAlreadyClosed");
}

// ============================================================================
// Versioned ScriptHookV CE Modern SDK Extension API v1 (@140..@143)
// Strictly additive; zero modification to any historical SDK export (@1..@24).
// ============================================================================

extern "C" __declspec(dllexport) bool shceQueryModernRuntimeInfoV1(ShceModernRuntimeInfoV1 *outInfo) {
    if (!outInfo || outInfo->structSize < sizeof(ShceModernRuntimeInfoV1))
        return false;
    const std::uint32_t callerSize = outInfo->structSize;
    std::memset(outInfo, 0, sizeof(ShceModernRuntimeInfoV1));
    outInfo->structSize = callerSize;
    outInfo->apiVersion = 1u;
    const auto &rt = scripthookv_ce::runtime::NativeRuntime::Instance();
    if (!rt.IsShceActive()) {
        outInfo->shceLoaded = 0u;
        return true;
    }
    const auto &hdr = rt.ShceResolver().Header();
    outInfo->shceLoaded = 1u;
    outInfo->edition = static_cast<std::uint32_t>(hdr.edition);
    outInfo->recordCount = hdr.recordCount;
    outInfo->tableFlags = hdr.flags;
    const std::size_t copyLen = (hdr.buildId.size() < sizeof(outInfo->buildId) - 1)
                                    ? hdr.buildId.size()
                                    : (sizeof(outInfo->buildId) - 1);
    std::memcpy(outInfo->buildId, hdr.buildId.data(), copyLen);
    outInfo->buildId[copyLen] = '\0';
    std::memcpy(outInfo->exeSha256, hdr.exeSha256.data(), sizeof(outInfo->exeSha256));
    return true;
}

extern "C" __declspec(dllexport) bool shceModernNativeInitV1(std::uint64_t modernTargetHash,
                                                             std::uint32_t expectedArgCount) {
    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback())
        return false;
    auto *state = State();
    if (!state)
        return false;
    auto &g = *state;
    if (g.invoking || g.faulted)
        return false;

    auto clearModern = [&]() {
        g.hash = 0;
        g.translated = {};
        g.shceResolved = {};
        g.shceActive = false;
        g.modernDirect = false;
        g.modernInitialized = false;
        g.modernExpectedArgs = 0;
        g.count = 0;
        g.overflow = false;
        g.args.fill(0);
        g.result.fill(0);
        g.ctx = {};
        return false;
    };

    const auto &rt = scripthookv_ce::runtime::NativeRuntime::Instance();
    if (!rt.IsShceActive() || expectedArgCount > g.args.size())
        return clearModern();

    const auto generation = rt.ResolverGeneration();
    const auto res = rt.TranslateShce(modernTargetHash);
    // Strict modern-identity gate: MUST be a direct target-build registered hash (inputHash == targetHash),
    // never a historical alias, MUST have verified observed ABI (never UnobservedScriptAbi), and MUST
    // satisfy exact target-build ABI arg count!
    if (!res.PermitsExecution() || !res.metadata.IsDirectModernTarget() ||
        res.metadata.ContractKind() == scripthookv_ce::runtime::shce::AbiContractKind::UnobservedScriptAbi ||
        !res.metadata.PermitsArgCount(static_cast<std::uint8_t>(expectedArgCount))) {
        LogRejectedNativeBounded(
            modernTargetHash,
            !res.found
                ? "modern-sdk-unregistered-hash"
                : (!res.metadata.IsDirectModernTarget()
                       ? "modern-sdk-historical-alias-rejected"
                       : (res.metadata.ContractKind() ==
                                  scripthookv_ce::runtime::shce::AbiContractKind::UnobservedScriptAbi
                              ? "modern-sdk-unobserved-abi-rejected"
                              : "modern-sdk-abi-arg-count-mismatch")),
            expectedArgCount);
        return clearModern();
    }

    g.resolverGeneration = generation;
    g.hash = modernTargetHash;
    g.shceActive = true;
    g.shceResolved = res;
    g.translated = {res.targetHash, res.status};
    g.modernDirect = true;
    g.modernInitialized = true;
    g.modernExpectedArgs = expectedArgCount;
    g.count = 0;
    g.overflow = false;
    g.args.fill(0);
    g.result.fill(0);
    g.ctx = {};
    return true;
}

extern "C" __declspec(dllexport) bool shceModernNativePush64V1(std::uint64_t value) {
    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback())
        return false;
    auto *state = State();
    if (!state)
        return false;
    auto &g = *state;
    if (g.invoking || g.faulted || !g.modernInitialized)
        return false;
    if (g.count >= g.modernExpectedArgs || g.count >= g.args.size()) {
        g.overflow = true;
        return false;
    }
    g.args[g.count++] = value;
    return true;
}

extern "C" __declspec(dllexport) std::uint64_t *shceModernNativeCallV1() {
    if (scripthookv_ce::runtime::ScriptScheduler::InExternalCallback()) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    auto *state = State();
    if (!state) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    auto &g = *state;
    if (g.invoking) {
        alignas(16) static thread_local std::uint64_t rejected[32]{};
        std::memset(rejected, 0, sizeof rejected);
        return rejected;
    }
    if (!g.modernInitialized || g.count != g.modernExpectedArgs) {
        g.result.fill(0);
        g.args.fill(0);
        g.count = 0;
        g.overflow = false;
        g.ctx = {};
        g.hash = 0;
        g.translated = {};
        g.shceResolved = {};
        g.shceActive = false;
        g.modernDirect = false;
        g.modernInitialized = false;
        g.modernExpectedArgs = 0;
        return g.result.data();
    }
    return nativeCall();
}
