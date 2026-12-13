#pragma once
#include "scripthookv_ce/common.h"
namespace scripthookv_ce::graphics {
void PrepareEnhancedGraphics(const BuildInfo &, std::uintptr_t, const wchar_t *);
void PollEnhancedGraphics() noexcept;
void StopEnhancedGraphics() noexcept;
bool EnhancedGraphicsStartupFinished() noexcept;
} // namespace scripthookv_ce::graphics
