#include "GameBuildContextWin.h"
#include "../Runtime/BuildBackend.h"

namespace scripthookv_ce::game {
const GameBuildContext *InitializeGameBuildContext(const BuildInfo &build, std::uintptr_t base) noexcept {
    const auto *backend = runtime::FindBuildBackend(build);
    return backend ? backend->initializeContext(build, base) : nullptr;
}
} // namespace scripthookv_ce::game
