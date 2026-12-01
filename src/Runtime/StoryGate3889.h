#include "../Engine/GameBuildProfile3889.h"
#include "../Engine/GameBuildContext.h"
#pragma once
#include "ScriptThreadPool3889.h"
#include "Program3889.h"
#include "scripthookv_ce/runtime.h"
#include <array>
#include <cstring>
namespace scripthookv_ce::runtime::story3889 {
inline constexpr std::uintptr_t GameStateRva = scripthookv_ce::game::legacy3889::GameState;
inline constexpr std::uintptr_t NetworkInProgressRva = scripthookv_ce::game::legacy3889::NetworkProgress;
inline constexpr std::uintptr_t NetworkObjectRva = scripthookv_ce::game::legacy3889::NetworkObject;
inline constexpr std::uintptr_t SessionStateOffset = scripthookv_ce::game::legacy3889::SessionState;
enum class Reason {
    Allowed,
    WrongBuild,
    CodeMismatch,
    Unreadable,
    Loading,
    NetworkActive,
    MissingPersistent,
    MalformedPool,
    Changing
};
struct Snapshot {
    std::uint32_t gameState{};
    std::uint8_t networkInProgress{};
    std::uintptr_t networkObject{};
    std::int32_t sessionState{};
    std::uintptr_t persistent{};
    std::uint32_t persistentId{};
    bool operator==(const Snapshot &) const = default;
};
struct Result {
    Reason reason{Reason::Unreadable};
    Snapshot snapshot{};
    bool Allowed() const {
        return reason == Reason::Allowed;
    }
};
inline bool ExactBuild(const scripthookv_ce::BuildInfo &build) noexcept {
    constexpr auto hash = scripthookv_ce::game::legacy3889::Fingerprint;
    return build.valid && build.family == scripthookv_ce::GameFamily::Legacy &&
           build.build == scripthookv_ce::game::legacy3889::Build &&
           build.imageSize == scripthookv_ce::game::legacy3889::ImageSize &&
           build.timestamp == scripthookv_ce::game::legacy3889::Timestamp && build.sha256 == hash;
}
template <class T> bool Read(const registration3889::Reader &reader, std::uintptr_t address, T &value) noexcept {
    return reader.read && address >= 0x10000 && address <= UINTPTR_MAX - sizeof(T) &&
           reader.read(reader.context, address, &value, sizeof value);
}
inline bool Evidence(const registration3889::Reader &reader, std::uintptr_t base) noexcept {
    if (!base || base > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ImageSize)
        return false;
    // These instruction bytes agree in the Desktop and rebased 3889 dumps.
    struct Probe {
        std::uintptr_t rva;
        const unsigned char *bytes;
        std::size_t size;
    };
    const auto &progress = scripthookv_ce::game::legacy3889::Evidence_progress;
    const auto &active = scripthookv_ce::game::legacy3889::Evidence_active;
    const auto &started = scripthookv_ce::game::legacy3889::Evidence_started;
    const auto &loading = scripthookv_ce::game::legacy3889::Evidence_loading;
    const auto &activeCompare = scripthookv_ce::game::legacy3889::Evidence_activeCompare;
    const auto &startedCompare = scripthookv_ce::game::legacy3889::Evidence_startedCompare;
    for (const auto &probe : std::array<Probe, 6>{
             {{scripthookv_ce::game::legacy3889::ProgressProbe, progress, sizeof progress},
              {scripthookv_ce::game::legacy3889::ActiveProbe, active, sizeof active},
              {scripthookv_ce::game::legacy3889::StartedProbe, started, sizeof started},
              {scripthookv_ce::game::legacy3889::LoadingProbe, loading, sizeof loading},
              {scripthookv_ce::game::legacy3889::ActiveCompare, activeCompare, sizeof activeCompare},
              {scripthookv_ce::game::legacy3889::StartedCompare, startedCompare, sizeof startedCompare}}}) {
        unsigned char actual[32]{};
        if (!reader.read || !reader.read(reader.context, base + probe.rva, actual, probe.size) ||
            std::memcmp(actual, probe.bytes, probe.size))
            return false;
    }
    return true;
}
// Fresh bounded flags for an already-proven scheduler turn. Does not establish
// pool membership or execution permission; Once/Inspect retain those checks.
inline Result Flags(const registration3889::Reader &reader, std::uintptr_t base,
                    const scripthookv_ce::game::GameBuildContext *game = nullptr) noexcept {
    Result result{};
    auto &snapshot = result.snapshot;
    if (game && game->base != base)
        return result;
    if (!base || base > UINTPTR_MAX - scripthookv_ce::game::legacy3889::ImageSize ||
        !Read(reader, game ? game->gameState : base + GameStateRva, snapshot.gameState) ||
        !Read(reader, game ? game->networkProgress : base + NetworkInProgressRva, snapshot.networkInProgress) ||
        !Read(reader, game ? game->networkObject : base + NetworkObjectRva, snapshot.networkObject))
        return result;
    if (snapshot.gameState != 0) {
        result.reason = Reason::Loading;
        return result;
    }
    if (snapshot.networkInProgress > 1)
        return result;
    if (snapshot.networkInProgress) {
        result.reason = Reason::NetworkActive;
        return result;
    }
    // A NULL object makes the original natives return false; we deliberately
    // classify it as unknown rather than infer Story Mode from missing data.
    const auto sessionOffset = game ? game->sessionStateOffset : SessionStateOffset;
    if (snapshot.networkObject < 0x10000 ||
        snapshot.networkObject > UINTPTR_MAX - sessionOffset - sizeof(std::int32_t) ||
        !Read(reader, snapshot.networkObject + sessionOffset, snapshot.sessionState))
        return result;
    if (snapshot.sessionState != 0) {
        result.reason = Reason::NetworkActive;
        return result;
    }
    result.reason = Reason::Allowed;
    return result;
}
inline Result Once(const registration3889::Reader &reader, std::uintptr_t base,
                   const scripthookv_ce::game::GameBuildContext *game = nullptr) noexcept {
    auto result = Flags(reader, base, game);
    if (!result.Allowed())
        return result;
    auto &snapshot = result.snapshot;
    std::array<threads3889::Thread, 4096> threads{};
    const auto pool = threads3889::Enumerate(reader, base, threads);
    if (pool.malformed || pool.truncated) {
        result.reason = Reason::MalformedPool;
        return result;
    }
    for (std::size_t i = 0; i < pool.written; ++i) {
        const auto &thread = threads[i];
        if (thread.hash == program3889::MainPersistentHash) {
            if (snapshot.persistent) {
                result.reason = Reason::MalformedPool;
                return result;
            }
            snapshot.persistent = thread.address;
            snapshot.persistentId = thread.id;
        }
    }
    result.reason = snapshot.persistent ? Reason::Allowed : Reason::MissingPersistent;
    return result;
}
inline Result Inspect(const registration3889::Reader &reader, std::uintptr_t base,
                      const scripthookv_ce::game::GameBuildContext *game = nullptr) noexcept {
    auto first = Once(reader, base, game);
    if (!first.Allowed())
        return first;
    auto second = Once(reader, base, game);
    if (!second.Allowed())
        return second;
    if (first.snapshot != second.snapshot)
        second.reason = Reason::Changing;
    return second;
}
// Worker requires sustained eligibility; every game callback independently
// rechecks memory. A previous allow result is never a permission cache.
class Stability {
  public:
    bool Observe(const Result &result, std::uint64_t now) noexcept {
        if (!result.Allowed()) {
            Reset();
            return false;
        }
        if (!seen_ || result.snapshot != snapshot_ || now < since_) {
            snapshot_ = result.snapshot;
            since_ = now;
            seen_ = true;
            return false;
        }
        return now - since_ >= 2000;
    }
    void Reset() noexcept {
        seen_ = false;
        since_ = 0;
    }

  private:
    Snapshot snapshot_{};
    std::uint64_t since_{};
    bool seen_{};
};
inline const char *Name(Reason reason) noexcept {
    constexpr const char *names[]{"Allowed",       "WrongBuild",        "CodeMismatch",  "Unreadable", "Loading",
                                  "NetworkActive", "MissingPersistent", "MalformedPool", "Changing"};
    return names[static_cast<unsigned>(reason)];
}
} // namespace scripthookv_ce::runtime::story3889
