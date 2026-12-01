#pragma once
#include "common.h"
namespace scripthookv_ce {
RuntimeState State() noexcept;
const BuildInfo &Build() noexcept;
void Initialize(const BuildInfo &build) noexcept;
void RequestShutdown() noexcept;
} // namespace scripthookv_ce
