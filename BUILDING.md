# Building ScriptHookV CE

## Requirements

- Windows x64.
- Visual Studio with Desktop development with C++, MSVC and a Windows SDK.
- CMake 3.25 or later for Visual Studio 2022; CMake 4.2 or later for the
  [Visual Studio 2026 generator](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2018%202026.html).
- C++20 standard library support. No third-party source download is required.

The verified environment uses Visual Studio 2026 Insiders, MSVC 19.52.37025
(v145), Windows SDK 10.0.26100.0 and CMake 4.3.1. Visual Studio 2022 (v143) is
provided as a configuration option but has not been compiled in this environment.

## Visual Studio 2026

```powershell
cmake --preset windows-x64-vs2026
cmake --build --preset release-vs2026 --parallel
ctest --preset release-vs2026
```

Outputs:

```text
build/vs2026/bin/Release/ScriptHookV.dll
build/vs2026/bin/Release/dinput8.dll
build/vs2026/lib/Release/ScriptHookV.lib
```

## Visual Studio 2022

```powershell
cmake --preset windows-x64
cmake --build --preset release --parallel
ctest --preset release
```

Outputs use `build/vs2022` instead of `build/vs2026`. The corresponding Debug
build presets are `debug` and `debug-vs2026`; they use the same production policy
with debug compiler settings, not a separate test runtime.

For standard solution generation, choose the installed generator explicitly:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

Visual Studio's Open Folder command supports the same CMake configuration.

## Build policy and SDK

The two runtime targets are `ScriptHookV` and `dinput8`. The SDK is a header and
link interface; the linker generates its import library from the runtime export
definition.

The normal build also generates `sdk/Release/ScriptHookV-CE-SDK.zip` inside the
build directory. It contains public headers, the generated import library,
documentation and a standalone Visual Studio ASI starter. SDK users can extract
it and build `sdk/examples/BasicASI/BasicASI.sln` directly in Visual Studio,
without installing CMake or obtaining the runtime source.

Release uses `/O2`, `/MD`, link-time optimization, `/W4 /WX`, `/sdl`, CFG, ASLR
and DEP. Release binaries omit debug records so they do not embed local PDB paths.
There is no deployment, game launch, private tooling or network download step.

Offline tests are enabled by default. CTest checks pattern parsing, section
scanning and signature admission, and compares both DLL export tables against
the checked-in compatibility manifests. Configure with `-DBUILD_TESTING=OFF`
to omit the test executable. See [MAINTAINING.md](docs/MAINTAINING.md) for details.

To stage built files and SDK headers locally:

```powershell
cmake --install build/vs2026 --config Release --prefix build/stage
```

Runtime consumers need an x64 Visual C++ runtime compatible with the compiler
used. Windows supplies the system libraries. Legacy D3DX11 texture support must
be installed separately; it is loaded from System32 and is not bundled.

Rebuilding does not reproduce the frozen reference hashes: source extraction
removes test controls and inactive branches, the build configuration and debug
records differ, and compiler/linker metadata can differ. Newly built DLLs require
their own live acceptance before release.
