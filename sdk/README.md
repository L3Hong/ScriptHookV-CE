# ScriptHookV CE developer SDK

## Visual Studio starter

The build generates `ScriptHookV-CE-SDK.zip` with our public headers,
`ScriptHookV.lib` and a minimal Visual Studio ASI project. Extract the package,
open `sdk/examples/BasicASI/BasicASI.sln`, select **Release x64**, and build.
No CMake installation is needed for the starter.

The project produces `BasicASI.asi` and demonstrates registration, cooperative
WAIT and unregistering on detach. See [the starter guide](examples/BasicASI/README.md).
Use the complete SDK package so its relative header and library paths resolve.

## Interface and linking

The public headers are independently authored compatible declarations. They do
not include a native database, generated native wrappers or third-party examples.
Use `scripthookv/script.h` for scripting/input/pools and `scripthookv/graphics.h`
for textures and Present callbacks.

Build the runtime first. The Windows linker generates `ScriptHookV.lib` from the
runtime's export definition; no separate SDK binary is committed. Add
`sdk/include` to your include path and link that generated import library with
your Windows x64 MSVC ASI project.

For a CMake project using the source as a subdirectory:

```cmake
add_subdirectory(ScriptHookV-CE)
add_library(MyPlugin SHARED plugin.cpp)
target_link_libraries(MyPlugin PRIVATE ScriptHookVCE::SDK)
set_target_properties(MyPlugin PROPERTIES SUFFIX ".asi")
```

`ScriptHookV-CE` in this example is the relative directory containing this repository.
For Visual Studio projects, add `sdk/include` under Additional Include Directories,
the build's `lib/Release` directory under Additional Library Directories, and
`ScriptHookV.lib` under Additional Dependencies. Build x64 and use a compatible
MSVC runtime. Place the resulting `.asi` beside `GTA5.exe` or in its `ASI`
subdirectory. If both contain the same plugin filename, the root copy takes
precedence; install only one intended copy.

Register a script function with its owning module during plugin initialization.
Game natives belong in that scheduled script function. Yield cooperatively with
`scriptWait`; `scriptRegisterAdditionalThread` creates another cooperative script
fiber, not an unrestricted Windows thread. Unregister callbacks and scripts on
detach. Plugin code remains pinned; unloading/reloading is unsupported.

Arguments to `nativePush64` occupy 64-bit slots. Use the exact native signature
and bit representation; do not convert float arguments to integer values or assume
the public `Vector3` layout matches an ordinary packed C++ vector. Return storage
belongs to the current script fiber and can be overwritten by subsequent calls.
Do not retain returned engine pointers beyond their validated lifetime.

Keyboard and Present callbacks cannot invoke game natives. Present receives a
borrowed swap-chain pointer for the callback duration. Texture requests may fail
before graphics admission or when the legacy D3DX11 dependency is unavailable.

See [the API reference](../docs/SDK.md) and [compatibility limits](../COMPATIBILITY.md).
