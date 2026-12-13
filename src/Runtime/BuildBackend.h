#pragma once

#include "../Engine/BuildProfile.h"
#include "../Graphics/LoaderFailure.h"
#include "StoryState.h"
#include "../Engine/GameBuildContext.h"

namespace scripthookv_ce::runtime {

// Backend implementations own edition-specific TLS, registration, scheduler,
// Story Mode and graphics assumptions. The loader only coordinates lifecycle.
struct BuildBackend {
    const game::GameBuildContext *(*initializeContext)(const BuildInfo &, std::uintptr_t) noexcept;
    std::uint64_t *(*resolveGlobal)(std::int32_t) noexcept;
    void (*adjustNativeArguments)(std::uint64_t, std::span<std::uint64_t>) noexcept;
    void (*configure)(const BuildInfo &);
    bool (*configureStory)(std::uintptr_t) noexcept;
    story::Result (*inspectStory)() noexcept;
    bool (*armBootstrap)() noexcept;
    void (*logWorkerThread)();
    void (*prepareGraphics)(const BuildInfo &, std::uintptr_t, const wchar_t *);
    void (*pollGraphics)() noexcept;
    void (*stopGraphics)() noexcept;
    bool (*graphicsStartupOnly)() noexcept;
    bool (*graphicsStartupFinished)() noexcept;
    void (*reportFailure)(graphics::GraphicsLoaderFailure) noexcept;

    bool Complete() const noexcept {
        return initializeContext && resolveGlobal && adjustNativeArguments && configure && configureStory &&
               inspectStory && armBootstrap && logWorkerThread && prepareGraphics && pollGraphics && stopGraphics &&
               graphicsStartupOnly && graphicsStartupFinished && reportFailure;
    }
};

const BuildBackend *FindBuildBackend(const game::BuildProfile &) noexcept;
const BuildBackend *FindBuildBackend(const BuildInfo &) noexcept;
void ReportBackendLoaderFailure(graphics::GraphicsLoaderFailure) noexcept;

} // namespace scripthookv_ce::runtime
