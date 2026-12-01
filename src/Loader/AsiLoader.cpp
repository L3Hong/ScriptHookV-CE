#include "../Engine/BuildCatalog.h"
#include <windows.h>
#include <string>
#include <tlhelp32.h>
#include <cstdint>
#include "../Diagnostics/Logger.h"
#include "../Engine/BuildFingerprint.h"
#include "../Engine/StartupSignatureAudit.h"
#include "../Runtime/BuildBackend.h"

#include "../Runtime/DispatchBootstrap.h"
#include "../Runtime/SchedulerHook.h"
#include "../Runtime/NativeRuntime.h"
#include <filesystem>
#include <memory>
#include "scripthookv_ce/runtime.h"
#include "StartupBoundary.h"

// Worker reads verified state and arms a data-pointer hook only. It never calls
// GTA functions, loads ASIs or ticks fibers; those occur at verified game entries.
namespace {
// Read-only process thread inventory. Thread start addresses are hints only:
// they are NOT proof of the GTA game thread or a safe scheduler callback.
void LogThreadInventory(HMODULE gta, std::uintptr_t gameImageSize) {
    const auto pid = GetCurrentProcessId();
    const auto selfTid = GetCurrentThreadId();
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                   "Thread inventory: CreateToolhelp32Snapshot failed error=" +
                                       std::to_string(GetLastError()));
        return;
    }
    using QueryThreadInfo = LONG(NTAPI *)(HANDLE, unsigned long, void *, unsigned long, unsigned long *);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto query = ntdll ? reinterpret_cast<QueryThreadInfo>(GetProcAddress(ntdll, "NtQueryInformationThread")) : nullptr;
    const auto gameBase = reinterpret_cast<std::uintptr_t>(gta);
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    unsigned total = 0, emitted = 0;
    if (Thread32First(snapshot, &entry)) {
        do {
            if (entry.th32OwnerProcessID != pid)
                continue;
            ++total;
            if (emitted >= 64)
                continue;
            HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
            std::uintptr_t start = 0;
            bool startKnown = false;
            if (thread) {
                void *address = nullptr;
                // ThreadQuerySetWin32StartAddress = 9, read-only query.
                if (query && query(thread, 9, &address, sizeof(address), nullptr) >= 0) {
                    start = reinterpret_cast<std::uintptr_t>(address);
                    startKnown = true;
                }
                CloseHandle(thread);
            }
            const bool insideImage = startKnown && start >= gameBase && (start - gameBase) < gameImageSize;
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "Thread inventory: tid=" + std::to_string(entry.th32ThreadID) +
                                           " worker=" + std::to_string(entry.th32ThreadID == selfTid ? 1 : 0) +
                                           " startKnown=" + std::to_string(startKnown ? 1 : 0) + " startRva=" +
                                           (insideImage ? std::to_string(start - gameBase) : std::string("n/a")) +
                                           " gtaImageStart=" + std::to_string(insideImage ? 1 : 0));
            ++emitted;
        } while (Thread32Next(snapshot, &entry));
    }
    CloseHandle(snapshot);
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Thread inventory complete: total=" + std::to_string(total) + " reported=" +
                                   std::to_string(emitted) + "; start address alone cannot identify game thread");
}
DWORD WorkerBody() {
    scripthookv_ce::log::Initialize();
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Build.Start runtime=StoryProduction nativeInvocation=validated-production "
                               "source=verified-build-backend");
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Compatibility.Scope NativeTrainer=priority referenceExports=24/24 entityPools=unbound "
                               "textureExports=supported PresentCallbacks=supported");
    HMODULE gta = GetModuleHandleW(nullptr);
    if (!gta) {
        scripthookv_ce::runtime::ReportBackendLoaderFailure(
            scripthookv_ce::graphics::GraphicsLoaderFailure::MissingMainModule);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, "GetModuleHandleW(nullptr) failed; stopping");
        return 0;
    }
    if (!scripthookv_ce::engine::IsStoryModeProcess()) {
        scripthookv_ce::runtime::ReportBackendLoaderFailure(
            scripthookv_ce::graphics::GraphicsLoaderFailure::UnsupportedProcess);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                   "Executable name not recognized as GTA5; stopping");
        return 0;
    }
    const auto build = scripthookv_ce::engine::DetectBuild(gta);
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Executable fingerprint: valid=" + std::to_string(build.valid ? 1 : 0) +
                                   " build=" + std::to_string(build.build));
    if (build.valid)
        scripthookv_ce::engine::LogStartupSignatureAudit(reinterpret_cast<std::uintptr_t>(gta), build);
    const auto *profile = scripthookv_ce::game::FindBuildProfile(build);
    const auto *backend = profile ? scripthookv_ce::runtime::FindBuildBackend(*profile) : nullptr;
    if (!backend) {
        scripthookv_ce::runtime::ReportBackendLoaderFailure(
            scripthookv_ce::graphics::GraphicsLoaderFailure::UnsupportedBuild);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                   "No verified build profile and backend; no runtime configuration");
        return 0;
    }
    scripthookv_ce::Initialize(build);
    {
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(nullptr, path, 32768);
        if (length && length < 32768) {
            backend->prepareGraphics(build, reinterpret_cast<std::uintptr_t>(gta), nullptr);
            backend->pollGraphics();
            if (backend->graphicsStartupOnly()) {
                do {
                    backend->pollGraphics();
                    if (backend->graphicsStartupFinished())
                        break;
                    Sleep(10);
                } while (scripthookv_ce::State() != scripthookv_ce::RuntimeState::ShuttingDown);
                if (backend->graphicsStartupFinished()) {
                    scripthookv_ce::log::Write(
                        scripthookv_ce::log::Level::Info,
                        "Graphics.StartupOnly complete=1 schedulerArmed=0 asiDiscovery=0 poolCalls=0");
                    scripthookv_ce::log::Flush();
                    return 0;
                }
            }
        } else
            scripthookv_ce::runtime::ReportBackendLoaderFailure(
                scripthookv_ce::graphics::GraphicsLoaderFailure::InvalidExecutablePath);
    }
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               std::string("Build.Verified profile=") + profile->name +
                                   " SHA256=" + scripthookv_ce::engine::Sha256Hex(build.sha256) + " timestamp=" +
                                   std::to_string(build.timestamp) + " imageSize=" + std::to_string(build.imageSize));
    LogThreadInventory(gta, profile->imageSize);
    backend->logWorkerThread();
    if (!backend->graphicsStartupOnly() && !backend->configureStory(reinterpret_cast<std::uintptr_t>(gta))) {
        scripthookv_ce::runtime::ReportBackendLoaderFailure(
            scripthookv_ce::graphics::GraphicsLoaderFailure::StoryGateConfiguration);
        return 0;
    }
    scripthookv_ce::runtime::story::Stability stability;
    auto previous = scripthookv_ce::runtime::story::Reason::WrongBuild;
    while (scripthookv_ce::State() != scripthookv_ce::RuntimeState::ShuttingDown) {
        backend->pollGraphics();
        if (backend->graphicsStartupOnly()) {
            if (backend->graphicsStartupFinished()) {
                scripthookv_ce::log::Write(
                    scripthookv_ce::log::Level::Info,
                    "Graphics.StartupOnly complete=1 schedulerArmed=0 asiDiscovery=0 poolCalls=0");
                scripthookv_ce::log::Flush();
                return 0;
            }
            Sleep(250);
            continue; // reuse the existing observation loop; never enter script admission
        }
        const auto gate = backend->inspectStory();
        if (gate.reason != previous) {
            previous = gate.reason;
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       std::string("StoryGate.") + scripthookv_ce::runtime::story::Name(gate.reason) +
                                           " gameState=" + std::to_string(gate.snapshot.gameState) +
                                           " network=" + std::to_string(gate.snapshot.networkInProgress) +
                                           " session=" + std::to_string(gate.snapshot.sessionState) +
                                           " persistentId=" + std::to_string(gate.snapshot.persistentId));
        }
        if (stability.Observe(gate, GetTickCount64())) {
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "StoryGate.Stable durationMs=2000; arming bootstrap");
            if (!backend->armBootstrap()) {
                scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                           "Bootstrap.InstallRejected; no ASI execution");
                return 0;
            }
            bool stopping{};
            ULONGLONG drainDeadline{};
            while (scripthookv_ce::runtime::DispatchBootstrap::Instance().Status() !=
                       scripthookv_ce::runtime::DispatchBootstrap::State::Removed &&
                   scripthookv_ce::runtime::DispatchBootstrap::Instance().Status() !=
                       scripthookv_ce::runtime::DispatchBootstrap::State::Conflict) {
                backend->pollGraphics();
                const auto current = backend->inspectStory();
                if (!stopping && (!current.Allowed() ||
                                  scripthookv_ce::runtime::DispatchBootstrap::Instance().Status() ==
                                      scripthookv_ce::runtime::DispatchBootstrap::State::Stopping ||
                                  scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown)) {
                    stopping = true;
                    drainDeadline = GetTickCount64() + 10000;
                    backend->stopGraphics();
                    if (!current.Allowed() || scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown)
                        scripthookv_ce::runtime::NativeRuntime::Instance().Production().Close();
                    scripthookv_ce::log::Write(
                        scripthookv_ce::log::Level::Info,
                        "Shutdown.Requested reason=" +
                            std::string(!current.Allowed() ? scripthookv_ce::runtime::story::Name(current.reason)
                                                           : "Control"));
                    // Context and fault stops revoke the current turn immediately.
                    scripthookv_ce::runtime::DispatchBootstrap::Instance().Stop();
                }
                if (stopping && GetTickCount64() >= drainDeadline) {
                    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                               "Shutdown.PendingOwner; retain modules until process exit");
                    return 0;
                }
                Sleep(250);
            }
            backend->stopGraphics();
            backend->pollGraphics();
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "Shutdown.Final bootstrapStatus=" +
                                           std::to_string(static_cast<unsigned>(
                                               scripthookv_ce::runtime::DispatchBootstrap::Instance().Status())));
            return 0;
        }
        Sleep(250);
    }
    backend->stopGraphics();
    backend->pollGraphics();
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                               "StoryGate.Timeout; no scheduler hook installed and no ASI loaded");
    return 0;
}
DWORD WINAPI Worker(void *) noexcept {
    return scripthookv_ce::loader::StartupContained(WorkerBody, []() noexcept {
        scripthookv_ce::runtime::ReportBackendLoaderFailure(
            scripthookv_ce::graphics::GraphicsLoaderFailure::StartupException);
        if (const auto *backend = scripthookv_ce::runtime::FindBuildBackend(scripthookv_ce::Build()))
            backend->stopGraphics();
        // Never unwind C++ exceptions through a Win32 thread entry. Revoke
        // dispatch and request the existing owner-only drain; do not free hooks
        // or fibers here, and do not unload pinned modules.
        scripthookv_ce::runtime::NativeRuntime::Instance().Production().Close();
        scripthookv_ce::runtime::SchedulerHook::Instance().RequestStop();
        scripthookv_ce::runtime::DispatchBootstrap::Instance().Stop();
        OutputDebugStringA("ScriptHookV CE Startup.Exception dispatch closed; owner drain requested\n");
        try {
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Critical,
                                       "Startup.Exception dispatchClosed=1 ownerDrainRequested=1 modulesRetained=1");
        } catch (...) {
        }
    });
}
} // namespace

namespace scripthookv_ce::graphics {
void SetProcessTerminating(bool terminating = true) noexcept;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        // Native FLS destructors and fetched callbacks can exist even before
        // bootstrap installation. Runtime code is process-lifetime resident.
        HMODULE pinned{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(&DllMain), &pinned))
            return FALSE;
        // Thread starts after loader-lock release; never wait for it in DllMain.
        HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (thread)
            CloseHandle(thread);
        // Worker creation failure must not block DirectInput.
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) {
            // Process termination: avoid cross-thread synchronization or COM cleanup
            scripthookv_ce::graphics::SetProcessTerminating(true);
        }
    }
    return TRUE;
}
