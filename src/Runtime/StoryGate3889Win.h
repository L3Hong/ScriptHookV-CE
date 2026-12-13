#pragma once
#include "StoryGate3889.h"
namespace scripthookv_ce::runtime {
bool ConfigureStoryGate3889(std::uintptr_t base) noexcept;
bool AwaitStoryInstructionEvidence3889(std::uintptr_t base) noexcept;
story3889::Result InspectStoryGate3889() noexcept;
bool ArmVerifiedStoryBootstrap3889() noexcept;
} // namespace scripthookv_ce::runtime
