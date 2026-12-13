# Building developer examples and source

The release binaries are already built and hash-verified. End users do not need to rebuild the runtime.

For SDK examples, install Visual Studio's Desktop development with C++ workload and a Windows SDK. Open either supplied solution, select Release x64 and build. These solutions build only the example ASI and link the supplied SDK library; they never rebuild the production runtime or deploy to a game.

The clean source snapshot corresponds to the frozen release revision, with public documentation updated for this release. Runtime C++ sources, headers, export definitions and build behaviour are unchanged. It contains no repository history. A contributor can configure Windows x64 with MSVC, CMake 3.25 or later and C++20 support, then build in a separate directory. Research instrumentation is prohibited by the production build policy. New locally built binaries are not the accepted release binaries unless their hashes match the release manifest.
