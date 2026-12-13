#include "BuildBackend.h"
#include "Backends/Legacy3889Backend.h"
#include "Backends/Enhanced1158Backend.h"
#include "../Engine/BuildCatalog.h"
#include "../Diagnostics/Logger.h"
#include "scripthookv_ce/runtime.h"
#include <string>

namespace scripthookv_ce::runtime {

const BuildBackend *FindBuildBackend(const game::BuildProfile &profile) noexcept {
    // Register each implementation against its exact profile. Never reuse an
    // older backend implicitly when a new version is added to the catalogue.
    if (&profile == &game::Legacy3889Profile && profile.backend == game::BackendId::Legacy3889)
        return Legacy3889Backend.Complete() ? &Legacy3889Backend : nullptr;
    if (&profile == &game::Enhanced1158Profile && profile.backend == game::BackendId::Enhanced1158_16)
        return Enhanced1158Backend.Complete() ? &Enhanced1158Backend : nullptr;
    return nullptr;
}

const BuildBackend *FindBuildBackend(const BuildInfo &build) noexcept {
    const auto *profile = game::FindBuildProfile(build);
    return profile ? FindBuildBackend(*profile) : nullptr;
}

void ReportBackendLoaderFailure(graphics::GraphicsLoaderFailure failure) noexcept {
    if (const auto *backend = FindBuildBackend(Build())) {
        backend->reportFailure(failure);
        return;
    }
    try {
        log::Write(log::Level::Warning,
                   "Startup.Rejected backend=unavailable failure=" + std::to_string(static_cast<unsigned>(failure)));
    } catch (...) {
    }
}

} // namespace scripthookv_ce::runtime
