#include "Enhanced1158Backend.h"
#include "../Enhanced1158Runtime.h"
#include "../DispatchBootstrap.h"
#include "../ScriptScheduler.h"
#include "../PluginManager.h"
#include "../KeyboardRuntime.h"
#include "../AsiDiscovery.h"

#include "../GlobalAddress.h"
#include "../EnhancedEntityPools.h"
#include "../HandlerValidationCache.h"
#include "../../Engine/GameBuildContextWin.h"
#include "../../Engine/WindowsImageSnapshot.h"
#include "../../Engine/BoundedMemoryQuery.h"
#include "../../Engine/MemoryValidation.h"
#include "../../Diagnostics/Logger.h"
#include "../../Graphics/EnhancedGraphics.h"
#include "scripthookv_ce/runtime.h"
#include <intrin.h>
#include <memory>
#include <mutex>
#include <sstream>

namespace scripthookv_ce::runtime {
namespace {
namespace en = enhanced1158;
namespace p = game::enhanced1158;
const en::Reader reader{game::LocalRead, nullptr};
std::atomic<std::uintptr_t> storyBase{};
std::optional<Enhanced1158NativeResolver> resolver;




thread_local const char *nativeFailure = "NoWaitProof";

void Log(const char *event) noexcept {
    try {
        log::Write(log::Level::Info, std::string("Enhanced1158.") + event);
    } catch (...) {
    }
}
bool Page(std::uintptr_t base, std::uintptr_t address, bool code) noexcept {
    game::BoundedMemoryQuery::Page info{};
    if (!base || address < base || address - base >= p::ImageSize ||
        !game::BoundedMemoryQuery::One(address, info) || info.type != MEM_IMAGE || info.allocation != base)
        return false;
    return code ? memory::IsExecutable(info.protection) : memory::IsImageDataReadable(info.protection);
}
bool Evidence(std::uintptr_t base) noexcept {
    if (!base || base > UINTPTR_MAX - p::ImageSize)
        return false;
    for (const auto &probe : p::Probes) {
        std::array<unsigned char, 64> actual{};
        if (probe.bytes.size() > actual.size() || !Page(base, base + probe.rva, true) ||
            !game::LocalRead(nullptr, base + probe.rva, actual.data(), probe.bytes.size()) ||
            std::memcmp(actual.data(), probe.bytes.data(), probe.bytes.size()))
            return false;
    }
    return true;
}
story::Result InspectStoryThread(en::Thread *selected) noexcept {
    if (!p::Matches(Build()))
        return {story::Reason::WrongBuild};
    const auto base = storyBase.load(std::memory_order_acquire);
    if (!base) return {story::Reason::CodeMismatch};
    return en::Inspect(reader, base, selected);
}
story::Result InspectStory() noexcept { return InspectStoryThread(nullptr); }
bool ConfigureStory(std::uintptr_t base) noexcept {
    if (!p::Matches(Build()) || !base || base > UINTPTR_MAX - p::ImageSize || !Evidence(base))
        return false;
    std::uintptr_t expected{};
    return storyBase.compare_exchange_strong(expected, base) || expected == base;
}
const game::GameBuildContext *InitializeContext(const BuildInfo &build, std::uintptr_t base) noexcept {
    static std::mutex mutex;
    static std::unique_ptr<const game::GameBuildContext> owned;
    std::lock_guard lock(mutex);
    if (!p::Matches(build))
        return nullptr;
    if (auto *current = game::GetGameBuildContext())
        return current->base == base && current->build == p::Build ? current : nullptr;
    try {
        game::Image image;
        if (!game::Snapshot(base, image, p::ImageSize)) {
            Log("Context.Rejected snapshot");
            return nullptr;
        }
        auto result = p::ResolveRuntime(image, build);
        auto native = Enhanced1158NativeResolver::Create(image, build);
        for (const auto &line : result.diagnostics)
            Log(line.c_str());
        if (!result.context || !native || !Evidence(base)) {
            Log("Context.Rejected instruction-or-registration-contract");
            return nullptr;
        }
        const auto &c = *result.context;
        for (auto address : {c.tick, c.wrapper, c.nativeReturn, c.timerEntry, c.timerBody, base + p::Wait})
            if (!c.ContainsCode(address) || !Page(base, address, true))
                return nullptr;
        for (auto address : {c.vtable, c.registrationTable, c.scriptPool, c.tlsIndex, c.programTable, c.globals,
                             c.activeScript, c.gameState, c.networkObject, c.networkProgress})
            if (!Page(base, address, false))
                return nullptr;
        std::uint32_t tls{};
        if (!en::Read(reader, c.tlsIndex, tls) || tls >= 64 ||
            native->Lookup(reader, 0x4ede34fbadd967a6ull).handler != base + p::Wait ||
            native->Lookup(reader, 0x1dd05e817c89c737ull).handler != c.timerEntry ||
            !en::Inspect(reader, base).Allowed()) {
            Log("Context.Rejected TLS-index-or-WAIT-or-timer-or-Story");
            return nullptr;
        }
        owned = std::make_unique<const game::GameBuildContext>(c);
        const game::GameBuildContext *expected{};
        if (!game::publishedContext.compare_exchange_strong(expected, owned.get(), std::memory_order_release)) {
            owned.reset();
            return nullptr;
        }
        resolver = std::move(native);
        Log("Context.Published");
        return owned.get();
    } catch (...) {
        Log("Context.Rejected exception");
        return nullptr;
    }
}
bool Entry(void *, void *thread, std::uintptr_t caller) noexcept {
    const auto *context = game::GetGameBuildContext();
    if (!context || context->build != p::Build)
        return false;
    bool permitted = false;
    for (auto rva : p::DispatchReturns)
        permitted |= caller == context->base + rva;
    const auto address = reinterpret_cast<std::uintptr_t>(thread);
    std::uint32_t hash{};
    if (!permitted || address < 0x10000 || address > UINTPTR_MAX - 0x198 || !en::Read(reader, address + 0x10, hash) ||
        hash != p::PersistentHash)
        return false;
    en::Thread current{};
    return permitted && thread && en::Persistent(reader, context->base, current) &&
           current.address == reinterpret_cast<std::uintptr_t>(thread);
}
bool Alive(void *, const DispatchBootstrap::Binding &binding) noexcept {
    const auto *context = game::GetGameBuildContext();
    return context && en::Alive(reader, context->base, reinterpret_cast<std::uintptr_t>(binding.thread), binding.id,
                                binding.program, reinterpret_cast<std::uintptr_t>(binding.slot));
}
bool CurrentBinding(void *, const DispatchBootstrap::Binding &binding, std::uintptr_t caller) noexcept {
    const auto *context = game::GetGameBuildContext();
    if (!context) return false;
    bool permitted{};
    for (const auto rva : p::DispatchReturns) permitted |= caller == context->base + rva;
    std::uint32_t id{}, hash{};
    en::NativeArray array{};
    return permitted && en::Identity(reader, reinterpret_cast<std::uintptr_t>(binding.thread), id, hash) &&
        id == binding.id && hash == p::PersistentHash &&
        en::Program(reader, context->base) == binding.program &&
        en::Natives(reader, binding.program, array) &&
        reinterpret_cast<std::uintptr_t>(binding.slot) >= array.data &&
        (reinterpret_cast<std::uintptr_t>(binding.slot) - array.data) / 8 < array.count;
}
bool Find(void *, void *thread, DispatchBootstrap::Binding &binding) noexcept {
    const auto *context = game::GetGameBuildContext();
    en::Thread current{};
    if (!context || !resolver || !InspectStoryThread(&current).Allowed() ||
        current.address != reinterpret_cast<std::uintptr_t>(thread))
        return false;
    const auto program = en::Program(reader, context->base);
    const auto wait = resolver->Lookup(reader, 0x4ede34fbadd967a6ull).handler;
    if (!program || wait != context->base + p::Wait)
        return false;
    static DispatchBootstrap::Binding previous{};
    en::NativeArray currentArray{};
    if (previous.program == program && previous.thread == thread && previous.id == current.id &&
        en::Natives(reader, program, currentArray) && en::Current(reader, context->base, current, program,
            reinterpret_cast<std::uintptr_t>(previous.slot), currentArray)) {
        binding = previous;
        return true;
    }
    const auto slot = en::UniqueSlot(reader, program, wait);
    if (!slot)
        return false;
    binding = {reinterpret_cast<NativeHandler *>(slot), reinterpret_cast<NativeHandler>(wait), program, thread,
               current.id};
    previous = binding;
    return true;
}
bool TlsContext(const DispatchBootstrap::Binding &binding) noexcept {
    const auto *context = game::GetGameBuildContext();
    if (!context)
        return false;
    std::uint32_t index{};
    if (!en::Read(reader, context->tlsIndex, index) || index >= 64)
        return false;
    // The wrapper and WAIT both use the static TLS vector at GS:[0x58].
    const auto vector = static_cast<std::uintptr_t>(__readgsqword(0x58));
    std::uintptr_t block{}, active{}, global{};
    std::array<unsigned char, 9> fields{};
    if (!vector || !en::Read(reader, vector + index * 8, block) || block < 0x10000 || block > UINTPTR_MAX - 0x7a9 ||
        !en::Read(reader, block + 0x7a0, fields)) return false;
    std::memcpy(&active, fields.data(), 8);
    return fields[8] == 1 &&
           active == reinterpret_cast<std::uintptr_t>(binding.thread) &&
           en::Read(reader, context->activeScript, global) && global == active;
}
bool WaitContext(void *, const DispatchBootstrap::Binding &binding, std::uintptr_t caller) noexcept {
    const auto *context = game::GetGameBuildContext();
    return context && caller == context->nativeReturn &&
           en::Flags(reader, context->base).Allowed() && TlsContext(binding);
}
bool NativeWaitContext(void *, const DispatchBootstrap::Binding &binding, std::uintptr_t caller) noexcept {
    (void)binding; (void)caller; return false; // No per-native validator; WAIT scope owns context.
}
const char *NativeFailure(void *) noexcept {
    return nativeFailure;
}
NativeHandler ResolveNative(std::uint64_t hash) {
    const auto *context = game::GetGameBuildContext();
    if (!context || !resolver) return nullptr;
    const auto address = resolver->Lookup(reader, hash).handler;
    return context->ContainsCode(address) && Page(context->base, address, true)
        ? reinterpret_cast<NativeHandler>(address) : nullptr;
    // Called once per unique SHCE target during handler-table installation.
}
void Stop(void *) noexcept {
    NativeRuntime::Instance().Production().Close();
    ScriptScheduler::Instance().Shutdown();
    DispatchBootstrap::Instance().Stop();
}
bool ValidateNative(void *, HMODULE module, NativeHandler handler) noexcept {
    (void)handler;
    auto &scheduler = ScriptScheduler::Instance();
    return module && scheduler.CurrentModule() == module &&
           scheduler.CurrentFunctionBelongsToModule(module) &&
           DispatchBootstrap::Instance().ValidateExecutingScript();
}
BOOL CALLBACK SelectInputWindow(HWND window, LPARAM raw) {
    auto &selected = *reinterpret_cast<std::pair<HWND, bool> *>(raw);
    DWORD process{};
    GetWindowThreadProcessId(window, &process);
    if (process != GetCurrentProcessId() || GetWindow(window, GW_OWNER) || !IsWindowVisible(window))
        return TRUE;
    wchar_t name[64]{};
    if (!GetClassNameW(window, name, 64) || std::wcscmp(name, p::InputWindowClass))
        return TRUE;
    if (selected.first)
        selected.second = true;
    else
        selected.first = window;
    return TRUE;
}
bool BindKeyboard() noexcept {
    static bool bound{}; // Owner only; one User32 binding survives script reloads.
    auto &keyboard = KeyboardRuntime::Instance();
    if (bound || !keyboard.HasCallbacks())
        return true;
    std::pair<HWND, bool> selected{};
    bound = EnumWindows(SelectInputWindow, reinterpret_cast<LPARAM>(&selected)) && selected.first && !selected.second &&
            keyboard.Bind(selected.first);
    return bound;
}
bool PoolContext() noexcept {
    const auto module = ScriptScheduler::Instance().CurrentModule();
    return NativeRuntime::Instance().Production().AdmitsModule(module) && ValidateNative(nullptr, module, nullptr);
}
void Event(void *, const char *event) noexcept {
    Log(event);
    try {
        if (!std::strcmp(event, "Wait.ContextValidated")) {
            if (!DispatchBootstrap::Instance().ValidateWaitCallback() ||
                !NativeRuntime::Instance().Production().Configure(translation::Profile::Enhanced1158_16, ValidateNative,
                                                                  Stop, nullptr)) {
                Stop(nullptr);
                return;
            }
            static bool configured{};
            if (!configured) {
                NativeRuntime::Instance().SetResolver(ResolveNative);
                configured = true;
            }
            const auto *game = game::GetGameBuildContext();
            if (!game || !enhanced_pools::Configure(game->base, PoolContext))
                Log("Pools.Disabled instruction-contract");
            static AsiDiscovery discovery;
            if (discovery.Status() == AsiDiscovery::State::Pending) {
                wchar_t path[32768]{};
                const auto length = GetModuleFileNameW(nullptr, path, 32768);
                discovery.Attempt(length && length < 32768 ? std::filesystem::path(path) : std::filesystem::path{},
                                  [](const auto &paths) { return PluginManager::Instance().LoadPaths(paths); });
                Log("ASI.DiscoveryComplete");
            }
            if (!BindKeyboard()) {
                Log("Keyboard.BindingRejected");
                Stop(nullptr);
            }
        } else if (!std::strcmp(event, "Bootstrap.Removed")) {
            NativeRuntime::Instance().Production().Close();
            if (!KeyboardRuntime::Instance().Close())
                Log("Keyboard.RestoreDeferred");
            PluginManager::Instance().UnloadAll();
        } else if (!std::strcmp(event, "ASI.FaultStop"))
            NativeRuntime::Instance().Production().Close();
    } catch (...) {
        Stop(nullptr);
    }
}
void Diagnostic(void *, const bootstrap3889::Diagnostic &d) noexcept {
    try {
        std::ostringstream text;
        text << "Enhanced1158.Bootstrap branch=" << (d.branch ? d.branch : "")
             << " reason=" << (d.reason ? d.reason : "") << " error=" << d.error << " restoreError=" << d.restoreError
             << " address=0x" << std::hex << d.address << " expected=0x" << d.expected << " observed=0x" << d.observed
             << " protection=0x" << d.memory.Protect << std::dec << " neighborsChecked=" << d.neighborsChecked
             << " neighborsUnchanged=" << d.neighborsUnchanged << " rollbackAttempted=" << d.rollbackAttempted
             << " rollbackMatched=" << d.rollbackMatched;
        log::Write(log::Level::Info, text.str());
    } catch (...) {
    }
}
bool Arm() noexcept {
    if (!InspectStory().Allowed())
        return false;
    const auto base = storyBase.load();
    const auto *context = InitializeContext(Build(), base);
    if (!context)
        return false;
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&Arm), &pinned))
        return false;
    DispatchBootstrap::Operations operations{Entry, Find, WaitContext, Alive, Event};
    operations.current = CurrentBinding;
    operations.imageBase = base;
    operations.diagnostic = Diagnostic;
    operations.vtableRva = p::Vtable;
    operations.validateNative = NativeWaitContext;
    operations.nativeFailure = NativeFailure;
    return DispatchBootstrap::Instance().Arm(reinterpret_cast<DispatchBootstrap::Tick *>(context->tickSlot),
                                             reinterpret_cast<DispatchBootstrap::Tick>(context->tick), operations);
}
std::uint64_t *ResolveGlobal(std::int32_t index) noexcept {
    const auto *context = game::GetGameBuildContext();
    const auto module = ScriptScheduler::Instance().CurrentModule();
    if (!context || !NativeRuntime::Instance().Production().AdmitsModule(module) ||
        !ValidateNative(nullptr, module, nullptr))
        return nullptr;
    return reinterpret_cast<std::uint64_t *>(
        GlobalAddress(context->globals, index,
                      [](auto address, void *out, auto size) { return game::LocalRead(nullptr, address, out, size); }));
}
void Adjust(std::uint64_t hash, std::span<std::uint64_t> args) noexcept {
    (void)hash; (void)args; // Historical adaptation is exclusively SHCE-contract based.
}
void Configure(const BuildInfo &) {
    NativeRuntime::Instance().SetResolver(nullptr);
}
void WorkerThread() {
    Log("TLS.WorkerObservationOnly");
}
bool StartupOnly() noexcept {
    return false;
}
bool StartupFinished() noexcept {
    return graphics::EnhancedGraphicsStartupFinished();
}
void ReportFailure(graphics::GraphicsLoaderFailure failure) noexcept {
    try {
        log::Write(log::Level::Error,
                   "Enhanced1158.LoaderRejected failure=" + std::to_string(static_cast<unsigned>(failure)));
    } catch (...) {
    }
}
} // namespace
const BuildBackend Enhanced1158Backend{InitializeContext,
                                       ResolveGlobal,
                                       Adjust,
                                       Configure,
                                       ConfigureStory,
                                       InspectStory,
                                       Arm,
                                       WorkerThread,
                                       graphics::PrepareEnhancedGraphics,
                                       graphics::PollEnhancedGraphics,
                                       graphics::StopEnhancedGraphics,
                                       StartupOnly,
                                       StartupFinished,
                                       ReportFailure};
} // namespace scripthookv_ce::runtime
