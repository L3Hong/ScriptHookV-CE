#include "Registration3889.h"
#include "StoryGate3889.h"
#include "NativeRuntime.h"
#include <sstream>
#include "ScriptThreadContext3889.h"
#include "scripthookv_ce/runtime.h"
#include "../Engine/GameBuildContextWin.h"
#include "../Engine/Legacy3889ContextWin.h"
#include <windows.h>
#include <atomic>
#include "../Diagnostics/Logger.h"
namespace scripthookv_ce::runtime {
namespace {
std::atomic<std::uintptr_t> g_imageBase{};
bool readLocal(void *, std::uintptr_t address, void *out, std::size_t bytes) noexcept {
    SIZE_T done{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(address), out, bytes, &done) &&
           done == bytes;
}
NativeHandler resolve3889(std::uint64_t hash) noexcept {

    const auto *game = scripthookv_ce::game::GetGameBuildContext();
    if (!game || game->base != g_imageBase.load())
        return nullptr;
    auto found = registration3889::FindAtTable({readLocal, nullptr}, game->registrationTable, hash);
    return found.malformed || !game->ContainsCode(found.handler) ||
        !scripthookv_ce::game::Memory(game->base, found.handler, scripthookv_ce::game::PageRole::Code)
        ? nullptr : reinterpret_cast<NativeHandler>(found.handler);
}
} // namespace
// Activation is deliberately restricted to the exact fingerprinted Legacy build.
// This does NOT start a scheduler, patch game code, or make ASI calls safe.
bool ConfigureRegistration3889(const scripthookv_ce::BuildInfo &build) noexcept {
    NativeRuntime::Instance().SetResolver(nullptr);
    g_imageBase = 0;
    if (!story3889::ExactBuild(build))
        return false;
    const auto *game = scripthookv_ce::game::GetGameBuildContext();
    if (!game) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                   "Native.ResolverDeferred reason=GameBuildContextNotPublished");
        return false;
    }
    const auto module = GetModuleHandleW(L"GTA5.exe");
    if (!module)
        return false;
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    if (game->base != base || game->registrationTable != base + scripthookv_ce::game::legacy3889::RegistrationTable)
        return false;
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    if (!tls.snapshot.valid || tls.snapshot.contextFlag != 1 || !tls.snapshot.activeThread ||
        tls.windowsThreadId != GetCurrentThreadId()) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                                   "Native.ResolverDeferred reason=ValidatedScriptTlsRequired");
        return false;
    }
    const auto wait =
        registration3889::FindAtTable({readLocal, nullptr}, game->registrationTable, 0x4EDE34FBADD967A6ull);
    const auto start =
        registration3889::FindAtTable({readLocal, nullptr}, game->registrationTable, 0xE81651AD79516E48ull);
    if (wait.malformed || start.malformed || !wait.handler || !start.handler || !game->ContainsCode(wait.handler) ||
        !game->ContainsCode(start.handler)) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Error,
                                   "Native.ResolverRejected reason=WaitOrStartRegistrationInvalid");
        return false;
    }
    g_imageBase = base;
    NativeRuntime::Instance().SetResolver(resolve3889);
    scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info,
                               "Native.ResolverReady contextPublished=1 scriptTlsValidated=1 waitAndStartValidated=1");
    return true;
}
} // namespace scripthookv_ce::runtime
