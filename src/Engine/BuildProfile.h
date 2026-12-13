#pragma once

#include "scripthookv_ce/common.h"
#include "../Runtime/NativeTranslation.h"
#include <span>

namespace scripthookv_ce::game {

enum class BuildId {
    Legacy3889,
    Enhanced1158_16
};
enum class BackendId {
    Legacy3889,
    Enhanced1158_16
};

enum class SignatureId : std::size_t {
    ProgramLookup,
    ProgramLookupCall,
    InterpreterNative,
    StoryLoading,
    StoryNetwork,
    StoryObject,
    TimerBody,
    Count
};

struct GameSignature {
    SignatureId id;
    const char *name;
    const char *pattern;
    std::uintptr_t expectedRva;
};

struct BuildProfile {
    BuildId id;
    const char *name;
    GameFamily family;
    std::uint32_t build;
    std::uint32_t imageSize;
    std::uint32_t timestamp;
    std::array<std::uint8_t, 32> fingerprint;
    int sdkVersion;
    std::array<std::uint16_t, 4> fileVersion;
    BackendId backend;
    runtime::translation::Profile translation;
    std::span<const GameSignature> signatures;

    bool Matches(const BuildInfo &observed) const noexcept {
        return observed.valid && observed.family == family && observed.build == build &&
               observed.imageSize == imageSize && observed.timestamp == timestamp && observed.sha256 == fingerprint;
    }
};

} // namespace scripthookv_ce::game
