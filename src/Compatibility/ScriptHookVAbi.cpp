#include "scripthookv/script.h"
#include "scripthookv_ce/runtime.h"
#include "../Runtime/ScriptScheduler.h"
#include "../Runtime/NativeRuntime.h"
#include "../Runtime/NativeArgumentAdjustment3889.h"
#include "../Runtime/GlobalRuntime.h"
#include "scripthookv_ce/pools.h"
#include <array>
#include <cstring>
#include <memory>
#include <new>
#include "../Diagnostics/Logger.h"
#include <sstream>
#include "../Runtime/StoryGate3889.h"
#include "../Engine/GameBuildProfile3889.h"
#include "../Runtime/NativeFaultBoundary.h"
#include "../Runtime/KeyboardRuntime.h"

namespace {
struct CallState {
    std::uint64_t hash{};
    scripthookv_ce::runtime::translation::Result translated{};
    std::uint32_t count{};
    bool overflow{};
    bool invoking{};
    bool faulted{};          // Permanent per-fiber quarantine; nativeInit cannot retry a fault.
    std::uint8_t reserved{}; // explicit alignment; no implicit CallState padding
    alignas(16) std::array<std::uint64_t, 32> args{};
    alignas(16) std::array<std::uint64_t, 32> result{};
    scrNativeCallContext ctx{};
};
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
    if (!address || address > UINTPTR_MAX - 20)
        return false;
    const auto end = address + 20;
    while (address < end) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<void *>(address), &info, sizeof info) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        const auto flags = info.Protect & 0xff;
        if (flags != PAGE_READWRITE && flags != PAGE_WRITECOPY && flags != PAGE_EXECUTE_READWRITE &&
            flags != PAGE_EXECUTE_WRITECOPY)
            return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if (info.RegionSize > UINTPTR_MAX - begin || begin + info.RegionSize <= address)
            return false;
        address = begin + info.RegionSize;
    }
    return true;
}
bool ExecutableHandler(scripthookv_ce::runtime::NativeHandler handler) noexcept {
    MEMORY_BASIC_INFORMATION page{};
    if (!handler || !VirtualQuery(reinterpret_cast<void *>(handler), &page, sizeof page) || page.State != MEM_COMMIT ||
        (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto flags = page.Protect & 0xff;
    return flags == PAGE_EXECUTE || flags == PAGE_EXECUTE_READ || flags == PAGE_EXECUTE_READWRITE ||
           flags == PAGE_EXECUTE_WRITECOPY;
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
    g.translated = scripthookv_ce::runtime::NativeRuntime::Instance().Translate(h);
    g.count = 0;
    g.overflow = false;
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
        return g.result.data();
    };
    if (g.faulted || g.overflow || !g.translated.PermitsLookup() ||
        !scripthookv_ce::runtime::ScriptScheduler::Instance().IsExecutingScript()) {
        if (runtime.Production().ConfiguredOrClosed() &&
            scripthookv_ce::runtime::ScriptScheduler::Instance().IsExecutingScript() && !g.faulted) {
            g.faulted = true;
            runtime.Production().Fail();
            scripthookv_ce::runtime::ScriptScheduler::Instance().ReportFault(
                scripthookv_ce::runtime::ScriptScheduler::Instance().CurrentModule());
            scripthookv_ce::log::Write(
                scripthookv_ce::log::Level::Error,
                "Native.ProductionInputRejected overflowOrUnsupportedTranslation=1 runtimeClosed=1");
        }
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
    // ValidatedNativeContext just performed the stronger GTA image/code/page check
    // on this exact handler. Other paths retain their original page check.
    if (!productionCall) {
        if (!ExecutableHandler(handler))
            return reject();
    }
    const auto prepare = [&] {
        scripthookv_ce::runtime::nativeabi::Adjust(runtime.TranslationProfile(), g.hash,
                                                   std::span<std::uint64_t>(g.args.data(), g.count));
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
        for (unsigned component = 0; component != 3; ++component) {
            SIZE_T written{};
            if (!WriteProcessMemory(GetCurrentProcess(), output + component * 8, temporary + component * 4, 4,
                                    &written) ||
                written != 4) {
                return rejectVector("copy-failed");
            }
        }
    }

    if (productionCall) {
        static thread_local bool first{};
        if (!first) {
            first = true;
            scripthookv_ce::log::Write(
                scripthookv_ce::log::Level::Info,
                "Native.ProductionFirstCompleted handlerValidated=1 ABI=original-compatible context=owner-WAIT-fiber");
        }
    }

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
    return scripthookv_ce::runtime::story3889::ExactBuild(scripthookv_ce::Build())
               ? scripthookv_ce::game::legacy3889::ScriptHookVersion
               : -1;
}
extern "C" __declspec(dllexport) GameVersionInfo getGameVersionInfo() {
    // Original RVA 0x125f0 returns four uint16 file-version components in RAX.
    const auto &version = scripthookv_ce::game::legacy3889::FileVersion;
    return scripthookv_ce::runtime::story3889::ExactBuild(scripthookv_ce::Build())
               ? GameVersionInfo{version[0], version[1], version[2], version[3]}
               : GameVersionInfo{};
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
