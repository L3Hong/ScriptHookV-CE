#pragma once

#include "BuildProfile.h"
#include "GameSignatures.h"
#include <string_view>

namespace scripthookv_ce::game {

// Registration is explicit. A new fingerprint cannot inherit another build's
// runtime implementation just because its version or patterns look similar.
inline constexpr BuildProfile Legacy3889Profile{.id = BuildId::Legacy3889,
                                                .name = "Legacy 1.0.3889.0",
                                                .family = GameFamily::Legacy,
                                                .build = legacy3889::Build,
                                                .imageSize = static_cast<std::uint32_t>(legacy3889::ImageSize),
                                                .timestamp = legacy3889::Timestamp,
                                                .fingerprint = legacy3889::Fingerprint,
                                                .sdkVersion = legacy3889::ScriptHookVersion,
                                                .fileVersion = legacy3889::FileVersion,
                                                .backend = BackendId::Legacy3889,
                                                .translation = runtime::translation::Profile::Legacy3889,
                                                .signatures = legacy3889::Signatures};

inline constexpr std::array<const BuildProfile *, 1> BuildCatalog{&Legacy3889Profile};

inline const BuildProfile *FindBuildProfile(const BuildInfo &observed,
                                            std::span<const BuildProfile *const> catalogue = BuildCatalog) noexcept {
    const BuildProfile *selected{};
    for (const auto *profile : catalogue) {
        if (!profile->Matches(observed))
            continue;
        if (selected)
            return nullptr; // Ambiguous registrations must never select by order.
        selected = profile;
    }
    return selected;
}

// This is diagnostic classification only. It never authorizes runtime access.
// Retain recognition of the Enhanced version previously identified by this repo.
inline GameFamily RecognizeVersion(std::uint32_t build) noexcept {
    GameFamily family{GameFamily::Unknown};
    for (const auto *profile : BuildCatalog) {
        if (profile->build != build)
            continue;
        if (family != GameFamily::Unknown && family != profile->family)
            return GameFamily::Unknown;
        family = profile->family;
    }
    if (family == GameFamily::Unknown && build == 1158)
        return GameFamily::Enhanced;
    return family;
}

// Prefer exact disk identity when recognizing a newly registered build. Family
// is an output here, so overlapping Legacy/Enhanced version numbers are safe.
inline GameFamily IdentifyExecutable(const BuildInfo &observed) noexcept {
    auto candidate = observed;
    const BuildProfile *selected{};
    for (const auto *profile : BuildCatalog) {
        candidate.family = profile->family;
        if (!profile->Matches(candidate))
            continue;
        if (selected)
            return GameFamily::Unknown;
        selected = profile;
    }
    return selected ? selected->family : RecognizeVersion(observed.build);
}

} // namespace scripthookv_ce::game
