#pragma once
#include "GameBuildResolver.h"
#include "../Runtime/StoryGate3889.h"
#include "../Runtime/CheckedEntityPools.h"
namespace scripthookv_ce::game {
struct PoolProfileReport {
    runtime::checked_pools::State state{runtime::checked_pools::State::Disabled};
    runtime::checked_pools::Bindings bindings{};
    const char *reason = "DisabledByPolicy";
};
// Optional, independent inspection. Does not mutate/publish the native context,
// read captured heap pointers, install hooks, or enable pool exports.
inline PoolProfileReport InspectPoolProfile3889(const Image &image, const scripthookv_ce::BuildInfo &build,
                                                bool requested = false) noexcept {
    using namespace legacy3889;
    using runtime::checked_pools::State;
    PoolProfileReport report;
    if (!requested)
        return report;
    report.state = State::ProfileRejected;
    report.reason = "BuildOrImage";
    if (!runtime::story3889::ExactBuild(build) || !image.base || image.base > UINTPTR_MAX - image.bytes.size() ||
        (image.bytes.size() != ImageSize && image.bytes.size() != DumpImageSize))
        return report;
    const auto code = [&](std::uintptr_t rva, const auto &expected) {
        if (!image.In(rva, sizeof expected, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE))
            return false;
        for (std::size_t i = 0; i < sizeof expected; ++i)
            if (image.bytes[rva + i] != expected[i])
                return false;
        return true;
    };
    report.reason = "CodeEvidence";
    if (!code(pools::CreateGuid, pools::CreateGuidBytes) ||
        !code(pools::GenerationLookup, pools::GenerationLookupBytes) ||
        !code(pools::Allocator, pools::AllocatorBytes) || !code(pools::ComponentLookup, pools::ComponentLookupBytes) ||
        !code(pools::ComponentLookupBody, pools::ComponentLookupBodyBytes) ||
        !code(pools::GuidType, pools::GuidTypeBytes))
        return report;
    for (const auto &ref : pools::References) {
        report.reason = "ReferenceEvidence";
        if (!image.In(ref.site, ref.bytes.size(), IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
            !std::equal(ref.bytes.begin(), ref.bytes.end(), image.bytes.begin() + ref.site))
            return report;
        std::int32_t displacement{};
        std::memcpy(&displacement, image.bytes.data() + ref.site + 3, 4);
        if (static_cast<std::int64_t>(ref.site) + 7 + displacement != static_cast<std::int64_t>(ref.target))
            return report;
        report.reason = "TargetSection";
        if (!image.In(ref.target, 8, IMAGE_SCN_MEM_READ, IMAGE_SCN_MEM_EXECUTE))
            return report;
    }
    report.bindings = {image.base,
                       image.base + pools::Guid,
                       image.base + pools::Vehicles,
                       image.base + pools::Peds,
                       image.base + pools::Objects,
                       image.base + pools::Pickups,
                       image.base + pools::CreateGuid,
                       image.base + pools::GuidVtable,
                       true};
    report.state = State::ProfileVerified;
    report.reason = "StaticEvidenceOnly_LifetimeTypeAndProvenanceMissing";
    return report;
}
// There is deliberately no switch, INI or export that converts a metadata
// profile into a production lifetime lease. Even explicit inspection stays
// blocked until the missing GTA invariants have a concrete implementation.
inline PoolProfileReport ProductionPoolReadiness(const Image &image, const scripthookv_ce::BuildInfo &build,
                                                 bool inspect = false) noexcept {
    auto report = InspectPoolProfile3889(image, build, inspect);
    if (report.state == runtime::checked_pools::State::ProfileVerified)
        report.state = runtime::checked_pools::State::BlockedLifetime;
    return report;
}
} // namespace scripthookv_ce::game
