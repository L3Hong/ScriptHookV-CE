#include "PluginManager.h"
#include "ScriptScheduler.h"
#include "KeyboardRuntime.h"
#include "NativeValidationEpoch.h"
#include "NativeRuntime.h"
#include "../Diagnostics/Logger.h"
#include <filesystem>
#include <algorithm>
#include "../Graphics/DevelopmentGraphics.h"
namespace scripthookv_ce::runtime {
PluginManager &PluginManager::Instance() {
    static PluginManager p;
    return p;
}
bool PluginManager::LoadPaths(const std::vector<std::filesystem::path> &paths) {
    std::lock_guard lock(m_mutex);
    unsigned loaded{};
    if (m_owner && m_owner != GetCurrentThreadId())
        return false;
    m_owner = GetCurrentThreadId();
    log::Write(log::Level::Info, "ASI.DiscoveryBegin candidates=" + std::to_string(paths.size()));
    for (const auto &path : paths) {
        InvalidateNativeValidation();
        HMODULE module = LoadLibraryW(path.c_str());
        InvalidateNativeValidation();
        if (!module) {
            const auto loadError = GetLastError();
            ScriptScheduler::Instance().RejectUnmappedRegistrations();
            graphics::DevelopmentGraphicsInstance().Plugins().FailedLoad();
            log::Write(log::Level::Warning, "ASI.LoadFailed: " + path.string() + " error=" + std::to_string(loadError));
            continue;
        }
        m_modules.push_back(module);
        auto &production = NativeRuntime::Instance().Production();
        if (production.ConfiguredOrClosed()) {
            HMODULE pinned{};
            const bool pinnedHere =
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                   reinterpret_cast<LPCWSTR>(module), &pinned) &&
                pinned == module;
            if (pinnedHere)
                m_productionPinned.push_back(module);
            if (!pinnedHere || !production.Admit(module)) {
                ScriptScheduler::Instance().UnregisterModule(module);
                production.Fail();
                log::Write(log::Level::Error, "ASI.ProductionAdmissionRejected scriptsCancelled=1 runtimeStopped=1");
                return false;
            }
            log::Write(log::Level::Info,
                       "ASI.ProductionAdmitted pinned=1 nativeAuthorization=fresh-owner-fiber-context");
        }
        // Commit render-thread visibility only after production loader admission.
        if (!graphics::DevelopmentGraphicsInstance().Plugins().Admit(module)) {
            graphics::DevelopmentGraphicsInstance().RequestStop();
            ScriptScheduler::Instance().UnregisterModule(module);
            production.Fail();
            return false;
        }
        ++loaded;
        log::Write(log::Level::Info, "Loaded ASI: " + path.string());
        log::Write(log::Level::Info, std::string("ASI.Registered scripts=") +
                                         (ScriptScheduler::Instance().HasModuleScripts(module) ? "present" : "none"));
    }
    log::Write(log::Level::Info, "ASI.DiscoveryComplete loaded=" + std::to_string(loaded));
    return loaded != 0;
}
void PluginManager::UnloadAll() {
    std::lock_guard lock(m_mutex);
    if (m_owner && m_owner != GetCurrentThreadId()) {
        log::Write(log::Level::Warning, "Cleanup.AsiDeferred reason=foreign-owner-thread");
        return;
    }
    auto &scheduler = ScriptScheduler::Instance();
    graphics::DevelopmentGraphicsInstance().RequestStop();
    for (auto module : m_modules)
        graphics::DevelopmentGraphicsInstance().Plugins().DrainRevoke(module);
    for (auto module : m_modules) {
        KeyboardRuntime::Instance().RevokeModule(module);
        NativeRuntime::Instance().Production().Revoke(module);
        scheduler.UnregisterModule(module);
    }
    // Cancellation does not destroy suspended fibers. Keep their ASI code
    // mapped until an owner-thread tick has reaped every script instance.
    for (auto it = m_modules.end(); it != m_modules.begin();) {
        --it;
        if (scheduler.HasModuleScripts(*it)) {
            log::Write(log::Level::Info, "Cleanup.AsiRetained reason=registered-or-suspended-fiber");
            continue;
        }
        if (std::find(m_productionPinned.begin(), m_productionPinned.end(), *it) != m_productionPinned.end()) {
            log::Write(log::Level::Info, "Cleanup.AsiRetained reason=production-module-process-lifetime-pinned");
            continue;
        }
        if (KeyboardRuntime::Instance().ModulePinned(*it)) {
            log::Write(log::Level::Info, "Cleanup.AsiRetained reason=keyboard-callback-module-pinned");
            continue;
        }
        // Unknown plugin workers/external callbacks cannot be drained by the
        // script scheduler. Retain uncooperative modules until process exit.
        using CanUnload = bool(__cdecl *)() noexcept;
        const auto canUnload = reinterpret_cast<CanUnload>(GetProcAddress(*it, "ScriptHookVCEPluginCanUnloadV1"));
        if (!canUnload || !canUnload()) {
            log::Write(log::Level::Info, "Cleanup.AsiRetained reason=external-callback-lifetime-unproven");
            continue;
        }
        InvalidateNativeValidation();
        const bool freed = FreeLibrary(*it) != FALSE;
        InvalidateNativeValidation();
        if (freed) {
            it = m_modules.erase(it);
            log::Write(log::Level::Info, "Cleanup.AsiUnloaded scripts=0");
        } else
            log::Write(log::Level::Error, "Cleanup.AsiUnloadFailed error=" + std::to_string(GetLastError()));
    }
    log::Write(log::Level::Info, "Cleanup.AsiModules remaining=" + std::to_string(m_modules.size()));
}
} // namespace scripthookv_ce::runtime
