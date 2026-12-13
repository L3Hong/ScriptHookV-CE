# Basic ASI starter

A minimal Visual Studio C++ project using the ScriptHookV CE SDK. It registers
one cooperative script and yields each iteration. It makes no gameplay changes.

## Build

1. Extract the complete SDK package, keeping its directory structure intact.
2. Open `BasicASI.sln` in Visual Studio with Desktop development with C++ installed.
3. Select **Release** and **x64**, then choose **Build Solution**.

The output is `bin/x64/Release/BasicASI.asi`. No CMake installation is needed to
build this starter. The project selects v143 for Visual Studio 2022 or v145 for
Visual Studio 2026; only the latter has been verified.

The SDK headers and import library are found relative to this project. If you
move the project out of the SDK, edit `ScriptHookVCESDKDir` in `SDK.props` to point
to the directory containing `include` and `lib`.

## Customize and install

Add your script code inside `ScriptMain` in `src/main.cpp`. Keep `scriptWait(0)`
in the loop so the script yields cooperatively. Invoke game natives from the
scheduled script, never from `DllMain`, keyboard callbacks or worker threads.

With the ScriptHookV CE runtime installed, place `BasicASI.asi` beside `GTA5.exe`
or in its `ASI` subdirectory. Use only GTA V Legacy 1.0.3889.0 Story Mode.
The project does not deploy files or launch the game automatically.

This example is part of ScriptHookV CE and uses its project license.
