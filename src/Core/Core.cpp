#include "scripthookv_ce/runtime.h"
#include "../Diagnostics/Logger.h"
#include "../Runtime/PluginManager.h"
#include "../Runtime/ScriptScheduler.h"
#include "scripthookv_ce/pools.h"
#include "../Runtime/NativeRuntime.h"
#include "../Runtime/ScriptThreadContext3889.h"
#include "../Runtime/SchedulerHook.h"
#include "../Runtime/DispatchBootstrap.h"
#include "../Runtime/EntityPoolRuntime.h"
#include <atomic>
#include <exception>
#include "../Graphics/DevelopmentGraphics.h"
#include "../Graphics/GraphicsActivation3889.h"

namespace {
std::atomic<scripthookv_ce::RuntimeState> g_state{scripthookv_ce::RuntimeState::Starting};
scripthookv_ce::BuildInfo g_build{};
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
    if (!build.valid || build.family == GameFamily::Unknown) {
        g_state.store(RuntimeState::Unsupported);
        return;
    }
    runtime::ConfigureRegistration3889(build);
    runtime::thread3889::ConfigureTlsInspection(build.valid && build.family == GameFamily::Legacy &&
                                                build.build == 3889);
    // Fingerprinting alone is not sufficient to activate an in-process hook.
    // The resolver/validator stage must explicitly transition the runtime to Ready.
    g_state.store(RuntimeState::Starting);
}

void RequestShutdown() noexcept {
    graphics::StopGraphicsActivation3889();
    graphics::DevelopmentGraphicsInstance().RequestStop();
    runtime::NativeRuntime::Instance().Production().Close();
    g_state.store(RuntimeState::ShuttingDown);
    runtime::SchedulerHook::Instance().RequestStop();
    runtime::DispatchBootstrap::Instance().Stop();
    runtime::NativeRuntime::Instance().SetResolver(nullptr);
    // Keep read-only TLS inspection configured until the hook's owner drains and
    // restores the import. Removing it here would prevent lifetime revalidation.
    runtime::GamePools::Instance().Reset();
    runtime::ScriptScheduler::Instance().Shutdown();
    // Plugin unloading requires a verified owner-thread drain; not safe here.
    log::Shutdown();
}
} // namespace scripthookv_ce
