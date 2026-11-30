# ScriptHookV CE SDK

C++ headers, an x64 import library and a basic Visual Studio ASI project for
GTA V Legacy 1.0.3889.0 Story Mode.

1. Extract this package into a writable directory.
2. Open `sdk/examples/BasicASI/BasicASI.sln` in Visual Studio.
3. Select Release x64 and build the solution.
4. Find your plugin at `sdk/examples/BasicASI/bin/x64/Release/BasicASI.asi`.

No CMake installation or runtime source checkout is needed to build the starter.
Visual Studio requires the Desktop development with C++ workload and Windows SDK.
The project supports v143/v145 selection; v145 is the verified toolset.

Edit `ScriptMain` in the example's `src/main.cpp` to add your code. Its README
explains cooperative yielding and how to move the project outside the SDK.
The SDK guide is `sdk/README.md`; the API reference is `docs/SDK.md`.

The game runtime is installed separately. This SDK package does not include
`ScriptHookV.dll` or `dinput8.dll`. New plugins and runtime builds require their
own compatibility validation; the starter has not been live-tested in GTA V.

See LICENSE, THIRD_PARTY_NOTICES.md and COMPATIBILITY.md for licensing, review
status and supported behavior.
