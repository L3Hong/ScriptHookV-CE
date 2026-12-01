#include "StartupSignatureAudit.h"
#include "WindowsImageSnapshot.h"
#include "SignatureAudit.h"
#include "BuildCatalog.h"
#include "../Diagnostics/Logger.h"

namespace scripthookv_ce::engine {

void LogStartupSignatureAudit(std::uintptr_t base, const BuildInfo &build) noexcept {
    try {
        game::Image image;

        if (!game::Snapshot(base, image, 0)) {
            log::Write(log::Level::Warning,
                       "SignatureAudit.Startup unavailable=snapshot_failed; runtime validation remains required");
            return;
        }
        const auto *exact = game::FindBuildProfile(build);
        bool scanned{};
        for (const auto *profile : game::BuildCatalog) {
            if (exact ? profile != exact : build.family != GameFamily::Unknown && profile->family != build.family)
                continue;
            scanned = true;
            const auto prefix = std::string("SignatureAudit.Startup profile=") + profile->name + " ";
            log::Write(log::Level::Info, prefix + "diagnosticOnly=1");
            const auto audit = game::AuditSignatures(image, profile->signatures);
            for (const auto &diagnostic : audit.diagnostics)
                log::Write(log::Level::Info, prefix + diagnostic);
            log::Write(audit.Passed() ? log::Level::Info : log::Level::Warning,
                       prefix +
                           (audit.Passed()
                                ? "passed=1 permissionGranted=0"
                                : "passed=0 permissionGranted=0; code may not yet be decoded or the image changed"));
        }
        if (!scanned)
            log::Write(log::Level::Info, "SignatureAudit.Startup unavailable=no_catalogue_for_edition");
    } catch (...) {
        // An optional diagnostic must never alter loader admission or shutdown.
        try {
            log::Write(log::Level::Warning,
                       "SignatureAudit.Startup unavailable=exception; runtime validation remains required");
        } catch (...) {
        }
    }
}

} // namespace scripthookv_ce::engine
