#pragma once
#include "BuildResolution.h"

namespace scripthookv_ce::game {
// Only this dispatcher selects a resolver. Each implementation retains its own
// exact evidence checks; unsupported editions never fall through to Legacy.
Report Resolve(const Image &image, const BuildInfo &build);
} // namespace scripthookv_ce::game
