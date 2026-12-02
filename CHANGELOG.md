# ScriptHookV CE changelog

## 0.1.1 Preview - 2026-12-02

- Select exact build profiles and explicit runtime backends through a catalogue,
  separating shared startup/SDK services from the existing 3889 implementation.
- Make signature auditing and PE snapshots accept the selected profile, and
  document the extension points for Legacy updates and future Enhanced support.

- Centralize searchable game signatures and report their status at startup,
  including diagnostic scans of updated executables before build rejection.
- Share strict pattern parsing and byte matching, separate Windows snapshots
  from context publication, and retain independent runtime admission checks.
- Standardize handwritten C++ formatting and document the source/update workflow.
- Freeze DLL export names and ordinals in regression manifests, explicitly pin
  production marker ordinals, and add engine and SDK linkage checks.
- Add `build-release.bat` to configure and build Release with an installed
  Visual Studio toolchain.
- Record the maintainer's successful in-game test of the updated runtime.

## 0.1.0 Preview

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
