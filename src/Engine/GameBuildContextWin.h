#pragma once
#include "GameBuildContext.h"
#include "scripthookv_ce/common.h"
#include <atomic>

namespace scripthookv_ce::game {
// Backends publish one immutable, process-lifetime context after validating
// their own layout. Shared consumers never select or infer a game layout.
inline std::atomic<const GameBuildContext *> publishedContext{};
inline const GameBuildContext *GetGameBuildContext() noexcept {
    return publishedContext.load(std::memory_order_acquire);
}
const GameBuildContext *InitializeGameBuildContext(const BuildInfo &, std::uintptr_t base) noexcept;
} // namespace scripthookv_ce::game