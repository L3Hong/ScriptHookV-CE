# ScriptHookV CE SDK reference

The public SDK uses C++ linkage and the Windows x64 calling convention. The 24 SDK
entry points and their original ordinals are listed below.
Use MSVC-compatible x64 declarations; changing a Windows `DWORD` to a differently
named C++ integer type can change name decoration even when both occupy 32 bits.

| Ordinal | Function | Contract |
| --- | --- | --- |
| 1 | `createTexture` | Request a texture by filename; negative values indicate rejection. Loading and upload can fail later. |
| 2 | `drawTexture` | Queue an admitted texture draw with instance, layer, lifetime, geometry and color parameters. |
| 3 | `getGameVersion` | Return version enum 102 for the exact supported build; unknown is -1. |
| 4 | `getGameVersionInfo` | Return four 16-bit version components in an eight-byte value; zero on unsupported builds. |
| 5 | `getGlobalPtr` | Resolve a checked script-global index; may return null. |
| 6 | `getScriptHandleBaseAddress` | Resolve an admitted, validated entity handle; may return null. |
| 7 | `keyboardHandlerRegister` | Register a callback whose code belongs to a valid pinned module. |
| 8 | `keyboardHandlerUnregister` | Retire a registered keyboard callback. |
| 9 | `nativeCall` | Invoke the prepared native after fresh runtime validation; rejected results are zeroed. |
| 10 | `nativeCanExecuteInThisContext` | Compatibility return value only; does not grant native permission. |
| 11 | `nativeInit` | Select a native hash and reset the fiber's argument/result storage. |
| 12 | `nativePush64` | Append one 64-bit argument slot; overflow rejects invocation. |
| 13 | `presentCallbackRegister` | Register a callback for admitted Present entries. |
| 14 | `presentCallbackUnregister` | Retire a Present callback without unloading its module. |
| 15 | `scriptRegister` | Register a script function associated with its module. |
| 16 | `scriptRegisterAdditionalThread` | Register an additional cooperative script fiber. |
| 17 | `scriptUnregister(ScriptFunction)` | Unregister a function. |
| 18 | `scriptUnregister(HMODULE)` | Unregister scripts owned by a module. |
| 19 | `scriptWait` | Yield the executing script cooperatively for the requested duration. |
| 20 | `scriptsAreLaunchedUsingReloading` | Return false; script hot reload is unsupported. |
| 21 | `worldGetAllObjects` | Write validated object handles into caller-provided storage. |
| 22 | `worldGetAllPeds` | Write validated ped handles into caller-provided storage. |
| 23 | `worldGetAllPickups` | Write validated pickup handles into caller-provided storage. |
| 24 | `worldGetAllVehicles` | Write validated vehicle handles into caller-provided storage. |

Pool functions return the number of handles written, bounded by the supplied
capacity, and may return zero on rejection or an empty result. A zero return alone
does not distinguish those cases. Do not assume engine pointers remain valid
after a yield, game-state change or a subsequent engine operation.

Native storage is fiber-local. Each argument occupies a 64-bit slot; the runtime
supports up to 32 arguments and four vector output fixups. Public `Vector3`
components use eight-byte slots (24 bytes total). Successful repeated
`nativeCall()` retains unwritten results and scratch bytes until the next
`nativeInit()`. Exact native signatures, pointer validity and string lifetimes
remain the caller's responsibility.

Keyboard callbacks use `void(DWORD, WORD, BYTE, BOOL, BOOL, BOOL, BOOL)`. Present
callbacks use `void(void*)`; the pointer is borrowed for the callback duration.
Both execute as external callbacks and cannot obtain script-native permission.
Do not block indefinitely or request unload from a callback.

Texture drawing takes `id, index, level, time`, followed by twelve floats:
size X/Y, center X/Y, position X/Y, rotation, screen-height scale and RGBA.
Rendering depends on graphics admission and compatible system components; a
successful registration or texture ID is not proof that a frame was rendered.

The DLL also retains C aliases for internal compatibility and three read-only
production identification exports. Those are not additional public SDK APIs.
Diagnostic inspection and smoke-test control exports are excluded.

See [SDK integration](../sdk/README.md) for build and linking instructions.
