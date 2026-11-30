# ScriptHookV CE changelog

## Unreleased

- Package the public SDK with a standalone Visual Studio ASI starter project.
- Discover ASI plugins in both the game root and `ASI` subdirectory, with root
  precedence for duplicate filenames and one load per physical file.
- Name the project ScriptHookV CE and provide the `ScriptHookVCE::SDK` CMake target.
- Extract the production runtime, DirectInput proxy and public SDK into a
  standalone Windows x64 CMake project.
- Preserve the 24 compatible SDK exports, production validation, scheduling,
  input, entity pools and graphics implementations.
- Remove inactive test configurations and externally callable smoke-test and
  inspection controls; keep production safety checks and runtime logging.
- Generate the import library during the build and provide SDK integration docs.
- Record unresolved provenance and acceptance requirements before distribution.
