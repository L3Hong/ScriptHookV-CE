#include "ScriptThreadContext3889.h"
#include "../Engine/GameBuildContext.h"
#if defined(_WIN64)
#include <windows.h>
#include <atomic>
#include <limits>
#include <cstring>
#include <intrin.h>
namespace scripthookv_ce::runtime::thread3889 {
namespace {
std::atomic<DWORD> g_tlsIndex{TLS_OUT_OF_INDEXES};
std::atomic<std::uintptr_t> g_activeOffset{ActiveThreadTlsOffset}, g_flagOffset{ContextFlagTlsOffset};
// All reads go through ReadProcessMemory to avoid dereferencing stale/invalid pointers.
bool readLocal(std::uintptr_t address, void *output, std::size_t bytes) noexcept {
    if (!address || !output || !bytes)
        return false;
    SIZE_T done{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(address), output, bytes, &done) != FALSE &&
           done == bytes;
}
} // namespace
void DisableTlsInspection() noexcept {
    g_tlsIndex.store(TLS_OUT_OF_INDEXES, std::memory_order_release);
}
bool ConfigureResolvedTls(const scripthookv_ce::game::GameBuildContext &game) noexcept {
    DWORD index{};
    if (game.build != scripthookv_ce::game::legacy3889::Build || !readLocal(game.tlsIndex, &index, sizeof index) ||
        index >= 1088 || game.tlsActive != scripthookv_ce::game::legacy3889::TlsActive ||
        game.tlsFlag != scripthookv_ce::game::legacy3889::TlsFlag)
        return false;
    g_activeOffset.store(game.tlsActive);
    g_flagOffset.store(game.tlsFlag);
    g_tlsIndex.store(index, std::memory_order_release);
    return true;
}
bool ConfigureTlsInspection(bool verifiedLegacy3889) noexcept {
    DisableTlsInspection();
    if (!verifiedLegacy3889)
        return false;
    const HMODULE module = GetModuleHandleW(L"GTA5.exe");
    if (!module)
        return false;
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    if (base > (std::numeric_limits<std::uintptr_t>::max)() - TlsIndexRva)
        return false;
    DWORD index{};
    if (!readLocal(base + TlsIndexRva, &index, sizeof(index)))
        return false;
    // This is the PE static TLS index used through GS:[0x58], not a
    // TlsAlloc index used by TlsGetValue. The bound is only a sanity check.
    if (index == TLS_OUT_OF_INDEXES || index >= 1088)
        return false;
    g_tlsIndex.store(index, std::memory_order_release);
    return true;
}
DetailedSnapshot InspectCurrentThreadDetailed() noexcept {

    DetailedSnapshot out{};
    out.windowsThreadId = GetCurrentThreadId();
    const DWORD index = g_tlsIndex.load(std::memory_order_acquire);
    if (index == TLS_OUT_OF_INDEXES)
        return out;
    out.snapshot.tlsIndex = index;
    const auto vector = static_cast<std::uintptr_t>(__readgsqword(0x58));
    std::uintptr_t tls{};
    if (!vector || !readLocal(vector + static_cast<std::uintptr_t>(index) * sizeof(void *), &tls, sizeof(tls)) ||
        !tls) {
        out.status = InspectStatus::MissingTlsBlock;
        return out;
    }
    out.tlsBlock = tls;
    if (tls > (std::numeric_limits<std::uintptr_t>::max)() - ContextFlagTlsOffset - sizeof(std::uint32_t)) {
        out.status = InspectStatus::UnreadableActiveThread;
        return out;
    }
    if (!readLocal(tls + g_activeOffset.load(), &out.snapshot.activeThread, sizeof(out.snapshot.activeThread))) {
        out.status = InspectStatus::UnreadableActiveThread;
        return out;
    }
    std::uint8_t flag{};
    if (!readLocal(tls + g_flagOffset.load(), &flag, sizeof(flag))) {
        out.status = InspectStatus::UnreadableContextFlag;
        return out;
    }
    out.snapshot.contextFlag = flag;
    if (!out.snapshot.activeThread) {
        out.status = InspectStatus::NoActiveThread;
        return out;
    }
    out.snapshot.valid = true;
    out.status = InspectStatus::SnapshotReady;
    return out;
}
Snapshot InspectCurrentThread() noexcept {
    return InspectCurrentThreadDetailed().snapshot;
}

} // namespace scripthookv_ce::runtime::thread3889
#else
namespace scripthookv_ce::runtime::thread3889 {
void DisableTlsInspection() noexcept {}
bool ConfigureTlsInspection(bool) noexcept {
    return false;
}
Snapshot InspectCurrentThread() noexcept {
    return {};
}
DetailedSnapshot InspectCurrentThreadDetailed() noexcept {
    return {};
}
} // namespace scripthookv_ce::runtime::thread3889
#endif
