#pragma once
namespace scripthookv_ce::graphics {
enum class GraphicsLoaderFailure {
    MissingMainModule,
    UnsupportedProcess,
    UnsupportedBuild,
    InvalidExecutablePath,
    StartupException,
    StoryGateConfiguration
};
} // namespace scripthookv_ce::graphics
