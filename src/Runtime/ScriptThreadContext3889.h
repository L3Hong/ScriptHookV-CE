#include "../Engine/GameBuildProfile3889.h"
#pragma once
#include <cstdint>
namespace scripthookv_ce::game {
struct GameBuildContext;
}
namespace scripthookv_ce::runtime::thread3889 {
// GTA Legacy 3889: previously observed TLS offsets; validation is read-only.
inline constexpr std::uintptr_t ActiveThreadTlsOffset = scripthookv_ce::game::legacy3889::TlsActive;
inline constexpr std::uintptr_t ContextFlagTlsOffset = scripthookv_ce::game::legacy3889::TlsFlag;
inline constexpr std::uintptr_t TlsIndexRva = scripthookv_ce::game::legacy3889::TlsIndex;
// An observed pointer is NOT proof that it is safe to impersonate this script thread.
struct Snapshot {
    void *activeThread{};
    std::uint32_t contextFlag{};
    std::uint32_t tlsIndex{};
    bool valid{};
};
// Detailed read-only status; no state changes or native execution.
enum class InspectStatus : std::uint32_t {
    Disabled = 0,
    MissingTlsBlock = 1,
    UnreadableActiveThread = 2,
    UnreadableContextFlag = 3,
    NoActiveThread = 4,
    SnapshotReady = 5
};
struct DetailedSnapshot {
    Snapshot snapshot{};
    InspectStatus status{InspectStatus::Disabled};
    std::uint32_t windowsThreadId{};
    std::uintptr_t tlsBlock{};
};
DetailedSnapshot InspectCurrentThreadDetailed() noexcept;
// Must be called only after fingerprinting GTA Legacy 3889. Read-only, no hooks.
bool ConfigureTlsInspection(bool verifiedLegacy3889) noexcept;
bool ConfigureResolvedTls(const scripthookv_ce::game::GameBuildContext &) noexcept;
void DisableTlsInspection() noexcept;
// Does not modify the GTA TLS or fabricate a script thread.
Snapshot InspectCurrentThread() noexcept;
// General-purpose scoped swap for a validated pointer slot. Not used for GTA yet.
template <class T> class ScopedSwap {
  public:
    ScopedSwap(T *&slot, T *replacement) noexcept : slot_(slot), previous_(slot) {
        slot_ = replacement;
    }
    ~ScopedSwap() noexcept {
        slot_ = previous_;
    }
    ScopedSwap(const ScopedSwap &) = delete;
    ScopedSwap &operator=(const ScopedSwap &) = delete;

  private:
    T *&slot_;
    T *previous_;
};
} // namespace scripthookv_ce::runtime::thread3889
