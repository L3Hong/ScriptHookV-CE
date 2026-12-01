#include "Legacy3889Backend.h"
#include "../NativeRuntime.h"
#include "../ScriptThreadContext3889.h"
#include "../StoryGate3889Win.h"
#include "../../Engine/BuildCatalog.h"
#include "../../Engine/Legacy3889ContextWin.h"
#include "../GlobalAddress.h"
#include "../NativeArgumentAdjustment3889.h"
#include "../../Graphics/GraphicsActivation3889.h"
#include "../../Diagnostics/Logger.h"
#include <string>

namespace scripthookv_ce::runtime {
namespace {
std::uint64_t *ResolveGlobal(std::int32_t index) noexcept {
    const auto *context = game::GetGameBuildContext();
    if (!context || !game::Legacy3889Profile.Matches(Build()) || context->build != game::Legacy3889Profile.build)
        return nullptr;
    return reinterpret_cast<std::uint64_t *>(
        GlobalAddress(context->globals, index,
                      [](auto address, void *out, auto size) { return game::LocalRead(nullptr, address, out, size); }));
}

void AdjustNativeArguments(std::uint64_t incoming, std::span<std::uint64_t> args) noexcept {
    nativeabi::Adjust(translation::Profile::Legacy3889, incoming, args);
}

void Configure(const BuildInfo &build) {
    ConfigureRegistration3889(build);
    thread3889::ConfigureTlsInspection(game::Legacy3889Profile.Matches(build));
}

void LogWorkerThread() {
    const auto tls = thread3889::InspectCurrentThreadDetailed();
    log::Write(
        log::Level::Info,
        "Worker-thread TLS (NOT game-thread validation): status=" + std::to_string(static_cast<unsigned>(tls.status)) +
            " tid=" + std::to_string(tls.windowsThreadId) + " index=" + std::to_string(tls.snapshot.tlsIndex) +
            " block=" + std::to_string(static_cast<unsigned long long>(tls.tlsBlock)) + " active=" +
            std::to_string(
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(tls.snapshot.activeThread))) +
            " flag=" + std::to_string(tls.snapshot.contextFlag));
}
} // namespace

const BuildBackend Legacy3889Backend{.initializeContext = game::InitializeLegacy3889Context,
                                     .resolveGlobal = ResolveGlobal,
                                     .adjustNativeArguments = AdjustNativeArguments,
                                     .configure = Configure,
                                     .configureStory = ConfigureStoryGate3889,
                                     .inspectStory = InspectStoryGate3889,
                                     .armBootstrap = ArmVerifiedStoryBootstrap3889,
                                     .logWorkerThread = LogWorkerThread,
                                     .prepareGraphics = graphics::PrepareGraphicsActivation3889,
                                     .pollGraphics = graphics::PollGraphicsActivation3889,
                                     .stopGraphics = graphics::StopGraphicsActivation3889,
                                     .graphicsStartupOnly = graphics::GraphicsStartupOnly3889,
                                     .graphicsStartupFinished = graphics::GraphicsStartupFinished3889,
                                     .reportFailure = graphics::ReportGraphicsLoaderFailure3889};

} // namespace scripthookv_ce::runtime
