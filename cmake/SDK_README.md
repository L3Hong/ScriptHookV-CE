# C++ SDK

## Contents and linking

`sdk/include/scripthookv/script.h` declares historical scripting, native invocation, globals, handles, pools and keyboard functions. `sdk/include/scripthookv/graphics.h` declares textures and Present callbacks. `sdk/include/scripthookv_ce/modern_sdk.h` declares the four versioned modern CE extension functions.

Use Windows x64 and an MSVC-compatible C++ ABI. `sdk/lib/ScriptHookV.lib` is the combined import library supplied with the accepted build. `ScriptHookVHistorical.lib` exposes the 24 preserved historical exports; `ScriptHookVModern.lib` exposes the four modern extensions. The latter two are generated from the verified frozen DLL's exports without rebuilding it. Use the combined library unless separate libraries are needed by your project.

## Visual Studio starters

Open `sdk/examples/BasicASI/BasicASI.sln` for the historical registration/yield starter, or `sdk/examples/ModernASI/ModernASI.sln` for runtime-info and modern-call integration. Select Release x64 and build. The projects use SDK-relative paths and do not copy files into a game installation. The ModernASI starter leaves native invocation disabled until a developer supplies a verified modern hash and matching argument contract.

## Execution model

Register a script with its owning module and yield using `scriptWait`. Native calls must execute within an admitted scheduled script context. Keyboard and Present callbacks cannot obtain native invocation permission. Keep callbacks short and do not retain borrowed callback pointers. Unregister callbacks and scripts according to their lifetime contracts; hot unload/reload is unsupported.

Historical invocation uses `nativeInit`, one `nativePush64` per 64-bit argument slot, then `nativeCall`. Modern invocation queries `ShceModernRuntimeInfoV1`, initializes with a direct modern target hash and exact expected argument count, pushes each slot and calls. A false/null result means rejection. Do not guess hashes, fabricate missing arguments or use unsupported fallback data.

The runtime keeps native argument/result storage isolated by its execution context. The caller still owns pointer validity, string lifetime and exact native signatures. Vector values use the documented eight-byte component slots; do not substitute a packed three-float structure for a historical ABI contract.

Create textures from accessible files and submit bounded draw lifetimes. A nonnegative ID is not proof of decoding, GPU upload or visible rendering. Keep per-client instances and lifetimes distinct. `worldGetAll*` functions write up to the supplied capacity and can return zero for an empty result or rejection; borrowed engine addresses are not durable ownership.

## API surface

All historical ordinals 1–24 are preserved. Modern CE exports are `shceQueryModernRuntimeInfoV1` 140, `shceModernNativeInitV1` 141, `shceModernNativePush64V1` 142 and `shceModernNativeCallV1` 143. `EXPORTS.md` lists the exact frozen DLL export names and ordinals, including compatibility aliases. Additional exports are not a promise of universal plugin compatibility.

Headers are low-level API declarations, not a bundled native wrapper database. The SDK includes no original third-party trainer, game file, runtime DLL dependency or precompiled example ASI.
