# ScriptHookV CE

ScriptHookV CE (Community Edition) is an independent ScriptHookV-compatible
runtime, ASI loader and C++ SDK for Grand Theft Auto V Legacy.

**Supported platform:** Windows x64, GTA V Legacy **1.0.3889.0**, Story Mode only.
GTA Online and GTA V Enhanced are not supported.

## Features

- 24 ScriptHookV-compatible SDK exports.
- Native function invocation and script-global access.
- Cooperative script scheduling and WAIT.
- Keyboard input and DirectX 11 Present callbacks.
- Entity pool interfaces and texture rendering.
- ASI loading from the game directory and its `ASI` subdirectory.
- C++ SDK with a Visual Studio ASI starter project.
- Game-version validation, execution-context checks and runtime error logging.

## Installation

Exit the game and back up any existing runtime and loader before installation.

1. Place `ScriptHookV.dll` and `dinput8.dll` beside `GTA5.exe`.
2. Place compatible `.asi` plugins beside `GTA5.exe` or in its `ASI` subdirectory.
3. Use the launcher's supported single-player modding settings and start Story
   Mode with anti-cheat disabled. Do not enter GTA Online with the loader installed.

Plugins load once, with root-directory plugins first. Each directory is sorted
by filename. If both locations contain the same filename, compared without case,
the root copy takes precedence. Subdirectories are not searched recursively.
Do not install multiple competing ASI loaders.

For troubleshooting, check `ScriptHookV-CE.log` in the game directory. To
uninstall, exit the game, remove the installed DLLs and restore your backups.

## Building

Requires Windows x64, MSVC with C++20 support, the Windows SDK and CMake.
The verified toolchain is Visual Studio 2026. From a Developer PowerShell:

```powershell
cmake --preset windows-x64-vs2026
cmake --build --preset release-vs2026 --parallel
```

The build produces:

```text
build/vs2026/bin/Release/ScriptHookV.dll
build/vs2026/bin/Release/dinput8.dll
build/vs2026/lib/Release/ScriptHookV.lib
build/vs2026/sdk/Release/ScriptHookV-CE-SDK.zip
```

Visual Studio can also open the repository as a CMake project. See
[BUILDING.md](BUILDING.md) for requirements, other presets and installation options.

## Developing plugins

The SDK ZIP includes a basic Visual Studio ASI project. Extract it, open
`sdk/examples/BasicASI/BasicASI.sln`, select **Release x64**, and build your plugin.
The starter does not require CMake.

Include the public headers from `sdk/include` and link `ScriptHookV.lib`.
CMake projects can use the `ScriptHookVCE::SDK` target.

See the [SDK guide](sdk/README.md) and [API reference](docs/SDK.md) for integration,
calling conventions and callback requirements.

## Compatibility

Compatibility depends on the plugin and supported game build. The presence of
an SDK export does not guarantee compatibility with every third-party ASI.
Texture uploads require a compatible legacy D3DX11 installation. Unsupported
game builds or execution contexts are rejected; plugin hot unloading is unsupported.

The maintainer reports a successful in-game test of the updated runtime. See
[COMPATIBILITY.md](COMPATIBILITY.md) for supported behavior and known limitations.

## Contributing

Bug reports, compatibility reports and focused contributions are welcome. Include
the game version, build information, installed ASIs and relevant log excerpts.
See [CONTRIBUTING.md](CONTRIBUTING.md).

For the source map, centralized signature catalogue, startup diagnostics and
update workflow, see [Maintaining the runtime](docs/MAINTAINING.md).

## License

See [LICENSE](LICENSE) for the project license and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party terms and licensing
review status.

ScriptHookV CE is not affiliated with or endorsed by Rockstar Games, Take-Two
Interactive or Alexander Blade. All trademarks belong to their respective owners.
