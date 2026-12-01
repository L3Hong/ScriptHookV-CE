#include "../Engine/GameBuildProfile3889.h"
#include <windows.h>
#include <string>
#include <tlhelp32.h>
#include <cstdint>
#include "../Diagnostics/Logger.h"
#include "../Engine/BuildFingerprint.h"
#include "../Runtime/ScriptThreadContext3889.h"
#include "../Runtime/StoryGate3889Win.h"
#include "../Runtime/DispatchBootstrap.h"
#include "../Runtime/SchedulerHook.h"
#include "../Runtime/NativeRuntime.h"
#include <filesystem>
#include <memory>
#include "scripthookv_ce/runtime.h"
#include "StartupBoundary.h"
#include "../Graphics/GraphicsActivation3889.h"

// Worker reads verified state and arms a data-pointer hook only. It never calls
// GTA functions, loads ASIs or ticks fibers; those occur at verified game entries.
namespace {
// Read-only process thread inventory. Thread start addresses are hints only:
// they are NOT proof of the GTA game thread or a safe scheduler callback.
void LogThreadInventory(HMODULE gta) {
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
    // Build 3889 image size comes from the validated PE fingerprint (scripthookv_ce::game::legacy3889::ImageSize).
    constexpr std::uintptr_t gameImageSize = scripthookv_ce::game::legacy3889::ImageSize;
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
                               "source=exact-3889-owner-WAIT-loader-policy");
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Compatibility.Scope NativeTrainer=priority referenceExports=24/24 entityPools=unbound "
                               "textureExports=supported PresentCallbacks=supported");
    HMODULE gta = GetModuleHandleW(nullptr);
    if (!gta) {
        scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
            scripthookv_ce::graphics::GraphicsLoaderFailure::MissingMainModule);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error, "GetModuleHandleW(nullptr) failed; stopping");
        return 0;
    }
    if (!scripthookv_ce::engine::IsStoryModeProcess()) {
        scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
            scripthookv_ce::graphics::GraphicsLoaderFailure::UnsupportedProcess);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                   "Executable name not recognized as GTA5; stopping");
        return 0;
    }
    const auto build = scripthookv_ce::engine::DetectBuild(gta);
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Executable fingerprint: valid=" + std::to_string(build.valid ? 1 : 0) +
                                   " build=" + std::to_string(build.build));
    if (!scripthookv_ce::runtime::story3889::ExactBuild(build)) {
        scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
            scripthookv_ce::graphics::GraphicsLoaderFailure::UnsupportedBuild);
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                                   "Not verified Legacy 3889; no runtime configuration");
        return 0;
    }
    scripthookv_ce::Initialize(build);
    {
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(nullptr, path, 32768);
        if (length && length < 32768) {
            scripthookv_ce::graphics::PrepareGraphicsActivation3889(build, reinterpret_cast<std::uintptr_t>(gta),
                                                                    nullptr);
            scripthookv_ce::graphics::PollGraphicsActivation3889();
            if (scripthookv_ce::graphics::GraphicsStartupOnly3889()) {
                do {
                    scripthookv_ce::graphics::PollGraphicsActivation3889();
                    if (scripthookv_ce::graphics::GraphicsStartupFinished3889())
                        break;
                    Sleep(10);
                } while (scripthookv_ce::State() != scripthookv_ce::RuntimeState::ShuttingDown);
                if (scripthookv_ce::graphics::GraphicsStartupFinished3889()) {
                    scripthookv_ce::log::Write(
                        scripthookv_ce::log::Level::Info,
                        "Graphics.StartupOnly complete=1 schedulerArmed=0 asiDiscovery=0 poolCalls=0");
                    scripthookv_ce::log::Flush();
                    return 0;
                }
            }
        } else
            scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
                scripthookv_ce::graphics::GraphicsLoaderFailure::InvalidExecutablePath);
    }
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Build.Verified Legacy3889 SHA256=" + scripthookv_ce::engine::Sha256Hex(build.sha256) +
                                   " timestamp=" + std::to_string(build.timestamp) +
                                   " imageSize=" + std::to_string(build.imageSize));
    LogThreadInventory(gta);
    const auto tls = scripthookv_ce::runtime::thread3889::InspectCurrentThreadDetailed();
    scripthookv_ce::log::Write(
        scripthookv_ce::log::Level::Info,
        "Worker-thread TLS (NOT game-thread validation): status=" + std::to_string(static_cast<unsigned>(tls.status)) +
            " tid=" + std::to_string(tls.windowsThreadId) + " index=" + std::to_string(tls.snapshot.tlsIndex) +
            " block=" + std::to_string(static_cast<unsigned long long>(tls.tlsBlock)) + " active=" +
            std::to_string(
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(tls.snapshot.activeThread))) +
            " flag=" + std::to_string(tls.snapshot.contextFlag));
    if (!scripthookv_ce::graphics::GraphicsStartupOnly3889() &&
        !scripthookv_ce::runtime::ConfigureStoryGate3889(reinterpret_cast<std::uintptr_t>(gta))) {
        scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
            scripthookv_ce::graphics::GraphicsLoaderFailure::StoryGateConfiguration);
        return 0;
    }
    scripthookv_ce::runtime::story3889::Stability stability;
    auto previous = scripthookv_ce::runtime::story3889::Reason::WrongBuild;
    while (scripthookv_ce::State() != scripthookv_ce::RuntimeState::ShuttingDown) {
        scripthookv_ce::graphics::PollGraphicsActivation3889();
        if (scripthookv_ce::graphics::GraphicsStartupOnly3889()) {
            if (scripthookv_ce::graphics::GraphicsStartupFinished3889()) {
                scripthookv_ce::log::Write(
                    scripthookv_ce::log::Level::Info,
                    "Graphics.StartupOnly complete=1 schedulerArmed=0 asiDiscovery=0 poolCalls=0");
                scripthookv_ce::log::Flush();
                return 0;
            }
            Sleep(250);
            continue; // reuse the existing observation loop; never enter script admission
        }
        const auto gate = scripthookv_ce::runtime::InspectStoryGate3889();
        if (gate.reason != previous) {
            previous = gate.reason;
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       std::string("StoryGate.") +
                                           scripthookv_ce::runtime::story3889::Name(gate.reason) +
                                           " gameState=" + std::to_string(gate.snapshot.gameState) +
                                           " network=" + std::to_string(gate.snapshot.networkInProgress) +
                                           " session=" + std::to_string(gate.snapshot.sessionState) +
                                           " persistentId=" + std::to_string(gate.snapshot.persistentId));
        }
        if (stability.Observe(gate, GetTickCount64())) {
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "StoryGate.Stable durationMs=2000; arming bootstrap");
            if (!scripthookv_ce::runtime::ArmVerifiedStoryBootstrap3889()) {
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
                scripthookv_ce::graphics::PollGraphicsActivation3889();
                const auto current = scripthookv_ce::runtime::InspectStoryGate3889();
                if (!stopping && (!current.Allowed() ||
                                  scripthookv_ce::runtime::DispatchBootstrap::Instance().Status() ==
                                      scripthookv_ce::runtime::DispatchBootstrap::State::Stopping ||
                                  scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown)) {
                    stopping = true;
                    drainDeadline = GetTickCount64() + 10000;
                    scripthookv_ce::graphics::StopGraphicsActivation3889();
                    if (!current.Allowed() || scripthookv_ce::State() == scripthookv_ce::RuntimeState::ShuttingDown)
                        scripthookv_ce::runtime::NativeRuntime::Instance().Production().Close();
                    scripthookv_ce::log::Write(
                        scripthookv_ce::log::Level::Info,
                        "Shutdown.Requested reason=" +
                            std::string(!current.Allowed() ? scripthookv_ce::runtime::story3889::Name(current.reason)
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
            scripthookv_ce::graphics::StopGraphicsActivation3889();
            scripthookv_ce::graphics::PollGraphicsActivation3889();
            scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                       "Shutdown.Final bootstrapStatus=" +
                                           std::to_string(static_cast<unsigned>(
                                               scripthookv_ce::runtime::DispatchBootstrap::Instance().Status())));
            return 0;
        }
        Sleep(250);
    }
    scripthookv_ce::graphics::StopGraphicsActivation3889();
    scripthookv_ce::graphics::PollGraphicsActivation3889();
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Warning,
                               "StoryGate.Timeout; no scheduler hook installed and no ASI loaded");
    return 0;
}
DWORD WINAPI Worker(void *) noexcept {
    return scripthookv_ce::loader::StartupContained(WorkerBody, []() noexcept {
        scripthookv_ce::graphics::ReportGraphicsLoaderFailure3889(
            scripthookv_ce::graphics::GraphicsLoaderFailure::StartupException);
        scripthookv_ce::graphics::StopGraphicsActivation3889();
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
