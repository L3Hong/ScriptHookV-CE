#pragma once
#include "scripthookv_ce/runtime.h"
namespace scripthookv_ce::graphics {
// Called only by the existing loader worker, after exact build verification.
// Production ignores the reserved INI argument. No startup device is fabricated.
void PrepareGraphicsActivation3889(const BuildInfo &, std::uintptr_t base, const wchar_t *ini);
void PollGraphicsActivation3889() noexcept;
void StopGraphicsActivation3889() noexcept;
bool GraphicsActivationPending3889() noexcept;
bool GraphicsStartupOnly3889() noexcept;
bool GraphicsStartupFinished3889() noexcept;
enum class GraphicsLoaderFailure {
    MissingMainModule,
    UnsupportedProcess,
    UnsupportedBuild,
    InvalidExecutablePath,
    StartupException,
    StoryGateConfiguration
};
void ReportGraphicsLoaderFailure3889(GraphicsLoaderFailure) noexcept;
} // namespace scripthookv_ce::graphics
