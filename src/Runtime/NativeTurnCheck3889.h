#pragma once
#include "StoryGate3889.h"
namespace scripthookv_ce::runtime::turn3889 {
// Requires a successful FULL WAIT-entry validation and an unexpired dynamic
// turn proof. This helper alone must never grant execution permission.
enum class Rejection {
    None,
    StoryFlags,
    ChangingStory,
    ThreadIdentity,
    ActiveScript
};
inline const char *Name(Rejection reason) noexcept {
    constexpr const char *names[]{"None", "StoryFlags", "ChangingStory", "ThreadIdentity", "ActiveScript"};
    return names[static_cast<unsigned>(reason)];
}
inline Rejection Check(const registration3889::Reader &reader, const scripthookv_ce::game::GameBuildContext &game,
                       std::uintptr_t thread, std::uint32_t id) noexcept {
    const auto first = story3889::Flags(reader, game.base, &game);
    if (!first.Allowed())
        return Rejection::StoryFlags;
    const auto second = story3889::Flags(reader, game.base, &game);
    if (!second.Allowed())
        return Rejection::StoryFlags;
    if (first.snapshot != second.snapshot)
        return Rejection::ChangingStory;
    scripthookv_ce::game::legacy3889::ScriptThreadHeader header{};
    if (!id || !story3889::Read(reader, thread, header) || header.id != id ||
        header.hash != program3889::MainPersistentHash || header.state >= 2 ||
        (header.vtable != game.base + scripthookv_ce::game::legacy3889::DerivedVtable &&
         header.vtable != game.base + scripthookv_ce::game::legacy3889::BaseVtable))
        return Rejection::ThreadIdentity;
    std::uintptr_t active{};
    if (!story3889::Read(reader, game.activeScript, active) || active != thread)
        return Rejection::ActiveScript;
    return Rejection::None;
}
} // namespace scripthookv_ce::runtime::turn3889
