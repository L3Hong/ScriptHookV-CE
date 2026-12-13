#include "GameBuildResolver.h"
#include "BuildCatalog.h"
#include "Legacy3889Resolver.h"

namespace scripthookv_ce::game {
Report Resolve(const Image &image, const BuildInfo &build) {
    const auto *profile = FindBuildProfile(build);
    if (!profile)
        return {{}, {"Build.Rejected unsupported fingerprint; no fallback"}};
    switch (profile->backend) {
    case BackendId::Legacy3889:
        return ResolveLegacy3889(image, build);
    case BackendId::Enhanced1158_16:
        return enhanced1158::ResolveRuntime(image, build);
    }
    return {{}, {"Build.Rejected no address resolver registered"}};
}
} // namespace scripthookv_ce::game
