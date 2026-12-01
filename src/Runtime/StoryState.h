#pragma once
#include <cstdint>
namespace scripthookv_ce::runtime::story {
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
} // namespace scripthookv_ce::runtime::story
