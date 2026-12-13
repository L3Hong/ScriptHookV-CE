#pragma once

#include "GameBuildProfile3889.h"
#include "BuildProfile.h"
#include <array>
#include <cstddef>
#include <cstdint>

// All searchable game signatures live here. Exact instruction evidence and
// structure layouts remain in the build profiles; a wildcard match never
// replaces those checks or authorizes an unknown executable.
namespace scripthookv_ce::game::legacy3889 {

inline constexpr char SignatureProgramLookup[] =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 48 8D 0D ? ? ? ?";
inline constexpr char SignatureProgramLookupCall[] = "48 8D 0D ? ? ? ? E8 ? ? ? ? 8B 13 4C 8D 0D";
inline constexpr char SignatureInterpreterNative[] = "48 8D 4D 97 41 FF D0 41 83 7F 08 00";
inline constexpr char SignatureStoryLoading[] = "8B 05 ? ? ? ? FF C8 83 F8 02 77 0C";
inline constexpr char SignatureStoryNetwork[] = "48 8B 01 0F B6 15 ? ? ? ? 89 10";
inline constexpr char SignatureStoryObject[] = "48 8B 0D ? ? ? ? 33 C0 48 85 C9 0F 84 ? ? ? ? E9 ? ? ? ?";
inline constexpr char SignatureTimerBody[] = "48 8B 11 8B 05 ? ? ? ? 89 02 48 8D 64 24 08 FF 64 24 F8";

inline constexpr std::array<GameSignature, static_cast<std::size_t>(SignatureId::Count)> Signatures{
    {{SignatureId::ProgramLookup, "Program.Lookup", SignatureProgramLookup, ProgramLookup},
     {SignatureId::ProgramLookupCall, "Program.LookupCall", SignatureProgramLookupCall, ProgramLookupCall},
     {SignatureId::InterpreterNative, "Interpreter.Native", SignatureInterpreterNative, NativeSite},
     {SignatureId::StoryLoading, "Story.Loading", SignatureStoryLoading, LoadingProbe},
     {SignatureId::StoryNetwork, "Story.Network", SignatureStoryNetwork, ProgressProbe},
     {SignatureId::StoryObject, "Story.Object", SignatureStoryObject, ActiveProbe},
     {SignatureId::TimerBody, "Timer.Body", SignatureTimerBody, TimerBody}}};

static_assert(
    [] {
        for (std::size_t index = 0; index < Signatures.size(); ++index)
            if (static_cast<std::size_t>(Signatures[index].id) != index)
                return false;
        return true;
    }(),
    "Signature catalogue order must match SignatureId");

} // namespace scripthookv_ce::game::legacy3889
