#include "scripthookv_ce/runtime.h"
#include "../Diagnostics/Logger.h"
#include "../Runtime/PluginManager.h"
#include "../Runtime/ScriptScheduler.h"
#include "scripthookv_ce/pools.h"
#include "../Runtime/NativeRuntime.h"
#include "../Runtime/BuildBackend.h"
#include "../Runtime/SchedulerHook.h"
#include "../Runtime/DispatchBootstrap.h"
#include "../Runtime/EntityPoolRuntime.h"
#include <atomic>
#include <exception>
#include <filesystem>
#include <sstream>
#include "../Graphics/DevelopmentGraphics.h"

namespace {
std::atomic<scripthookv_ce::RuntimeState> g_state{scripthookv_ce::RuntimeState::Starting};
scripthookv_ce::BuildInfo g_build{};

void TryLoadShceArtifact(const scripthookv_ce::BuildInfo &build) noexcept {
    using namespace scripthookv_ce::runtime;
    if (!build.valid ||
        (build.family != scripthookv_ce::GameFamily::Legacy &&
         build.family != scripthookv_ce::GameFamily::Enhanced)) {
        return;
    }
    const bool isLegacy = (build.family == scripthookv_ce::GameFamily::Legacy);
    const auto edition = isLegacy ? shce::Edition::Legacy : shce::Edition::Enhanced;
    const wchar_t *fileName = isLegacy
        ? L"NativeTranslation_CE_legacy-1.0.3889.0.shce.bin"
        : L"NativeTranslation_CE_enhanced-1.0.1158.16.shce.bin";
    const char *edLabel = isLegacy ? "legacy" : "enhanced";
    try {
        wchar_t exeBuf[MAX_PATH * 4]{};
        const DWORD len = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
        if (len == 0 || len >= std::size(exeBuf)) {
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                       "Shce.LoadFailed reason=exe-path-unavailable failClosed=1");
            return;
        }
        std::filesystem::path shcePath = std::filesystem::path(exeBuf).parent_path() / fileName;
        auto &rt = NativeRuntime::Instance();
        const auto err = rt.ConfigureShceFile(shcePath.wstring(), edition, build.sha256);
        std::ostringstream msg;
        if (err == shce::LoadError::Ok) {
            msg << "Shce.Loaded edition=" << edLabel
                << " records=" << rt.ShceResolver().Records().size()
                << " memBytes=" << rt.ShceResolver().MemoryFootprintBytes()
                << " strategy=immutable_hash_table zeroBladeFallback=1";
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info, msg.str());
        } else {
            msg << "Shce.LoadFailed edition=" << edLabel
                << " err=" << static_cast<std::uint32_t>(err)
                << " failClosed=1";
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning, msg.str());
        }
    } catch (const std::exception &) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                   "Shce.LoadFailed reason=exception failClosed=1");
    }
}
} // namespace

namespace scripthookv_ce {
RuntimeState State() noexcept {
    return g_state.load();
}
const BuildInfo &Build() noexcept {
    return g_build;
}

void Initialize(const BuildInfo &build) noexcept {
    g_build = build;
    if (runtime::EntityPoolProductionState() == runtime::checked_pools::State::Disabled) {
        try {
            log::Write(log::Level::Info,
                       "Compatibility.Pools policy=disabled lifetimeProtocol=unavailable rawHandlePointers=denied");
        } catch (const std::exception &) {
        } // Optional diagnostic cannot enable access or abort initialization.
    }
    runtime::NativeRuntime::Instance().ConfigureTranslation(build);
    TryLoadShceArtifact(build);
    const auto *backend = runtime::FindBuildBackend(build);
    if (!backend) {
        g_state.store(RuntimeState::Unsupported);
        return;
    }
    backend->configure(build);
    // Fingerprinting alone is not sufficient to activate an in-process hook.
    // The resolver/validator stage must explicitly transition the runtime to Ready.
    g_state.store(RuntimeState::Starting);
}

void RequestShutdown() noexcept {
    if (const auto *backend = runtime::FindBuildBackend(Build()))
        backend->stopGraphics();
    graphics::DevelopmentGraphicsInstance().RequestStop();
    runtime::NativeRuntime::Instance().Production().Close();
    g_state.store(RuntimeState::ShuttingDown);
    runtime::SchedulerHook::Instance().RequestStop();
    runtime::DispatchBootstrap::Instance().Stop();
    runtime::NativeRuntime::Instance().SetResolver(nullptr);
    runtime::NativeRuntime::Instance().ShutdownShce();
    // Keep read-only TLS inspection configured until the hook's owner drains and
    // restores the import. Removing it here would prevent lifetime revalidation.
    runtime::GamePools::Instance().Reset();
    runtime::ScriptScheduler::Instance().Shutdown();
    // Plugin unloading requires a verified owner-thread drain; not safe here.
    log::Shutdown();
}
} // namespace scripthookv_ce
