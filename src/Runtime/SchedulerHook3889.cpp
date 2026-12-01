#include "EntityPoolBuildPolicy.h"
#include "../Graphics/DevelopmentGraphics.h"
#include "../Graphics/ScriptReloadTracker.h"
#include "../Engine/GameBuildProfile3889.h"
#include "../Engine/GameBuildContextWin.h"
#include "../Engine/BuildFingerprint.h"
#include "SchedulerHook.h"
#include "ScriptThreadContext3889.h"
#include "ScriptThreadPool3889.h"
#include "Program3889.h"
#include "DispatchBootstrap.h"
#include "ScriptScheduler.h"
#include "PluginManager.h"
#include "KeyboardRuntime.h"
#include "AsiDiscovery.h"
#include "StoryGate3889Win.h"
#include "NativeTurnCheck3889.h"
#include "HandlerValidationCache.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
#include "EntityPoolRuntime.h"
#endif
#include "../Diagnostics/Logger.h"
#include "scripthookv_ce/runtime.h"
#include "scripthookv_ce/scheduler_hook.h"
#include <array>
#include <cstring>
#include <mutex>
#include <string>
#include <filesystem>
#include <sstream>
#include <iomanip>
namespace scripthookv_ce::runtime {
bool IsBuiltinStoryValidator(ScriptHookVCEStoryModeValidator) noexcept;
}
#pragma comment(linker, "/export:ScriptHookVCEProductionPolicyV1,@126")
extern "C" __declspec(dllexport) std::uint32_t __cdecl ScriptHookVCEProductionPolicyV1() noexcept {
    return 1;
}
namespace {
using namespace scripthookv_ce::runtime;
bool ValidatedNativeContext(void *, HMODULE, NativeHandler) noexcept;
[[maybe_unused]] void StopProduction(void *) noexcept;
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
bool CapturePoolTurn(void *, development_pools3889::WaitTurn &) noexcept;
bool CurrentPoolTurn(void *, const development_pools3889::WaitTurn &) noexcept;
void PoolConversionFault(void *, HMODULE) noexcept;
void PoolEnumerationEvidence(void *, const development_pools3889::WaitTurn &, development_pools3889::Kind, int,
                             unsigned, unsigned, development_pools3889::Failure, bool) noexcept;
#endif
struct Configuration {
    std::uintptr_t base{}, program{}, slot{};
    void *thread{};
    std::uint32_t id{};
    DWORD owner{};
    ScriptHookVCEStoryModeValidator story{};
    const scripthookv_ce::game::GameBuildContext *game{scripthookv_ce::game::GetGameBuildContext()};
} configuration;
thread_local SIZE_T lastReadTransferred{};
std::mutex installation;
std::atomic<std::uintptr_t> storyBase{};
bool Read(void *, std::uintptr_t address, void *output, std::size_t size) {
    lastReadTransferred = 0;
    if (!address || address > UINTPTR_MAX - size) {
        SetLastError(ERROR_INVALID_ADDRESS);
        return false;
    }
    SIZE_T done{};
    const auto success =
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address), output, size, &done);
    lastReadTransferred = done;
    if (success && done != size)
        SetLastError(ERROR_PARTIAL_COPY);
    return success && done == size;
}
const registration3889::Reader reader{Read, nullptr};
bool ScriptContext(const Configuration &config) noexcept {
    if (!config.game || config.game->base != config.base)
        return false;
    if (GetCurrentThreadId() != config.owner || !config.story || !config.story())
        return false;
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    if (!tls.snapshot.valid || tls.snapshot.contextFlag != 1 || tls.snapshot.activeThread != config.thread)
        return false;
    void *active{};
    if (!Read(nullptr, config.game->activeScript, &active, sizeof active) || active != config.thread)
        return false;
    std::array<threads3889::Thread, 4096> threads{};
    const auto result = threads3889::Enumerate(reader, config.base, threads);
    if (result.malformed || result.truncated)
        return false;
    for (std::size_t i = 0; i < result.written; ++i)
        if (threads[i].address == reinterpret_cast<std::uintptr_t>(config.thread) && threads[i].id == config.id &&
            threads[i].hash == program3889::MainPersistentHash)
            return true;
    return false;
}
std::uintptr_t Lookup(const Configuration &config) noexcept {

    if (!config.game || config.game->base != config.base)
        return 0;
    using LookupFn = std::uintptr_t(__fastcall *)(std::uintptr_t, std::uint32_t);
    return reinterpret_cast<LookupFn>(config.game->programLookup)(config.game->programTable,
                                                                  program3889::MainPersistentHash);
}
bool Validate(void *raw) noexcept {
    const auto &config = *static_cast<const Configuration *>(raw);
    // Interpreter opcode 0x2C: RVA 0x1677617 is `41 FF D0` (call r8),
    // returning to scripthookv_ce::game::legacy3889::NativeReturn. Reject a direct thunk call from a worker/plugin.
    if (!config.game || (SchedulerHook::CurrentCaller() && SchedulerHook::CurrentCaller() != config.game->nativeReturn))
        return false;
    if (!ScriptContext(config) || Lookup(config) != config.program)
        return false;
    std::uintptr_t array{};
    std::uint32_t count{};
    return Read(nullptr, config.program + scripthookv_ce::game::legacy3889::ProgramNatives, &array, 8) &&
           Read(nullptr, config.program + scripthookv_ce::game::legacy3889::ProgramNativeCount, &count, 4) &&
           count > 0 && count <= 65536 && config.slot >= array && (config.slot - array) % 8 == 0 &&
           (config.slot - array) / 8 < count;
}
bool ExactImage(const scripthookv_ce::BuildInfo &build) noexcept {
    return story3889::ExactBuild(build);
}
bool Executable(std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void *>(address), &info, sizeof info) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto flags = info.Protect & 0xff;
    return flags == PAGE_EXECUTE || flags == PAGE_EXECUTE_READ || flags == PAGE_EXECUTE_READWRITE ||
           flags == PAGE_EXECUTE_WRITECOPY;
}
struct BootstrapConfiguration {
    std::uintptr_t base{};
    ScriptHookVCEStoryModeValidator story{};
    const scripthookv_ce::game::GameBuildContext *game{};
} bootstrap;
bool DispatchEntry(void *raw, void *thread, std::uintptr_t caller) noexcept {
    const auto &config = *static_cast<BootstrapConfiguration *>(raw);
    if (!config.game || caller != config.game->dispatchReturn)
        return false;
    std::uint32_t hash{};
    if (!thread ||
        !story3889::Read(
            reader, reinterpret_cast<std::uintptr_t>(thread) + scripthookv_ce::game::legacy3889::ThreadHash, hash) ||
        hash != program3889::MainPersistentHash)
        return false;
    std::array<threads3889::Thread, 4096> threads{};
    const auto result = threads3889::Enumerate(reader, config.base, threads);
    if (result.malformed || result.truncated)
        return false;
    for (std::size_t i = 0; i < result.written; ++i)
        if (threads[i].address == reinterpret_cast<std::uintptr_t>(thread) && threads[i].id)
            return true;
    return false;
}
bool BindingAlive(void *raw, const DispatchBootstrap::Binding &binding) noexcept {
    const auto &config = *static_cast<BootstrapConfiguration *>(raw);
    Configuration candidate{config.base,    binding.program, reinterpret_cast<std::uintptr_t>(binding.slot),
                            binding.thread, binding.id,      GetCurrentThreadId(),
                            config.story};
    if (Lookup(candidate) != binding.program ||
        !program3889::MatchesPersistentIdentity(reader, reinterpret_cast<std::uintptr_t>(binding.thread), binding.id,
                                                binding.program))
        return false;
    std::uintptr_t array{};
    std::uint32_t count{};
    return Read(nullptr, binding.program + scripthookv_ce::game::legacy3889::ProgramNatives, &array, 8) &&
           Read(nullptr, binding.program + scripthookv_ce::game::legacy3889::ProgramNativeCount, &count, 4) && count &&
           count <= 65536 && candidate.slot >= array && (candidate.slot - array) % 8 == 0 &&
           (candidate.slot - array) / 8 < count;
}
bool FindBinding(void *raw, void *thread, DispatchBootstrap::Binding &binding) noexcept {
    const auto &config = *static_cast<BootstrapConfiguration *>(raw);
    const auto selected =
        program3889::SelectPersistentCandidate(reader, reinterpret_cast<std::uintptr_t>(thread), config.story);
    if (selected == program3889::Candidate::Unavailable)
        return false;
    if (selected == program3889::Candidate::Unrelated) {
        binding = {};
        return true;
    }
    Configuration candidate{config.base, 0, 0, thread, 0, GetCurrentThreadId(), config.story};
    if (!Read(nullptr, reinterpret_cast<std::uintptr_t>(thread) + scripthookv_ce::game::legacy3889::ThreadId,
              &candidate.id, 4))
        return false;
    candidate.program = Lookup(candidate);
    if (!candidate.program || !program3889::MatchesPersistentIdentity(reader, reinterpret_cast<std::uintptr_t>(thread),
                                                                      candidate.id, candidate.program))
        return false;
    // Returning an existing installed slot permits reload monitoring without
    // searching for the original handler, which our current thunk replaced.
    std::uintptr_t array{};
    std::uint32_t count{};
    if (!Read(nullptr, candidate.program + scripthookv_ce::game::legacy3889::ProgramNatives, &array, 8) ||
        !Read(nullptr, candidate.program + scripthookv_ce::game::legacy3889::ProgramNativeCount, &count, 4) || !count ||
        count > 65536)
        return false;
    const auto wait = registration3889::Find(reader, config.base, program3889::WaitHash);
    if (wait.malformed || !wait.handler || !Executable(wait.handler))
        return false;
    candidate.slot = program3889::FindUniqueNativeSlot(reader, candidate.program, wait.handler);
    static DispatchBootstrap::Binding previous{}; // Only touched on dispatch owner.
    if (!candidate.slot && previous.program == candidate.program && previous.thread == thread &&
        previous.id == candidate.id && BindingAlive(raw, previous)) {
        binding = previous;
        return true;
    }
    if (!candidate.slot)
        return false;
    binding = {reinterpret_cast<NativeHandler *>(candidate.slot), reinterpret_cast<NativeHandler>(wait.handler),
               candidate.program, thread, candidate.id};
    previous = binding;
    return true;
}
bool WaitContext(void *raw, const DispatchBootstrap::Binding &binding, std::uintptr_t caller) noexcept {
    const auto &config = *static_cast<BootstrapConfiguration *>(raw);
    Configuration candidate{config.base,    binding.program, reinterpret_cast<std::uintptr_t>(binding.slot),
                            binding.thread, binding.id,      GetCurrentThreadId(),
                            config.story};
    return config.game && caller == config.game->nativeReturn && ScriptContext(candidate) && BindingAlive(raw, binding);
}
thread_local const char *freshNativeFailure = "None";
const char *NativeFailureDetail(void *) noexcept {
    return freshNativeFailure;
}
bool FrameCounter(void *, std::uint32_t &) noexcept {
    return false;
}
bool WaitNativeContext(void *raw, const DispatchBootstrap::Binding &binding, std::uintptr_t caller) noexcept {
    const auto &config = *static_cast<BootstrapConfiguration *>(raw);
    freshNativeFailure = "ProfileOrCaller";
    if (!config.game || config.game->base != config.base || caller != config.game->nativeReturn)
        return false;
    // Custom validators retain their complete policy. Only the verified built-in
    // Story gate can reuse membership proven at this WAIT boundary.
    if (!IsBuiltinStoryValidator(config.story))
        return WaitContext(raw, binding, caller);
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    freshNativeFailure = "TlsOrOwner";
    if (tls.windowsThreadId != GetCurrentThreadId() || !tls.snapshot.valid || tls.snapshot.contextFlag != 1 ||
        tls.snapshot.activeThread != binding.thread)
        return false;
    const auto objects = [&] {
        return turn3889::Check(reader, *config.game, reinterpret_cast<std::uintptr_t>(binding.thread), binding.id);
    }();
    freshNativeFailure = turn3889::Name(objects);
    if (objects != turn3889::Rejection::None)
        return false;
    // Full WaitContext performed the real locked lookup at THIS entry. GTA's
    // wrapper retains its selected program across the interpreter call and this
    // nested WAIT callback. Reuse only that dynamic binding, never across returns.
    freshNativeFailure = "ProgramBinding";
    {
        if (!program3889::TurnBindingFields(reader, binding.program, reinterpret_cast<std::uintptr_t>(binding.slot)))
            return false;
    }
    freshNativeFailure = "None";
    return true;
}
void GraphicsProgramInstalled(void *, const DispatchBootstrap::Binding &binding) noexcept {
    static scripthookv_ce::graphics::ScriptReloadTracker identity;
    if (!identity.Installed(binding.program, binding.slot, binding.thread, binding.id))
        return;
    try {
        scripthookv_ce::graphics::DevelopmentGraphicsInstance().Backend().RequestScriptReload();
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                   "Graphics.ScriptReload confirmedProgramReplacement=1 cleanup=render-owner-queued");
    } catch (...) {
        OutputDebugStringA("ScriptHookV CE graphics reload observer reporting failed\n");
    }
}
void BootstrapEvent(void *, const char *event) noexcept {
    try {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                   std::string(event) + " tid=" + std::to_string(GetCurrentThreadId()));
        if (std::strcmp(event, "Wait.ContextValidated") == 0) {
            const auto tls = thread3889::InspectCurrentThreadDetailed();
            scripthookv_ce::log::Write(
                scripthookv_ce::log::Level::Info,
                "Wait.Tls active=" + std::to_string(reinterpret_cast<std::uintptr_t>(tls.snapshot.activeThread)) +
                    " flag=" + std::to_string(tls.snapshot.contextFlag));
            if (!DispatchBootstrap::Instance().ValidateWaitCallback() ||
                !ConfigureRegistration3889(scripthookv_ce::Build())) {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                           "Native.ActivationRejected stopBeforeAsiLoad=1");
                ScriptScheduler::Instance().Shutdown();
                DispatchBootstrap::Instance().Stop();
                return;
            }
            if (!NativeRuntime::Instance().Production().Configure(NativeRuntime::Instance().TranslationProfile(),
                                                                  ValidatedNativeContext, StopProduction, nullptr)) {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                           "Native.ProductionPolicyRejected stopBeforeAsiLoad=1");
                StopProduction(nullptr);
                return;
            }
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "Native.ProductionPolicyReady build=3889 source=validated-WAIT "
                                       "loaderAdmissionRequired=1 freshContextPerCall=1 developmentIni=ignored");
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
            if (!ConfigureWindowsDevelopmentPools(
                    bootstrap.game,
                    {CapturePoolTurn, CurrentPoolTurn, PoolConversionFault, nullptr, PoolEnumerationEvidence})) {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                           "Pools.DevelopmentBindingRejected poolExportsDisabled=1");
            } else {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                           "Pools.DevelopmentBindingReady synchronousOwnerOnly=1 admittedAsiRequired=1 "
                                           "liveValidation=unverified");
            }
#endif
            static AsiDiscovery discovery;
            // The executable location is independent of DLL location and CWD.
            // Failed/missing/empty discovery is terminal for this runtime lifetime.
            if (discovery.Status() == AsiDiscovery::State::Pending) {
                wchar_t path[32768]{};
                const auto length = GetModuleFileNameW(nullptr, path, 32768);
                const std::filesystem::path executable = length && length < 32768 ? path : L"";
                if (discovery.Attempt(executable,
                                      [](const auto &paths) { return PluginManager::Instance().LoadPaths(paths); })) {
                    const auto state = discovery.Status();
                    const char *label = state == AsiDiscovery::State::Ready     ? "ASI.DiscoveryReady"
                                        : state == AsiDiscovery::State::Missing ? "ASI.DirectoryMissing"
                                        : state == AsiDiscovery::State::Empty   ? "ASI.DirectoryEmpty"
                                                                                : "ASI.DiscoveryFailed";
                    scripthookv_ce::log::Write(
                        state == AsiDiscovery::State::Failed ? scripthookv_ce::log::Level::Error
                                                             : scripthookv_ce::log::Level::Info,
                        std::string(label) + " attempts=1 retries=disabled root=" + discovery.RootDirectory().string() +
                            " asiDirectory=" + discovery.Directory().string() +
                            " duplicatesSkipped=" + std::to_string(discovery.Duplicates()));
                }
            }
            auto &keyboard = KeyboardRuntime::Instance();
            HWND inputWindow{};
            if (keyboard.HasCallbacks())
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                           "Keyboard.BindingSource originalDllRow=102 slot=" +
                                               std::to_string(bootstrap.game ? bootstrap.game->inputWindowSlot : 0) +
                                               " installer=" + std::to_string(GetCurrentThreadId()));
            if (keyboard.HasCallbacks() &&
                (!bootstrap.game || !bootstrap.game->inputWindowSlot ||
                 !scripthookv_ce::game::Memory(bootstrap.game->base, bootstrap.game->inputWindowSlot,
                                               scripthookv_ce::game::PageRole::ProfileData) ||
                 !Read(nullptr, bootstrap.game->inputWindowSlot, &inputWindow, sizeof inputWindow) ||
                 !keyboard.Bind(inputWindow))) {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                           "Keyboard.WindowBindRejected; stop before script execution");
                ScriptScheduler::Instance().Shutdown();
                DispatchBootstrap::Instance().Stop();
            }
        } else if (std::strcmp(event, "Bootstrap.Removed") == 0) {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
            DisableWindowsDevelopmentPools();
#endif
            NativeRuntime::Instance().Production().Close();

            if (!KeyboardRuntime::Instance().Close())
                scripthookv_ce::log::Write(
                    scripthookv_ce::log::Level::Error,
                    "Keyboard.RestoreDeferred ownershipConflict=1 runtimeAndCallbacksRetained=1");
            PluginManager::Instance().UnloadAll();
        } else if (std::strcmp(event, "ASI.FaultStop") == 0) {
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
            DisableWindowsDevelopmentPools();
#endif
            NativeRuntime::Instance().Production().Close();
        }
    } catch (...) {
    }
}
void BootstrapDiagnostic(void *, const bootstrap3889::Diagnostic &d) noexcept {
    try {
        std::ostringstream text;
        text << "Bootstrap.Diagnostic reason=" << d.reason << " branch=" << d.branch << " api=" << d.api
             << " tid=" << GetCurrentThreadId() << " base=0x" << std::hex << d.base << " address=0x" << d.address
             << " rva=";
        if (d.base && d.address >= d.base && d.address - d.base < scripthookv_ce::game::legacy3889::ImageSize)
            text << "0x" << d.address - d.base;
        else
            text << "n/a";
        text << " expected=0x" << d.expected << " observed=0x" << d.observed << " replacement=0x" << d.replacement
             << " vtable=0x"
             << (d.vtable ? d.vtable
                 : d.base ? d.base + bootstrap3889::VtableRva
                          : 0)
             << " slot=0x"
             << (d.slot   ? d.slot
                 : d.base ? d.base + bootstrap3889::SlotRva
                          : 0)
             << " region=0x" << reinterpret_cast<std::uintptr_t>(d.memory.BaseAddress) << " regionSize=0x"
             << d.memory.RegionSize << " allocation=0x" << reinterpret_cast<std::uintptr_t>(d.memory.AllocationBase)
             << " state=0x" << d.memory.State << " protection=0x" << d.memory.Protect << " writableProtection=0x"
             << d.writableProtection << " protectPrevious=0x" << d.protectPrevious << " restoreRequested=0x"
             << d.restoreRequested << " type=0x" << d.memory.Type << std::dec << " win32Error=" << d.error
             << " queryError=" << d.queryError << " restoreError=" << d.restoreError
             << " ntstatus=not_available source=Win32"
             << " atomicAttempted=" << d.atomicAttempted << " atomicMatched=" << d.atomicMatched
             << " rollbackAttempted=" << d.rollbackAttempted << " rollbackMatched=" << d.rollbackMatched
             << " rollbackObserved=0x" << std::hex << d.rollbackObserved << std::dec
             << " neighborsChecked=" << d.neighborsChecked << " neighborsUnchanged=" << d.neighborsUnchanged
             << " neighborIndex=" << d.neighborIndex << " neighborExpected=0x" << std::hex << d.neighborExpected
             << " neighborObserved=0x" << d.neighborObserved << std::dec
             << " bootstrapState=" << static_cast<unsigned>(DispatchBootstrap::Instance().Status())
             << " manualState=" << static_cast<unsigned>(SchedulerHook::Instance().Status());
        if (std::strcmp(d.api, "ReadProcessMemory") == 0)
            text << " transferred="
                 << (std::strncmp(d.branch, "Swap.Neighbors", 14) == 0 ? d.transferred : lastReadTransferred);
        if (d.byteCount) {
            text << " expectedBytes=";
            for (std::size_t i = 0; i < d.byteCount; ++i)
                text << std::hex << std::setw(2) << std::setfill('0') << unsigned(d.expectedBytes[i]);
            text << " observedBytes=";
            for (std::size_t i = 0; i < d.byteCount; ++i)
                text << std::hex << std::setw(2) << std::setfill('0') << unsigned(d.observedBytes[i]);
        }
        scripthookv_ce::log::Write(
            d.reason && (std::strcmp(d.reason, "Verified") == 0 || std::strcmp(d.reason, "Installed") == 0)
                ? scripthookv_ce::log::Level::Info
                : scripthookv_ce::log::Level::Error,
            text.str());
    } catch (...) {
    }
}
} // namespace
namespace scripthookv_ce::runtime {
bool ConfigureStoryGate3889(std::uintptr_t base) noexcept {
    if (!ExactImage(scripthookv_ce::Build()) || !base ||
        base > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ImageSize)
        return false;
    std::uintptr_t expected{};
    return storyBase.compare_exchange_strong(expected, base) || expected == base;
}
story3889::Result InspectStoryGate3889() noexcept {
    if (!ExactImage(scripthookv_ce::Build()))
        return {story3889::Reason::WrongBuild};
    const auto base = storyBase.load();
    if (!story3889::Evidence(reader, base))
        return {story3889::Reason::CodeMismatch};
    return story3889::Inspect(reader, base, scripthookv_ce::game::GetGameBuildContext());
}
namespace {
bool __cdecl BuiltinStoryValidator() noexcept {
    return InspectStoryGate3889().Allowed();
}
} // namespace
bool IsBuiltinStoryValidator(ScriptHookVCEStoryModeValidator validator) noexcept {
    return validator == BuiltinStoryValidator;
}
bool ArmVerifiedStoryBootstrap3889() noexcept {
    return ScriptHookVCEArmStoryModeBootstrapV1(BuiltinStoryValidator);
}
} // namespace scripthookv_ce::runtime
namespace {
thread_local const char *nativeContextFailure = "None";
void StopProduction(void *) noexcept {
    NativeRuntime::Instance().Production().Close();
    try {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, std::string("Native.ProductionStop context=") +
                                                                          nativeContextFailure +
                                                                          " ownerDrainRequested=1");
    } catch (...) {
    }
    ScriptScheduler::Instance().Shutdown();
    DispatchBootstrap::Instance().Stop();
}
bool ValidatedNativeContext(void *, HMODULE module, NativeHandler handler) noexcept {

    const auto *game = scripthookv_ce::game::GetGameBuildContext();
    nativeContextFailure = "BuildOrModule";
    if (!module || !game || game != bootstrap.game || !ExactImage(scripthookv_ce::Build()))
        return false;
    nativeContextFailure = "ModuleOwnership";
    if (ScriptScheduler::Instance().CurrentModule() != module)
        return false;
    nativeContextFailure = "ScriptFunctionOwnership";
    {
        if (!ScriptScheduler::Instance().CurrentFunctionBelongsToModule(module))
            return false;
    }
    if (!DispatchBootstrap::Instance().ValidateExecutingScript()) {
        nativeContextFailure = DispatchBootstrap::Instance().NativeFailure();
        return false;
    }
    nativeContextFailure = "HandlerImageOrPage";
    {
        if (handler) {
            static thread_local HandlerValidationCache<> cache;
            const HandlerValidationToken token{
                reinterpret_cast<std::uintptr_t>(game), reinterpret_cast<std::uintptr_t>(module),
                DispatchBootstrap::Instance().NativeTurnId(), NativeRuntime::Instance().ResolverGeneration(),
                nativeValidationEpoch.load(std::memory_order_acquire)};
            const auto result = cache.Check(
                token, reinterpret_cast<std::uintptr_t>(handler),
                [&](std::uintptr_t address) noexcept {
                    MEMORY_BASIC_INFORMATION page{};
                    if (!game->ContainsCode(address) ||
                        !scripthookv_ce::game::Memory(game->base, address, scripthookv_ce::game::PageRole::Code, &page))
                        return HandlerPageValidation{};
                    return HandlerPageValidation{true, (page.Protect & 255) != PAGE_EXECUTE};
                },
                [](std::uintptr_t address, unsigned char &byte) noexcept { return Read(nullptr, address, &byte, 1); });

            if (!result.allowed || token.lifecycle != nativeValidationEpoch.load(std::memory_order_acquire) ||
                token.registry != NativeRuntime::Instance().ResolverGeneration() ||
                token.turn != DispatchBootstrap::Instance().NativeTurnId())
                return false;
        }
    }
    nativeContextFailure = "None";
    return true;
}
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
bool CurrentPoolTurn(void *, const development_pools3889::WaitTurn &token) noexcept {
    auto &scheduler = ScriptScheduler::Instance();
    auto &runtime = NativeRuntime::Instance();
    return token.owner == GetCurrentThreadId() && token.game && token.game == bootstrap.game &&
           token.game == scripthookv_ce::game::GetGameBuildContext() && scheduler.IsExecutingScript() &&
           !scheduler.HasFaults() && scheduler.CurrentModule() == token.module && GetCurrentFiber() == token.fiber &&
           runtime.Production().AdmitsModule(token.module) && token.turn &&
           DispatchBootstrap::Instance().NativeTurnId() == token.turn &&
           token.lifecycle == nativeValidationEpoch.load(std::memory_order_acquire) &&
           token.registry == runtime.ResolverGeneration();
}
bool CapturePoolTurn(void *, development_pools3889::WaitTurn &out) noexcept {
    auto &scheduler = ScriptScheduler::Instance();
    auto &runtime = NativeRuntime::Instance();
    const auto module = scheduler.CurrentModule();
    if (!module || scheduler.HasFaults() || !ValidatedNativeContext(nullptr, module, nullptr))
        return false;
    if (!runtime.Production().AdmitsModule(module))
        return false;
    out = {bootstrap.game,
           module,
           GetCurrentFiber(),
           GetCurrentThreadId(),
           DispatchBootstrap::Instance().NativeTurnId(),
           nativeValidationEpoch.load(std::memory_order_acquire),
           runtime.ResolverGeneration()};
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    if (!tls.snapshot.valid || tls.snapshot.contextFlag != 1 || !tls.tlsBlock || !tls.snapshot.activeThread)
        return false;
    out.tls = tls.tlsBlock;
    out.script = reinterpret_cast<std::uintptr_t>(tls.snapshot.activeThread);
    return CurrentPoolTurn(nullptr, out);
}
void PoolEnumerationEvidence(void *, const development_pools3889::WaitTurn &call, development_pools3889::Kind kind,
                             int returned, unsigned reused, unsigned allocated, development_pools3889::Failure failure,
                             bool current) noexcept {
    try {
        scripthookv_ce::log::Write(
            scripthookv_ce::log::Level::Info,
            "Pools.Enumeration kind=" + std::to_string(static_cast<unsigned>(kind)) +
                " returned=" + std::to_string(returned) + " reused=" + std::to_string(reused) +
                " allocated=" + std::to_string(allocated) +
                " failure=" + std::to_string(static_cast<unsigned>(failure)) + " owner=" + std::to_string(call.owner) +
                " fiber=" + std::to_string(reinterpret_cast<std::uintptr_t>(call.fiber)) +
                " turn=" + std::to_string(call.turn) + " tls=" + std::to_string(call.tls) +
                " script=" + std::to_string(call.script) + " lifecycle=" + std::to_string(call.lifecycle) +
                " registry=" + std::to_string(call.registry) + " contextCurrent=" + std::to_string(current ? 1 : 0));
    } catch (...) {
    } // Diagnostic failure cannot change conversion/runtime state.
}
void PoolConversionFault(void *, HMODULE module) noexcept {
    NativeRuntime::Instance().Production().Close();
    ScriptScheduler::Instance().ReportFault(module);
    DispatchBootstrap::Instance().Stop();
    try {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                   "Pools.ConversionFault helperNotRetried=1 ownerDrainRequested=1");
    } catch (...) {
    }
}
#endif
} // namespace
extern "C" bool __cdecl ScriptHookVCEArmStoryModeBootstrapV1(ScriptHookVCEStoryModeValidator story) noexcept {
    std::lock_guard lock(installation);
    SetLastError(ERROR_SUCCESS);
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"GTA5.exe"));
    const auto baseError = base ? ERROR_SUCCESS : GetLastError();
    auto reject = [&](const char *reason, const char *branch, std::uintptr_t address = 0, const char *api = "none",
                      DWORD error = 0) {
        bootstrap3889::Diagnostic d{};
        d.base = base;
        d.address = address;
        d.reason = reason;
        d.branch = branch;
        d.api = api;
        d.error = error;
        bootstrap3889::Emit(BootstrapDiagnostic, nullptr, d);
        return false;
    };
    // Installer may be the loader worker. TLS is observed, never required or
    // installed here; GTA function calls remain confined to verified dispatch.
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    try {
        scripthookv_ce::log::Write(
            scripthookv_ce::log::Level::Info,
            "Bootstrap.InstallerContext tid=" + std::to_string(GetCurrentThreadId()) +
                " tlsStatus=" + std::to_string(static_cast<unsigned>(tls.status)) +
                " active=" + std::to_string(reinterpret_cast<std::uintptr_t>(tls.snapshot.activeThread)) +
                " flag=" + std::to_string(tls.snapshot.contextFlag) +
                " isFiber=" + std::to_string(IsThreadAFiber() ? 1 : 0) + " gtaCalls=0 scriptContextRequired=0");
    } catch (...) {
    }
    if (!story)
        return reject("NullValidator", "Precondition.Validator");
    SetLastError(ERROR_SUCCESS);
    if (!Executable(reinterpret_cast<std::uintptr_t>(story)))
        return reject("NonExecutableValidator", "Precondition.ValidatorPage", reinterpret_cast<std::uintptr_t>(story),
                      "VirtualQuery", GetLastError());
    if (!ExactImage(scripthookv_ce::Build()))
        return reject("WrongBuild", "Precondition.Build");
    if (scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown)
        return reject("ShuttingDown", "Precondition.RuntimeState");
    if (SchedulerHook::Instance().Status() != SchedulerHook::State::Uninstalled)
        return reject("ManualHookConflict", "Precondition.ManualHook");
    if (DispatchBootstrap::Instance().Status() != DispatchBootstrap::State::Empty)
        return reject("BootstrapConflict", "Precondition.BootstrapState");
    // The bootstrap validator permits memory inspection only, never GTA calls.
    if (!story())
        return reject("StoryGateRejected", "Precondition.StoryGate");
    if (!base)
        return reject("ModuleMissing", "Precondition.GtaBase", 0, "GetModuleHandleW", baseError);
    if (base > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ImageSize)
        return reject("InvalidImageRange", "Precondition.ImageRange", base);
    const auto *game = scripthookv_ce::game::InitializeGameBuildContext(scripthookv_ce::Build(), base);
    if (!game)
        return reject("CompatibilityRejected", "Precondition.AddressResolver", base);
    // Resolver activation is deferred to the first validated owner WAIT callback.
    if (!bootstrap3889::VerifyCode(reader, base, BootstrapDiagnostic, nullptr) ||
        !bootstrap3889::VerifyVtable(reader, base, BootstrapDiagnostic, nullptr))
        return false;
    HMODULE runtime{}, validator{};
    SetLastError(ERROR_SUCCESS);
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&DispatchBootstrap::Callback), &runtime))
        return reject("PinFailed", "Pin.Runtime", reinterpret_cast<std::uintptr_t>(&DispatchBootstrap::Callback),
                      "GetModuleHandleExW", GetLastError());
    SetLastError(ERROR_SUCCESS);
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(story), &validator))
        return reject("PinFailed", "Pin.Validator", reinterpret_cast<std::uintptr_t>(story), "GetModuleHandleExW",
                      GetLastError());
    bootstrap = {base, story, game};
    return DispatchBootstrap::Instance().Arm(reinterpret_cast<DispatchBootstrap::Tick *>(game->tickSlot),
                                             reinterpret_cast<DispatchBootstrap::Tick>(game->tick),
                                             {DispatchEntry, FindBinding, WaitContext, BindingAlive, BootstrapEvent,
                                              &bootstrap, BootstrapDiagnostic, base, WaitNativeContext,
                                              NativeFailureDetail, FrameCounter, GraphicsProgramInstalled});
}
extern "C" bool __cdecl ScriptHookVCEInstallStoryModeSchedulerV1(ScriptHookVCEStoryModeValidator story) noexcept {
    std::lock_guard lock(installation);
    auto &hook = SchedulerHook::Instance();
    if (hook.Status() != SchedulerHook::State::Uninstalled || !story ||
        DispatchBootstrap::Instance().Status() != DispatchBootstrap::State::Empty ||
        !Executable(reinterpret_cast<std::uintptr_t>(story)) ||
        scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown || !ExactImage(scripthookv_ce::Build()))
        return false;
    HMODULE pinnedRuntime{}, pinnedValidator{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&SchedulerHook::Callback), &pinnedRuntime) ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(story), &pinnedValidator) ||
        !story())
        return false;
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"GTA5.exe"));
    if (!base || base > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ImageSize)
        return false;
    if (!scripthookv_ce::game::InitializeGameBuildContext(scripthookv_ce::Build(), base))
        return false;
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    if (!tls.snapshot.valid || tls.snapshot.contextFlag != 1)
        return false;
    Configuration candidate{base, 0, 0, tls.snapshot.activeThread, 0, GetCurrentThreadId(), story};
    if (!Read(nullptr, reinterpret_cast<std::uintptr_t>(candidate.thread) + scripthookv_ce::game::legacy3889::ThreadId,
              &candidate.id, 4) ||
        !ScriptContext(candidate))
        return false;
    if (!scripthookv_ce::runtime::ConfigureRegistration3889(scripthookv_ce::Build()))
        return false;
    // Reject encrypted/unexpected live code before calling an internal GTA function.
    const auto &prologue = scripthookv_ce::game::legacy3889::Evidence_prologue;
    unsigned char actual[sizeof prologue]{};
    const auto &lookupPrologue = scripthookv_ce::game::legacy3889::Evidence_lookupPrologue;
    unsigned char actualLookup[sizeof lookupPrologue]{};
    const auto &nativeSite = scripthookv_ce::game::legacy3889::Evidence_nativeSite;
    unsigned char actualNativeSite[sizeof nativeSite]{};
    if (!Read(nullptr, base + scripthookv_ce::game::legacy3889::Wrapper, actual, sizeof actual) ||
        std::memcmp(actual, prologue, sizeof actual) ||
        !Read(nullptr, base + program3889::LookupRva, actualLookup, sizeof actualLookup) ||
        std::memcmp(actualLookup, lookupPrologue, sizeof actualLookup) ||
        !Read(nullptr, base + scripthookv_ce::game::legacy3889::NativeSite, actualNativeSite,
              sizeof actualNativeSite) ||
        std::memcmp(actualNativeSite, nativeSite, sizeof actualNativeSite) ||
        !Executable(base + program3889::LookupRva))
        return false;
    candidate.program = Lookup(candidate);
    const auto wait = registration3889::Find(reader, base, program3889::WaitHash);
    if (!candidate.program || wait.malformed || !wait.handler || !Executable(wait.handler))
        return false;
    candidate.slot = program3889::FindUniqueNativeSlot(reader, candidate.program, wait.handler);
    if (!candidate.slot)
        return false;
    // A fetched callback can outlive pointer restoration. Keep runtime code and
    // caller's Story Mode validator resident until process exit; no dynamic unload.
    configuration = candidate;
    return hook.Install(reinterpret_cast<NativeHandler *>(candidate.slot),
                        reinterpret_cast<NativeHandler>(wait.handler), Validate, &configuration);
}
extern "C" void __cdecl ScriptHookVCEStopSchedulerV1() noexcept {
    NativeRuntime::Instance().Production().Close();
    try {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info, "Shutdown.Requested source=control");
    } catch (...) {
    }
    DispatchBootstrap::Instance().Stop();
    SchedulerHook::Instance().RequestStop();
}
extern "C" std::uint32_t __cdecl ScriptHookVCEBootstrapStatusV1() noexcept {
    return static_cast<std::uint32_t>(DispatchBootstrap::Instance().Status());
}
extern "C" bool __cdecl ScriptHookVCERemoveSchedulerV1() noexcept {
    return SchedulerHook::Instance().RemoveOnOwner();
}
extern "C" std::uint32_t __cdecl ScriptHookVCESchedulerStatusV1() noexcept {
    return static_cast<std::uint32_t>(SchedulerHook::Instance().Status());
}
